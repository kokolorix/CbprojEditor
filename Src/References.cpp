#include "References.h"

#include <algorithm>
#include <regex>
#include <utility>

#include "BdsLib.h"
#include "MsBuild.h"
#include "ProjectEdit.h"
#include "ProjectOptions.h"
#include "Xml.h"

namespace fs = std::filesystem;

namespace references {
namespace {

using Level = options::Editor::Level;
using List = std::vector<std::wstring>;

constexpr const wchar_t* kImports     = L"LinkPackageImports";
constexpr const wchar_t* kStatics     = L"LinkPackageStatics";
constexpr const wchar_t* kLibraries   = L"AllPackageLibs"; // instead of the imports, without runtime packages
constexpr const wchar_t* kLibraryPath = L"ILINK_LibraryPath";
constexpr const wchar_t* kUsePackages = L"UsePackages";

/// A configuration with a platform, for which the project can be built.
struct Target {
    Level level;
    std::wstring configuration; ///< Its name.
};

std::vector<Target> TargetsOf(const ProjectLevels& levels, bool enabled)
{
    std::vector<Target> targets;
    for (const ProjectLevels::Platform& platform : levels.platforms) {
        for (const ProjectLevels::Configuration& configuration : levels.configurations) {
            if (!configuration.parent.empty() && (platform.enabled || !enabled)) { // "Base" cannot be built
                targets.push_back({{configuration.key, platform.name}, configuration.name});
            }
        }
    }
    return targets;
}

std::wstring Stem(const std::wstring& entry)
{
    return fs::path(entry).stem().wstring();
}

bool Contains(const List& entries, const std::wstring& name)
{
    return std::ranges::any_of(entries, [&name](const std::wstring& entry) { return EqualNoCase(Stem(entry), name); });
}

std::wstring Join(const List& entries)
{
    std::wstring result;
    for (const std::wstring& entry : entries) {
        result += (result.empty() ? L"" : L";") + entry;
    }
    return result;
}

void Replace(std::wstring& text, std::wstring_view what, const std::wstring& by)
{
    for (size_t at = 0; at + what.size() <= text.size();) {
        if (EqualNoCase(std::wstring_view(text).substr(at, what.size()), what)) {
            text.replace(at, what.size(), by);
            at += by.size();
        } else {
            ++at;
        }
    }
}

std::wstring Expand(const options::Editor& editor, const Target& target, std::wstring text)
{
    if (!BdsLibFolder().empty()) {
        Replace(text, L"$(BDSLIB)", BdsLibFolder().wstring());
    }
    Replace(text, L"$(Config)", target.configuration);
    text = editor.Expand(target.level, text);
    Replace(text, L"$(Config)", target.configuration); // from a value within
    return text;
}

fs::path FolderPath(const fs::path& directory, const fs::path& folder)
{
    return (directory / folder / L"").lexically_normal().parent_path();
}

/// Whether C++Builder searches the folder without being told.
bool IsStandardFolder(const fs::path& folder)
{
    static const std::wregex packages(LR"(.*\\Embarcadero\\Studio\\[\d.]+\\DCP(\\.*)?)", std::regex::icase);
    if (std::regex_match(folder.native(), packages)) {
        return true;
    }
    const std::wstring& library = BdsLibFolder().native();
    const std::wstring& path    = folder.native();
    return !library.empty() && path.size() > library.size() && path[library.size()] == L'\\' &&
           EqualNoCase(std::wstring_view(path).substr(0, library.size()), library);
}

/// The folder as the project names it, with macros in place of the platform and the configuration, so that
/// each of them finds its own files.
std::wstring FolderText(const fs::path& folder, const fs::path& directory, const ProjectLevels& levels)
{
    fs::path result;
    for (const fs::path& part : fs::path(ProjectEdit::RelativePath(folder, directory))) {
        const bool platform = std::ranges::any_of(std::vector{L"Win32", L"Win64", L"Win64x"}, [&part](const wchar_t* name) {
            return EqualNoCase(part.native(), name);
        });
        const bool configuration = std::ranges::any_of(levels.configurations, [&part](const auto& other) {
            return !other.parent.empty() && EqualNoCase(part.native(), other.name);
        });
        result /= platform ? fs::path(L"$(Platform)") : configuration ? fs::path(L"$(Config)") : part;
    }
    return result.wstring();
}

/// What the option sets of a level set, or nullptr.
const std::wstring* InOptionSet(const ProjectLevels& levels, const std::wstring& level, const wchar_t* name)
{
    const auto properties = levels.optionSets.find(level);
    const std::wstring* value = nullptr;
    if (properties != levels.optionSets.end()) {
        for (const Property& property : properties->second) {
            if (EqualNoCase(property.name, name)) {
                value = &property.value; // the last one wins
            }
        }
    }
    return value;
}

bool Inherits(const std::wstring& value, const wchar_t* name)
{
    std::wstring rest = value;
    Replace(rest, L"$(" + std::wstring(name) + L')', {});
    return rest.size() != value.size();
}

/// Adds an entry where the list that applies to the target comes from.
///
/// @param otherwise  The level that gets a list if there is none, and the entries of that one.
void AddEntry(options::Editor& editor, const Target& target, const wchar_t* property, const std::wstring& entry,
              const std::pair<Level, List>& otherwise)
{
    if (Contains(msbuild::SplitList(editor.Get(target.level, property)), Stem(entry))) {
        return;
    }
    const std::vector<std::wstring> keys =
        options::LevelsOf(editor.Levels(), target.level.configuration, target.level.platform);
    for (auto key = keys.rbegin(); key != keys.rend(); ++key) {
        const Level level{*key, {}};
        std::optional<std::wstring> list = editor.Own(level, property);
        if (const std::wstring* option = InOptionSet(editor.Levels(), *key, property); option && !list) {
            list = *option;
        }
        if (list) {
            List entries = msbuild::SplitList(*list);
            if (entries.empty()) {
                entries = otherwise.second;
            }
            if (!Contains(entries, Stem(entry))) {
                entries.push_back(entry);
            }
            editor.Set(level, property, Join(entries));
            return;
        }
    }
    List entries = otherwise.second;
    if (!Contains(entries, Stem(entry))) {
        entries.push_back(entry);
    }
    editor.Set(otherwise.first, property, Join(entries));
}

/// Adds a folder to the library path, on the highest level from which the target inherits it.
void AddFolder(options::Editor& editor, const Target& target, const fs::path& directory, const std::wstring& folder)
{
    const auto pathOf = [&](const std::wstring& text) {
        return FolderPath(directory, Expand(editor, target, text)).wstring();
    };
    const List present = msbuild::SplitList(editor.Get(target.level, kLibraryPath));
    if (std::ranges::any_of(present, [&, wanted = pathOf(folder)](const std::wstring& entry) {
            return EqualNoCase(pathOf(entry), wanted);
        })) {
        return;
    }
    std::vector<std::wstring> keys =
        options::LevelsOf(editor.Levels(), target.level.configuration, target.level.platform);
    while (keys.size() > 1) {
        const std::optional<std::wstring> own = editor.Own(Level{keys.back(), {}}, kLibraryPath);
        const std::wstring* option = InOptionSet(editor.Levels(), keys.back(), kLibraryPath);
        if ((own && !Inherits(*own, kLibraryPath)) || (option && !Inherits(*option, kLibraryPath))) {
            break;
        }
        keys.pop_back();
    }
    const Level level{keys.back(), {}};
    editor.Set(level, kLibraryPath,
               folder + L';' + editor.Own(level, kLibraryPath).value_or(L"$(" + std::wstring(kLibraryPath) + L')'));
}

/// The packages that a target without a list of its own is linked with: those of another one.
List UsualImports(const options::Editor& editor)
{
    for (const bool enabled : {true, false}) {
        for (const Target& target : TargetsOf(editor.Levels(), enabled)) {
            List imports = msbuild::SplitList(editor.Get(target.level, kImports));
            if (imports.empty()) {
                continue;
            }
            // What Win32 links statically is a package on the other platforms.
            for (const std::wstring& library : msbuild::SplitList(editor.Get(target.level, kStatics))) {
                if (!enabled && !Contains(imports, Stem(library))) {
                    imports.push_back(Stem(library) + L".bpi");
                }
            }
            return imports;
        }
    }
    return {L"rtl.bpi", L"vcl.bpi"};
}

} // namespace

Reference Resolve(const fs::path& file, std::string_view text, const Project& user, const UnsavedText& unsaved)
{
    Reference reference{file.stem().wstring(), file.parent_path(), {}, false};
    if (EqualNoCase(file.extension().native(), L".cbproj")) {
        if (EqualNoCase(file.native(), user.path.native())) {
            throw xml::Error(L"A project cannot require itself.");
        }
        if (!LoadProject(file, text, unsaved).package) {
            throw xml::Error(file.filename().wstring() + L" is not a package. Only packages can be required.");
        }
        reference.project = file;
        reference.folder.clear();
        const options::Editor editor(file, text, unsaved);
        const std::vector<Target> targets = TargetsOf(editor.Levels(), false);
        if (targets.empty()) {
            throw xml::Error(file.filename().wstring() + L" has no configurations.");
        }
        // The folder is that for the active configuration and platform, others get macros for these.
        const auto matches = [&user](const Target& target) {
            return 2 * EqualNoCase(target.level.platform, user.activePlatform) +
                   EqualNoCase(target.configuration, user.activeConfiguration);
        };
        const Target& target = *std::ranges::max_element(targets, {}, matches);
        if (const std::wstring name = Expand(editor, target, editor.Get(target.level, L"OutputName")); !name.empty()) {
            reference.name = name;
        }
        reference.noLibrary = EqualNoCase(editor.Get(target.level, L"ILINK_GenerateLibFile"), L"false");
        for (const wchar_t* property : {L"BPILibOutputDir", L"CBuilderBPIOutputPath"}) { // otherwise the standard one
            if (const std::wstring folder = Expand(editor, target, editor.Get(target.level, property)); !folder.empty()) {
                reference.folder = FolderPath(file.parent_path(), folder);
                break;
            }
        }
    } else if (!EqualNoCase(file.extension().native(), L".bpi")) {
        throw xml::Error(file.filename().wstring() + L" is neither a .bpi file nor a project.");
    }
    if (IsStandardFolder(reference.folder)) {
        reference.folder.clear();
    }
    return reference;
}

std::string Add(std::string_view text, const Project& project, const std::vector<Reference>& references,
                const UnsavedText& unsaved)
{
    std::string result(text);
    const fs::path directory = project.path.parent_path();
    if (project.package) {
        std::vector<fs::path> files;
        for (const Reference& reference : references) {
            files.push_back(directory / (reference.name + L".bpi"));
        }
        result = ProjectEdit::AddFiles(result, project.path, files);
    }

    options::Editor editor(project.path, result, unsaved);
    std::vector<Target> targets = TargetsOf(editor.Levels(), true);
    if (targets.empty()) {
        targets = TargetsOf(editor.Levels(), false);
    }
    if (targets.empty()) {
        throw xml::Error(L"The project has no configurations.");
    }
    const List usual = UsualImports(editor);
    for (const Target& target : targets) {
        for (const Reference& reference : references) {
            if (!project.package && EqualNoCase(editor.Get(target.level, kUsePackages), L"true")) {
                AddEntry(editor, target, kImports, reference.name + L".bpi", {target.level, usual});
            } else if (!project.package) {
                const std::wstring base =
                    options::LevelsOf(editor.Levels(), target.level.configuration, target.level.platform).front();
                AddEntry(editor, target, kLibraries, reference.name + L".lib", {{base, {}}, {L"rtl.lib", L"vcl.lib"}});
            }
            if (!reference.folder.empty()) {
                AddFolder(editor, target, directory, FolderText(reference.folder, directory, editor.Levels()));
            }
        }
    }
    return editor.Changed() ? editor.Apply(result, unsaved) : result;
}

bool UsesLibraries(std::string_view text, const fs::path& project, const UnsavedText& unsaved)
{
    if (LoadProject(project, text, unsaved).package) {
        return false;
    }
    const options::Editor editor(project, text, unsaved);
    return std::ranges::any_of(TargetsOf(editor.Levels(), true), [&editor](const Target& target) {
        return !EqualNoCase(editor.Get(target.level, kUsePackages), L"true");
    });
}

void CompleteLists(options::Editor& editor, const options::Editor& before)
{
    const std::vector<Property>& general = editor.Levels().general;
    const auto framework = std::ranges::find(general, L"FrameworkType", &Property::name);
    const bool vcl = framework != general.end() && EqualNoCase(framework->value, L"VCL");
    if (!vcl && (framework == general.end() || !EqualNoCase(framework->value, L"FMX"))) {
        return; // it is linked with none
    }
    const options::Editor changed = editor; // the lists without those that are added here
    for (const Target& target : TargetsOf(editor.Levels(), true)) {
        const auto linked = [&target](const options::Editor& other) {
            return EqualNoCase(other.Get(target.level, kUsePackages), L"true");
        };
        const bool link = linked(changed);
        if (!EqualNoCase(target.level.platform.substr(0, 3), L"Win") || link == linked(before)) {
            continue;
        }
        const wchar_t* property = link ? kImports : kLibraries;
        if (!msbuild::SplitList(changed.Get(target.level, property)).empty()) {
            continue;
        }
        List entries;
        for (const std::wstring& entry : msbuild::SplitList(changed.Get(target.level, link ? kLibraries : kImports))) {
            if (entry.find(L"$(") == std::wstring::npos && !Contains(entries, Stem(entry))) {
                entries.push_back(Stem(entry) + (link ? L".bpi" : L".lib"));
            }
        }
        for (const wchar_t* usual : {L"rtl", vcl ? L"vcl" : L"fmx"}) {
            if (!Contains(entries, usual)) {
                entries.push_back(std::wstring(usual) + (link ? L".bpi" : L".lib"));
            }
        }
        editor.Set(target.level, property, Join(entries));
    }
}

std::string LinkWithPackages(std::string_view text, const Project& project, bool link, const UnsavedText& unsaved)
{
    options::Editor editor(project.path, text, unsaved);
    const std::wstring platform = project.activePlatform.empty() ? L"Win32" : project.activePlatform;
    const std::vector<Target> targets = TargetsOf(editor.Levels(), false);
    const auto target = std::ranges::find_if(targets, [&](const Target& other) {
        return EqualNoCase(other.configuration, project.activeConfiguration) && EqualNoCase(other.level.platform, platform);
    });
    if (target == targets.end()) {
        throw xml::Error(L"The project has no configuration \"" + project.activeConfiguration + L"\".");
    }
    const options::Editor before = editor;
    editor.Set(target->level, kUsePackages, link ? L"true" : L"false");
    CompleteLists(editor, before);
    return editor.Changed() ? editor.Apply(text, unsaved) : std::string(text);
}

std::string Remove(std::string_view text, const Project& project, const std::wstring& name, const UnsavedText& unsaved)
{
    options::Editor editor(project.path, text, unsaved);
    for (const auto& [key, properties] : editor.Levels().own) {
        const Level level{key, {}};
        for (const wchar_t* property : {kImports, kStatics, kLibraries}) {
            const std::optional<std::wstring> own = editor.Own(level, property);
            List entries = msbuild::SplitList(own.value_or(std::wstring()));
            if (std::erase_if(entries, [&name](const std::wstring& entry) { return EqualNoCase(Stem(entry), name); }) == 0) {
                continue;
            }
            if (entries.empty()) {
                editor.Reset(level, property);
            } else {
                editor.Set(level, property, Join(entries));
            }
        }
    }
    if (!editor.Changed()) {
        throw xml::Error(L"The project does not set " + name + L" itself. It comes from an option set.");
    }
    return editor.Apply(text, unsaved);
}

} // namespace references
