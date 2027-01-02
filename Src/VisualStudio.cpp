#include "VisualStudio.h"

#include <algorithm>
#include <cstdlib>
#include <cwctype>
#include <exception>
#include <format>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string_view>

#include "BdsLib.h"
#include "Json.h"
#include "Parallel.h"
#include "TextFile.h"
#include "VisualStudioProject.h"
#include "Xml.h"

namespace fs = std::filesystem;

namespace vs {
namespace {

constexpr wchar_t kSettingsFile[] = L"CbprojEditor.VisualStudio.json";
constexpr wchar_t kToolset[]      = L"CppBuilder";
constexpr size_t kNone = static_cast<size_t>(-1);

std::vector<std::wstring> Texts(const json::Value* value)
{
    std::vector<std::wstring> result;
    if (value) {
        std::ranges::transform(value->members, std::back_inserter(result),
                               [](const auto& member) { return member.second.text; });
    }
    return result;
}

/// The folders of the installed versions of Visual Studio, as its installer lists them, the newest one first.
std::vector<fs::path> VisualStudioFolders()
{
    std::vector<std::pair<std::vector<int>, fs::path>> found; // with the parts of the version, such as 18.0.11205.157
    std::error_code error;
    const fs::path instances = fs::path(EnvironmentVariable(L"ProgramData")) / LR"(Microsoft\VisualStudio\Packages\_Instances)";
    for (fs::directory_iterator it(instances, error), end; !error && it != end; it.increment(error)) {
        std::string bytes;
        if (ReadFileBytes(it->path() / L"state.json", bytes).empty()) {
            const std::string_view text = std::string_view(bytes).substr(bytes.starts_with("\xEF\xBB\xBF") ? 3 : 0);
            const std::optional<json::Value> state = json::Parse(FromUtf8(text));
            if (const std::wstring folder = state ? state->Text(L"installationPath") : std::wstring(); !folder.empty()) {
                std::vector<int> version;
                for (const std::wstring& part : msbuild::SplitList(state->Text(L"installationVersion"), L'.')) {
                    version.push_back(_wtoi(part.c_str()));
                }
                found.emplace_back(std::move(version), folder);
            }
        }
    }
    std::ranges::stable_sort(found, std::ranges::greater(), [](const auto& entry) { return entry.first; });
    std::vector<fs::path> result;
    std::ranges::transform(found, std::back_inserter(result), [](const auto& entry) { return entry.second; });
    return result;
}

/// Whether a version of Visual Studio has the platform toolset CppBuilder for both platforms.
bool HasToolset(const fs::path& folder)
{
    const auto has = [](const fs::path& version, const wchar_t* platform) {
        std::error_code error;
        return fs::exists(version / L"Platforms" / platform / L"PlatformToolsets" / kToolset / L"Toolset.props", error);
    };
    std::error_code error; // the versions are folders such as v180
    for (fs::directory_iterator it(folder / LR"(MSBuild\Microsoft\VC)", error), end; !error && it != end;
         it.increment(error)) {
        if (has(it->path(), L"Win32") && has(it->path(), L"x64")) {
            return true;
        }
    }
    return false;
}

/// The platform toolset CppBuilder, if one of the installed versions of Visual Studio has it; empty otherwise.
std::wstring InstalledToolset()
{
    return std::ranges::any_of(VisualStudioFolders(), HasToolset) ? kToolset : L"";
}

/// Where the paths in the settings begin: at the folder of their file, or at the first one below it, on the way to
/// the group, that has all the files they name. So one file can serve several source trees next to each other.
///
/// @param file    Of the settings, in the folder of the group or above it.
/// @param folder  Of the group.
fs::path BaseOfSettings(const json::Value& root, const fs::path& file, const fs::path& folder)
{
    std::vector<std::pair<std::wstring, std::wstring>> named; // entry and path
    for (const wchar_t* entry : {L"allProjects", L"solutionTemplate", L"makefileTemplate", L"userTemplate",
                                 L"buildFirst", L"buildLast"}) {
        named.emplace_back(entry, root.Text(entry));
    }
    for (const std::wstring& import : Texts(root.Find(L"imports"))) {
        named.emplace_back(L"imports", import);
    }
    std::erase_if(named, [](const auto& entry) { // a macro is only known to MSBuild
        return entry.second.empty() || entry.second.find(L"$(") != std::wstring::npos;
    });
    const auto missingIn = [&named](const fs::path& base) {
        std::vector<std::pair<std::wstring, std::wstring>> missing;
        std::ranges::copy_if(named, std::back_inserter(missing), [&base](const auto& entry) {
            std::error_code error;
            return !fs::exists(base / entry.second, error);
        });
        return missing;
    };
    std::vector<fs::path> bases{folder};
    while (bases.back() != file.parent_path()) {
        bases.push_back(bases.back().parent_path());
    }
    // If none has all, the message is about the one that lacks the fewest, and of several the nearest to the group.
    fs::path nearest;
    std::vector<std::pair<std::wstring, std::wstring>> missing;
    for (auto base = bases.rbegin(); base != bases.rend(); ++base) {
        auto lacking = missingIn(*base);
        if (lacking.empty()) {
            return *base;
        }
        if (nearest.empty() || lacking.size() <= missing.size()) {
            nearest = *base;
            missing = std::move(lacking);
        }
    }
    std::wstring message = file.wstring();
    for (const auto& [entry, path] : missing) {
        message += std::format(L"\nThe entry {} names a file that does not exist: {}", entry,
                               (nearest / path).lexically_normal().wstring());
    }
    throw xml::Error(message);
}

/// The settings from the folder or the nearest one above it that has some.
Settings LoadSettings(const fs::path& folder)
{
    Settings settings;
    settings.folder  = folder;
    settings.toolset = InstalledToolset();
    std::error_code error;
    fs::path at = folder;
    while (!fs::exists(at / kSettingsFile, error)) {
        if (!at.has_relative_path()) {
            return settings;
        }
        at = at.parent_path();
    }
    const fs::path file = at / kSettingsFile;
    std::string bytes;
    if (const std::wstring problem = ReadFileBytes(file, bytes); !problem.empty()) {
        throw xml::Error(L"Cannot read " + file.wstring() + L"\n" + problem);
    }
    const std::string_view text = std::string_view(bytes).substr(bytes.starts_with("\xEF\xBB\xBF") ? 3 : 0);
    const std::optional<json::Value> root = json::Parse(FromUtf8(text));
    if (!root || root->type != json::Value::Type::Object) {
        throw xml::Error(file.wstring() + L" is not valid JSON.");
    }
    const fs::path base = BaseOfSettings(*root, file, folder);
    const auto path = [&](const wchar_t* name) {
        const std::wstring value = root->Text(name);
        return value.empty() ? fs::path() : (base / value).lexically_normal();
    };
    settings.folder             = base;
    settings.toolset            = root->Find(L"toolset") ? root->Text(L"toolset") : InstalledToolset();
    settings.platforms          = Texts(root->Find(L"platforms"));
    settings.allProjects        = path(L"allProjects");
    settings.solutionTemplate   = path(L"solutionTemplate");
    settings.makefileTemplate   = path(L"makefileTemplate");
    settings.userTemplate       = path(L"userTemplate");
    settings.intermediateFolder = root->Text(L"intermediateFolder");
    settings.buildLog           = root->Text(L"buildLog");
    settings.debuggerArguments  = root->Text(L"debuggerArguments");
    settings.imports            = Texts(root->Find(L"imports"));
    settings.buildFirst         = path(L"buildFirst");
    settings.buildLast          = path(L"buildLast");
    settings.solutionFolderRoot = root->Text(L"solutionFolderRoot");
    if (const json::Value* properties = root->Find(L"properties")) {
        for (const auto& [name, value] : properties->members) {
            settings.properties.emplace_back(name, value.text);
        }
    }
    if (const json::Value* folders = root->Find(L"solutionFolders")) {
        for (const auto& [name, value] : folders->members) {
            settings.solutionFolders.emplace_back(name, Texts(&value));
        }
    }
    if (const json::Value* dependencies = root->Find(L"dependencies")) {
        for (const auto& [name, value] : dependencies->members) {
            settings.dependencies.insert_or_assign(name, Texts(&value));
        }
    }
    if (const json::Value* platforms = root->Find(L"projectPlatforms")) {
        for (const auto& [name, value] : platforms->members) {
            settings.projectPlatforms.insert_or_assign(name, Texts(&value));
        }
    }
    return settings;
}

/// Calls take for each element of that name, however deep it is.
template <typename Take>
void ForEach(const xml::Node& parent, std::wstring_view name, const Take& take)
{
    for (const xml::Node& node : parent.children) {
        if (node.name == name) {
            take(node);
        }
        ForEach(node, name, take);
    }
}

std::wstring Trimmed(std::wstring_view text)
{
    const std::vector<std::wstring> parts = msbuild::SplitList(text, L'\0');
    return parts.empty() ? std::wstring() : parts.front();
}

std::shared_ptr<const xml::Node> Read(msbuild::Files& files, const fs::path& file)
{
    std::shared_ptr<const xml::Node> root = files.Get(file);
    if (!root) {
        xml::Load(file); // tells why
        throw xml::Error(L"The file could not be read.");
    }
    return root;
}

/// Name and GUID of a project of Visual Studio or C++Builder.
Source ReadSource(msbuild::Files& files, const fs::path& file)
{
    Source source;
    source.path = file;
    source.root = Read(files, file);
    for (const xml::Node& group : source.root->children) {
        if (group.name != L"PropertyGroup") {
            continue;
        }
        if (std::wstring name = Trimmed(group.ChildText(L"SanitizedProjectName")); !name.empty()) {
            source.name = std::move(name);
        }
        if (std::wstring guid = Trimmed(group.ChildText(L"ProjectGuid")); !guid.empty()) {
            std::ranges::transform(guid, guid.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towupper(c)); });
            source.guid = std::move(guid);
        }
    }
    if (source.name.empty()) {
        source.name = file.stem().wstring();
    }
    if (source.guid.empty()) {
        throw xml::Error(L"The project has no ProjectGuid.");
    }
    return source;
}

/// A project in a run.
struct Entry {
    Source source;
    std::vector<fs::path> scanned; ///< Its sources and headers.
    std::wstring error;
    bool wanted = false;           ///< It is to be generated.
    bool upToDate = false;         ///< Its .vcxproj stays as it is, although it is wanted.
};

/// Whether the file is missing or older than the one that it is made from.
bool IsOutdated(const fs::path& file, const fs::path& from)
{
    std::error_code error;
    const fs::file_time_type made = fs::last_write_time(file, error);
    if (error) {
        return true;
    }
    const fs::file_time_type changed = fs::last_write_time(from, error);
    return !error && changed > made;
}

using Indices = std::map<std::wstring, size_t, msbuild::LessNoCase>;

std::vector<fs::path> SourcesOf(const Source& source)
{
    std::vector<fs::path> result;
    std::set<std::wstring, msbuild::LessNoCase> known;
    const auto add = [&](fs::path path) {
        path = (source.path.parent_path() / path).lexically_normal();
        if (known.insert(path.native()).second) {
            result.push_back(std::move(path));
        }
    };
    ForEach(*source.root, L"ItemGroup", [&](const xml::Node& group) {
        for (const xml::Node& item : group.children) {
            const fs::path include(item.Attribute(L"Include"));
            const std::vector<std::wstring> sources{L".cpp", L".cxx", L".cc", L".c"};
            const std::wstring extension = include.extension().wstring();
            if (item.name != L"CppCompile" && item.name != L"PCHCompile" && item.name != L"None") {
                continue;
            }
            if (Contains(sources, extension)) {
                add(include);
                add(fs::path(include).replace_extension(L".h"));
            } else if (Contains({L".h", L".hpp"}, extension)) {
                add(include);
            }
        }
    });
    return result;
}

/// The names in "#pragma comment(lib, "x.lib")", without the extension.
std::vector<std::wstring> PragmaLibraries(std::string_view text)
{
    std::vector<std::wstring> result;
    const auto space = [&](size_t at) { return std::min(text.find_first_not_of(" \t", at), text.size()); };
    for (size_t at = text.find('#'); at != std::string_view::npos; at = text.find('#', at + 1)) {
        size_t position = at + 1;
        bool matches = true;
        for (const std::string_view token : {"pragma", "comment", "(", "lib", ",", "\""}) {
            position = space(position);
            matches  = matches && text.size() - position >= token.size() &&
                      _strnicmp(text.data() + position, token.data(), token.size()) == 0;
            if (!matches) {
                break;
            }
            position += token.size();
        }
        const size_t end = matches ? text.find_first_of("\"\r\n", position) : std::string_view::npos;
        if (end != std::string_view::npos && text[end] == '"') {
            result.push_back(fs::path(std::string(text.substr(position, end - position))).stem().wstring());
        }
    }
    return result;
}

/// Whether a build event calls the program, as "...\Debug\Tool.exe".
bool Calls(std::wstring_view events, std::wstring_view program)
{
    for (size_t at = events.find_first_of(L"\\/"); at != std::wstring_view::npos;
         at = events.find_first_of(L"\\/", at + 1)) {
        if (!EqualNoCase(events.substr(at + 1, program.size()), program)) {
            continue;
        }
        size_t end = at + 1 + program.size();
        end += EqualNoCase(events.substr(std::min(end, events.size()), 4), L".exe") ? 4 : 0;
        if (end >= events.size() || std::wstring_view(L" \t\r\n\"'").find(events[end]) != std::wstring_view::npos) {
            return true;
        }
    }
    return false;
}

/// The projects that have to be built before: the packages it is linked with, the libraries in its
/// sources, those in the settings and the programs that its build events call.
std::vector<size_t> DependenciesOf(const Source& source, const std::vector<fs::path>& sources, const Indices& projects,
                                   const Settings& settings)
{
    std::vector<size_t> result;
    const auto add = [&](std::wstring_view name) {
        const auto known = projects.find(name);
        if (known != projects.end() && !EqualNoCase(name, source.name) &&
            std::ranges::find(result, known->second) == result.end()) {
            result.push_back(known->second);
        }
    };
    std::wstring type;
    ForEach(*source.root, L"ProjectType", [&](const xml::Node& node) { type = type.empty() ? Trimmed(node.text) : type; });
    if (EqualNoCase(type, L"CppPackage")) { // its property with the same purpose names all packages of the IDE
        ForEach(*source.root, L"PackageImport", [&](const xml::Node& node) {
            add(fs::path(node.Attribute(L"Include")).stem().native());
        });
    } else {
        ForEach(*source.root, L"LinkPackageImports", [&](const xml::Node& node) {
            for (const std::wstring& name : msbuild::SplitList(node.text)) {
                add(fs::path(name).stem().native());
            }
        });
    }
    for (const fs::path& file : sources) {
        std::string text;
        if (ReadFileBytes(file, text).empty()) {
            std::ranges::for_each(PragmaLibraries(text), add);
        }
    }
    if (const auto more = settings.dependencies.find(source.name); more != settings.dependencies.end()) {
        std::ranges::for_each(more->second, add);
    }
    std::wstring events;
    for (const wchar_t* event : {L"PreBuildEvent", L"PreLinkEvent", L"PostBuildEvent"}) {
        ForEach(*source.root, event, [&events](const xml::Node& node) { events += node.text + L'\n'; });
    }
    for (const auto& [name, index] : projects) {
        if (Calls(events, name)) {
            add(name);
        }
    }
    return result;
}

/// Visual Studio does not load projects that depend on each other, so the last link of a circle is left out.
void RemoveCycles(std::vector<Entry>& entries, const Indices& projects, std::vector<std::wstring>& notes)
{
    enum class State { New, Open, Done };
    std::vector<State> states(entries.size(), State::New);
    std::vector<size_t> path;
    const auto visit = [&](const auto& self, size_t index) -> void {
        states[index] = State::Open;
        path.push_back(index);
        std::erase_if(entries[index].source.dependencies, [&](size_t next) {
            if (states[next] == State::New) {
                self(self, next);
            } else if (states[next] == State::Open) {
                std::wstring circle;
                for (auto it = std::ranges::find(path, next); it != path.end(); ++it) {
                    circle += entries[*it].source.name + L" \u2192 ";
                }
                notes.push_back(L"Circular dependency " + circle + entries[next].source.name +
                                L", the last link is left out");
                return true;
            }
            return false;
        });
        path.pop_back();
        states[index] = State::Done;
    };
    for (const auto& [name, index] : projects) { // by name, so that it is always the same link
        if (states[index] == State::New) {
            visit(visit, index);
        }
    }
}

/// For comparing solutions: without what Visual Studio adds, leaves out or sorts in another way when it saves one.
void Normalize(xml::Node& node)
{
    if (node.name == L"Project") {
        std::erase_if(node.attributes, [](const auto& attribute) { return attribute.first == L"Id"; });
    }
    for (xml::Node& child : node.children) {
        Normalize(child);
    }
    if (node.name == L"Configurations") { // Debug and Release are there without being named
        const auto isDefault = [](const xml::Node& child) {
            return child.name == L"BuildType" && child.children.empty() &&
                   (child.Attribute(L"Name") == L"Debug" || child.Attribute(L"Name") == L"Release");
        };
        if (std::ranges::count(node.children, L"BuildType", &xml::Node::name) == 2 &&
            std::ranges::count_if(node.children, isDefault) == 2) {
            std::erase_if(node.children, isDefault);
        }
    }
    std::ranges::sort(node.children, {}, xml::Write);
}

size_t CountIds(const xml::Node& solution)
{
    size_t count = 0;
    ForEach(solution, L"Project", [&count](const xml::Node& node) { count += node.Attribute(L"Id").empty() ? 0 : 1; });
    return count;
}

bool SameFile(const std::string& present, const std::string& wanted)
{
    xml::Node x = xml::Parse(present);
    xml::Node y = xml::Parse(wanted);
    if (x.name == L"Solution" && y.name == L"Solution") {
        if (CountIds(x) < CountIds(y)) { // see AddIds()
            return false;
        }
        Normalize(x);
        Normalize(y);
    }
    return xml::SameContent(x, y);
}

/// Whether the file is there, but without the comment that this program puts at the beginning of its own.
bool IsForeign(const fs::path& file)
{
    std::string text;
    return ReadFileBytes(file, text).empty() && std::string_view(text).substr(0, 500).find(kGeneratedBy) ==
                                                    std::string_view::npos;
}

/// Writes the file unless it has the content already. Comments, the byte order mark and the formatting do
/// not count.
///
/// @param owner  Not empty: the generated file that has the comment. The file is only written if that is
///               not a foreign one.
/// @param from   Not empty: a file with the same content gets the current time if it is older than this one.
void WriteIfChanged(const fs::path& file, const std::string& text, const fs::path& owner, Report& report,
                    std::mutex& mutex, const fs::path& from = {})
{
    std::string present;
    bool same = false;
    if (ReadFileBytes(file, present).empty()) {
        same = present == text;
        if (!same) {
            try {
                same = SameFile(present, text);
            } catch (const xml::Error&) {
                // It is damaged, so it is replaced.
            }
        }
    }
    if (!same && !owner.empty() && IsForeign(owner)) {
        const std::lock_guard lock(mutex);
        report.foreign.push_back(owner);
        return;
    }
    const std::wstring error = same ? std::wstring() : WriteFileBytes(file, text);
    if (same && !from.empty() && IsOutdated(file, from)) {
        std::error_code ignored; // it is only looked at once more the next time
        fs::last_write_time(file, fs::file_time_type::clock::now(), ignored);
    }
    const std::lock_guard lock(mutex);
    if (!error.empty()) {
        report.errors.push_back(L"Cannot write " + file.wstring() + L": " + error);
    } else if (same) {
        ++report.unchanged;
    } else {
        report.written.push_back(file);
    }
}

std::wstring SolutionPath(const fs::path& folder, const fs::path& path)
{
    return Replace(RelativePath(folder, path), L"\\", L"/");
}

/// The solution folder of a project; empty for none.
std::wstring SolutionFolder(const Source& source, const Settings& settings)
{
    for (const auto& [folder, names] : settings.solutionFolders) {
        if (Contains(names, source.name)) {
            return folder;
        }
    }
    if (settings.solutionFolderRoot.empty()) {
        return {};
    }
    // The folder on the disk right below the root, if it is one of those.
    const std::vector<std::wstring> parts =
        msbuild::SplitList(RelativePath(settings.folder / settings.solutionFolderRoot, source.path), L'\\');
    for (const auto& [folder, names] : settings.solutionFolders) {
        if (EqualNoCase(folder, parts.front())) {
            return folder;
        }
    }
    return {};
}

/// Such a list is sorted by name as people do it.
bool LessByName(std::wstring_view a, std::wstring_view b)
{
    return CompareStringEx(LOCALE_NAME_INVARIANT, NORM_IGNORECASE | SORT_STRINGSORT, a.data(),
                           static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), nullptr, nullptr,
                           0) == CSTR_LESS_THAN;
}

/// What a solution holds besides the projects of the group.
xml::Node SolutionBase(const Settings& settings, const std::vector<Configuration>& configurations,
                       const fs::path& folder)
{
    if (settings.solutionTemplate.empty()) {
        xml::Node solution{L"Solution", {}, {}, {}, {}};
        xml::Node all{L"Configurations", {}, {}, {}, {}};
        for (const auto& [element, member] : {std::pair{L"BuildType", &Configuration::name},
                                              std::pair{L"Platform", &Configuration::platform}}) {
            for (const Configuration& configuration : configurations) {
                xml::Node node{element, {}, {{L"Name", configuration.*member}}, {}, {}};
                if (std::ranges::none_of(all.children,
                                         [&node](const xml::Node& other) { return xml::SameContent(node, other); })) {
                    all.children.push_back(std::move(node));
                }
            }
        }
        solution.children.push_back(std::move(all));
        return solution;
    }
    xml::Node solution = xml::Load(settings.solutionTemplate);
    for (xml::Node& node : solution.children) {
        if (node.name == L"Configurations") {
            std::erase_if(node.children, [&](const xml::Node& child) {
                return child.name == L"Platform" &&
                       std::ranges::none_of(configurations, [&child](const Configuration& configuration) {
                           return EqualNoCase(configuration.platform, child.Attribute(L"Name"));
                       });
            });
        }
    }
    // The paths of the template begin at the settings, those of the solution at its own folder.
    const auto rebase = [&](const auto& self, xml::Node& parent) -> void {
        for (xml::Node& node : parent.children) {
            for (auto& [name, value] : node.attributes) {
                if ((node.name == L"Project" && name == L"Path") ||
                    (node.name == L"BuildDependency" && name == L"Project")) {
                    value = SolutionPath(folder, settings.folder / value);
                }
            }
            self(self, node);
        }
    };
    rebase(rebase, solution);
    return solution;
}

xml::Node* FindProject(xml::Node& parent, std::wstring_view path)
{
    for (xml::Node& node : parent.children) {
        if (node.name == L"Project" && EqualNoCase(node.Attribute(L"Path"), path)) {
            return &node;
        }
        if (xml::Node* below = FindProject(node, path)) {
            return below;
        }
    }
    return nullptr;
}

/// Gives each project its GUID. Without that devenv.com adds it itself while it builds, and that build fails for Release.
void AddIds(xml::Node& parent, const fs::path& folder, const std::map<std::wstring, std::wstring, msbuild::LessNoCase>& known,
            msbuild::Files& files)
{
    for (xml::Node& node : parent.children) {
        if (node.name == L"Project" && node.Attribute(L"Id").empty()) {
            const std::wstring path(node.Attribute(L"Path"));
            const auto generated = known.find(path);
            std::wstring guid;
            try {
                guid = generated != known.end() ? generated->second
                                                : ReadSource(files, (folder / path).lexically_normal()).guid;
            } catch (const xml::Error&) { // a project of another kind in the template
            }
            std::erase_if(guid, [](wchar_t c) { return c == L'{' || c == L'}'; });
            std::ranges::transform(guid, guid.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
            if (!guid.empty()) {
                node.attributes.emplace_back(L"Id", std::move(guid));
            }
        }
        AddIds(node, folder, known, files);
    }
}

/// @param projects  Those of the solution.
/// @param own       What the group itself says about their dependencies, by project.
std::string MakeSolution(const std::vector<Entry>& entries, std::vector<size_t> projects,
                         const std::map<size_t, std::vector<size_t>>& own, const Settings& settings,
                         const std::vector<Configuration>& configurations, const fs::path& file, msbuild::Files& files)
{
    const fs::path folder = file.parent_path();
    const auto pathOf = [&](size_t index) { return SolutionPath(folder, entries[index].source.AsReference().path); };
    std::ranges::stable_sort(projects, [&](size_t a, size_t b) {
        return LessByName(entries[a].source.name, entries[b].source.name);
    });

    xml::Node solution = SolutionBase(settings, configurations, folder);
    std::vector<xml::Node>& nodes = solution.children;
    const auto firstOf = [&nodes](std::wstring_view name) { return std::ranges::find(nodes, name, &xml::Node::name); };
    for (const size_t index : projects) {
        xml::Node project{L"Project", {}, {{L"Path", pathOf(index)}}, {}, {}};
        if (const auto more = own.find(index); more != own.end()) {
            for (const size_t dependency : more->second) {
                project.children.push_back({L"BuildDependency", {}, {{L"Project", pathOf(dependency)}}, {}, {}});
            }
        }
        std::vector<std::wstring> missing; // platforms of the solution
        for (const Configuration& configuration : configurations) {
            const std::vector<Configuration>& ofProject = entries[index].source.configurations;
            if (std::ranges::find(ofProject, configuration.platform, &Configuration::platform) == ofProject.end() &&
                !Contains(missing, configuration.platform)) {
                missing.push_back(configuration.platform);
                const std::wstring all = L"*|" + configuration.platform;
                project.children.push_back(
                    {L"Platform", {}, {{L"Solution", all}, {L"Project", ofProject.front().platform}}, {}, {}});
                project.children.push_back({L"Build", {}, {{L"Solution", all}, {L"Project", L"false"}}, {}, {}});
            }
        }
        const std::wstring group = SolutionFolder(entries[index].source, settings);
        if (group.empty()) {
            const auto before = firstOf(L"Folder");
            nodes.insert(before != nodes.end() ? before : firstOf(L"Properties"), std::move(project));
            continue;
        }
        const std::wstring name = L'/' + group + L'/';
        auto at = std::ranges::find_if(nodes, [&name](const xml::Node& node) {
            return node.name == L"Folder" && EqualNoCase(node.Attribute(L"Name"), name);
        });
        if (at == nodes.end()) {
            at = std::ranges::find_if(nodes, [&name](const xml::Node& node) {
                return node.name == L"Folder" && LessByName(name, node.Attribute(L"Name"));
            });
            at = nodes.insert(at != nodes.end() ? at : firstOf(L"Properties"),
                              xml::Node{L"Folder", {}, {{L"Name", name}}, {}, {}});
        }
        at->children.push_back(std::move(project));
    }

    if (!settings.buildLast.empty()) {
        const std::wstring path = SolutionPath(folder, settings.buildLast);
        xml::Node* last = FindProject(solution, path);
        if (!last) {
            const auto before = firstOf(L"Folder");
            last = &*nodes.insert(before != nodes.end() ? before : firstOf(L"Properties"),
                                  xml::Node{L"Project", {}, {{L"Path", path}}, {}, {}});
        }
        for (const size_t index : projects) {
            last->children.push_back({L"BuildDependency", {}, {{L"Project", pathOf(index)}}, {}, {}});
        }
    }
    if (!settings.buildFirst.empty()) {
        const std::wstring path = SolutionPath(folder, settings.buildFirst);
        if (!FindProject(solution, path)) {
            const auto before = firstOf(L"Folder");
            nodes.insert(before != nodes.end() ? before : firstOf(L"Properties"),
                         xml::Node{L"Project", {}, {{L"Path", path}}, {}, {}});
        }
    }
    std::map<std::wstring, std::wstring, msbuild::LessNoCase> guids; // by path
    for (const size_t index : projects) {
        guids.emplace(pathOf(index), entries[index].source.guid);
    }
    AddIds(solution, folder, guids, files);
    return std::format("<!-- {}. -->\r\n", kGeneratedBy) + xml::Write(solution);
}

/// The platforms that C++Builder shows for the project.
std::vector<std::wstring> EnabledPlatforms(const Source& source)
{
    std::vector<std::wstring> result;
    ForEach(*source.root, L"Platforms", [&result](const xml::Node& node) {
        for (const xml::Node& platform : node.children) {
            if (const std::wstring name(platform.Attribute(L"value"));
                EqualNoCase(Trimmed(platform.text), L"True") && !Contains(result, name)) {
                result.push_back(name);
            }
        }
    });
    return result;
}

/// Debug and Release for the platforms, which may be named as in C++Builder or in Visual Studio.
std::vector<Configuration> DebugAndRelease(const std::vector<std::wstring>& platforms)
{
    const bool modern = Contains(platforms, L"Win64x") || Contains(platforms, L"x64");
    std::vector<Configuration> result;
    if (Contains(platforms, L"Win32") || (!modern && !Contains(platforms, L"Win64"))) {
        result = {{L"Debug", L"Win32", L"Win32"}, {L"Release", L"Win32", L"Win32"}};
    }
    if (modern || Contains(platforms, L"Win64")) {
        const wchar_t* platform = modern ? L"Win64x" : L"Win64";
        result.push_back({L"Debug", L"x64", platform});
        result.push_back({L"Release", L"x64", platform});
    }
    return result;
}

/// For the platforms in the settings, those of the project before those of all. Without any, it is Win32 and
/// x64 for the toolset, and otherwise those that one of the projects has enabled.
std::vector<Configuration> ConfigurationsOf(const Source& source, const Settings& settings,
                                            const std::vector<std::wstring>& enabledByAny)
{
    for (const std::wstring& name : {source.name, source.path.stem().wstring()}) {
        if (const auto own = settings.projectPlatforms.find(name);
            own != settings.projectPlatforms.end() && !own->second.empty()) {
            return DebugAndRelease(own->second);
        }
    }
    if (!settings.platforms.empty() || settings.toolset.empty()) {
        return DebugAndRelease(settings.platforms.empty() ? enabledByAny : settings.platforms);
    }
    std::vector<Configuration> result = DebugAndRelease({L"Win32", L"Win64x"});
    const std::vector<std::wstring> enabled = EnabledPlatforms(source);
    for (Configuration& configuration : result) {
        configuration.optional = !Contains(enabled, configuration.bdsPlatform);
    }
    return result;
}

/// Those that the existing .vcxproj has too, as the generator may have left some out. All of them if it names none.
std::vector<Configuration> ExistingOf(std::vector<Configuration> configurations, const xml::Node* project)
{
    std::vector<std::wstring> keys;
    if (project) {
        ForEach(*project, L"ProjectConfiguration",
                [&keys](const xml::Node& node) { keys.emplace_back(node.Attribute(L"Include")); });
    }
    const auto missing = [&keys](const Configuration& configuration) { return !Contains(keys, configuration.Key()); };
    if (!std::ranges::all_of(configurations, missing)) {
        std::erase_if(configurations, missing);
    }
    return configurations;
}

class Run {
public:
    Run(const Request& request, LoadProgress& progress, const std::stop_token& stop)
        : request_(request), progress_(progress), stop_(stop)
    {
    }

    Report Execute();

private:
    bool Canceled()
    {
        report_.canceled = report_.canceled || stop_.stop_requested();
        return report_.canceled;
    }
    void AddProjects(const std::vector<fs::path>& paths, bool ofGroup);
    void ReadProjects();
    void FindDependencies();
    std::map<size_t, std::vector<size_t>> GroupDependencies() const;
    void FindConfigurations();
    void WriteProjects();
    void AddTargets();
    std::vector<Configuration> SolutionConfigurations() const;

    const Request& request_;
    LoadProgress& progress_;
    const std::stop_token& stop_;
    Report report_;
    std::mutex mutex_; ///< For the report.
    msbuild::Files files_;
    Settings settings_;
    std::vector<Entry> entries_;
    std::vector<size_t> group_; ///< Those of the solution.
    Indices byName_;
};

void Run::AddProjects(const std::vector<fs::path>& paths, bool ofGroup)
{
    for (const fs::path& path : paths) {
        auto known = std::ranges::find_if(entries_, [&path](const Entry& entry) {
            return EqualNoCase(entry.source.path.native(), path.native());
        });
        if (known == entries_.end()) {
            known = entries_.emplace(entries_.end());
            known->source.path = path;
            known->upToDate = request_.outdatedOnly && ofGroup && !IsOutdated(known->source.AsReference().path, path);
        }
        const size_t index = static_cast<size_t>(known - entries_.begin());
        if (ofGroup && std::ranges::find(group_, index) == group_.end()) {
            group_.push_back(index);
        }
        known->wanted = known->wanted || (request_.only.empty() ? ofGroup : EqualNoCase(path.native(), request_.only.native()));
    }
}

void Run::ReadProjects()
{
    ParallelFor(entries_.size(), stop_, [this](size_t i) {
        Entry& entry = entries_[i];
        try {
            entry.source  = ReadSource(files_, fs::path(entry.source.path));
            entry.scanned = SourcesOf(entry.source);
        } catch (const xml::Error& error) {
            entry.error = error.Message();
        } catch (const std::exception&) {
            entry.error = L"The project could not be read.";
        }
        ++progress_.done;
    });
    for (size_t i = 0; i < entries_.size() && !Canceled(); ++i) {
        Entry& entry = entries_[i];
        if (!entry.error.empty()) {
            (entry.wanted ? report_.errors : report_.notes)
                .push_back(L"Cannot read " + entry.source.path.wstring() + L": " + entry.error);
        } else if (const auto [known, added] = byName_.emplace(entry.source.name, i); !added) {
            report_.notes.push_back(std::format(L"There are two projects {}. {} is left out, {} is used", entry.source.name,
                                                entry.source.path.wstring(),
                                                entries_[known->second].source.path.wstring()));
            entries_[known->second].wanted = entries_[known->second].wanted || entry.wanted;
            entry.wanted = false;
            const auto listed = std::ranges::find(group_, i);
            if (listed != group_.end()) {
                *listed = known->second;
            }
        }
    }
    std::vector<size_t> once;
    std::ranges::copy_if(group_, std::back_inserter(once), [&once](size_t index) {
        return std::ranges::find(once, index) == once.end();
    });
    group_ = std::move(once);
}

void Run::FindDependencies()
{
    ParallelFor(entries_.size(), stop_, [this](size_t i) {
        Entry& entry = entries_[i];
        try {
            if (entry.error.empty()) {
                entry.source.dependencies = DependenciesOf(entry.source, entry.scanned, byName_, settings_);
            }
        } catch (const std::exception&) {
            const std::lock_guard lock(mutex_);
            report_.errors.push_back(L"The dependencies of " + entry.source.name + L" could not be found.");
        }
        ++progress_.done;
    });
    if (!settings_.allProjects.empty()) { // otherwise it may well be in another group
        for (const Entry& entry : entries_) {
            const auto more = settings_.dependencies.find(entry.source.name);
            if (!entry.wanted || more == settings_.dependencies.end()) {
                continue;
            }
            for (const std::wstring& name : more->second) {
                if (!byName_.contains(name)) {
                    report_.notes.push_back(std::format(L"{} depends on {} in the settings, but {} does not have that",
                                                        entry.source.name, name,
                                                        settings_.allProjects.filename().wstring()));
                }
            }
        }
    }
    if (!Canceled()) {
        RemoveCycles(entries_, byName_, report_.notes);
    }
}

/// The dependencies in the group itself. They apply to this solution only, so they do not belong into
/// the projects. Those that the projects have anyway are left out.
std::map<size_t, std::vector<size_t>> Run::GroupDependencies() const
{
    std::map<size_t, std::vector<size_t>> result;
    if (request_.group.empty()) {
        return result;
    }
    const fs::path folder = request_.group.parent_path();
    const auto find = [&](std::wstring_view include) {
        const fs::path path = (folder / include).lexically_normal();
        const auto entry = std::ranges::find_if(group_, [&](size_t index) {
            return EqualNoCase(entries_[index].source.path.native(), path.native());
        });
        return entry != group_.end() ? *entry : kNone;
    };
    // Whether the first one is built after the second one already, also by way of others.
    const auto reaches = [&](const auto& self, size_t from, size_t to, std::vector<bool>& seen) -> bool {
        if (from == to) {
            return true;
        }
        if (seen[from]) {
            return false;
        }
        seen[from] = true;
        const auto next = [&](size_t index) { return self(self, index, to, seen); };
        const auto more = result.find(from);
        return std::ranges::any_of(entries_[from].source.dependencies, next) ||
               (more != result.end() && std::ranges::any_of(more->second, next));
    };
    const xml::Node root = xml::Load(request_.group);
    ForEach(root, L"Projects", [&](const xml::Node& node) {
        const size_t project = find(node.Attribute(L"Include"));
        for (const std::wstring& include : msbuild::SplitList(node.ChildText(L"Dependencies"))) {
            const size_t dependency = find(include);
            if (project == kNone || dependency == kNone) {
                continue;
            }
            std::vector<bool> there(entries_.size());
            std::vector<bool> back(entries_.size());
            if (!reaches(reaches, project, dependency, there) && !reaches(reaches, dependency, project, back)) {
                result[project].push_back(dependency);
            }
        }
    });
    return result;
}

void Run::FindConfigurations()
{
    std::vector<std::wstring> enabled;
    for (const Entry& entry : entries_) {
        if (entry.wanted && entry.source.root) {
            for (const std::wstring& platform : EnabledPlatforms(entry.source)) {
                if (!Contains(enabled, platform)) {
                    enabled.push_back(platform);
                }
            }
        }
    }
    for (Entry& entry : entries_) {
        if (entry.wanted && entry.source.root) {
            entry.source.configurations = ConfigurationsOf(entry.source, settings_, enabled);
            if (entry.upToDate) {
                entry.source.configurations = ExistingOf(std::move(entry.source.configurations),
                                                         files_.Get(entry.source.AsReference().path).get());
                ++report_.unchanged;
            }
        }
    }
}

/// Those that one of its projects has.
std::vector<Configuration> Run::SolutionConfigurations() const
{
    std::vector<Configuration> result;
    for (const wchar_t* platform : {L"Win32", L"x64"}) {
        for (const size_t index : group_) {
            const std::vector<Configuration>& own = entries_[index].source.configurations;
            if (std::ranges::find(own, platform, &Configuration::platform) != own.end()) {
                std::ranges::copy_if(own, std::back_inserter(result), [platform](const Configuration& configuration) {
                    return configuration.platform == platform;
                });
                break;
            }
        }
    }
    return result;
}

void Run::WriteProjects()
{
    std::vector<size_t> wanted;
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].wanted && !entries_[i].upToDate && entries_[i].error.empty()) {
            wanted.push_back(i);
        }
    }
    if (wanted.empty()) {
        return;
    }
    const fs::path root = BdsLibFolder().parent_path();
    bcb::SwitchReader switches(files_, root);
    std::vector<std::wstring> tools;
    std::ranges::transform(byName_, std::back_inserter(tools), [](const auto& entry) { return entry.first; });
    const Context context{settings_, tools, files_, switches, root.filename().wstring()};

    std::optional<Reference> first;
    if (!settings_.buildFirst.empty()) {
        try {
            first = ReadSource(files_, settings_.buildFirst).AsReference();
        } catch (const xml::Error& error) {
            throw xml::Error(L"Cannot read " + settings_.buildFirst.wstring() + L"\n" + error.Message());
        }
    }
    ParallelFor(wanted.size(), stop_, [&](size_t i) {
        Source& source = entries_[wanted[i]].source;
        std::wstring error;
        try {
            std::vector<Reference> references;
            if (first) {
                references.push_back(*first);
            }
            for (const size_t dependency : source.dependencies) {
                references.push_back(entries_[dependency].source.AsReference());
            }
            const ProjectFiles files = MakeProject(context, source, references);
            source.configurations    = files.configurations;
            const fs::path file = source.AsReference().path;
            const fs::path owner = request_.replace ? fs::path() : file;
            // The filters first, as the project gets the comment.
            WriteIfChanged(fs::path(file) += L".filters", files.filters, owner, report_, mutex_);
            WriteIfChanged(file, files.project, owner, report_, mutex_, request_.outdatedOnly ? source.path : fs::path());
            // Visual Studio keeps the settings of the user in this one, so it is only made once.
            std::error_code ignored;
            if (const fs::path user = fs::path(file) += L".user"; !files.user.empty() && !fs::exists(user, ignored)) {
                WriteIfChanged(user, files.user, {}, report_, mutex_);
            }
            const std::lock_guard lock(mutex_);
            ++report_.projects;
            if (!files.makefileReason.empty() && !settings_.toolset.empty()) { // without one, all of them are
                report_.makefiles.push_back(source.name + L": " + files.makefileReason);
            }
            for (const std::wstring& note : files.notes) {
                report_.notes.push_back(source.name + L": " + note);
            }
        } catch (const xml::Error& problem) {
            error = problem.Message();
        } catch (const std::exception&) {
            error = L"The project could not be generated.";
        }
        if (!error.empty()) {
            const std::lock_guard lock(mutex_);
            report_.errors.push_back(source.name + L": " + error);
        }
        ++progress_.done;
    });
}

void Run::AddTargets()
{
    for (const Entry& entry : entries_) {
        if (!entry.wanted || !entry.error.empty()) {
            continue;
        }
        for (const Configuration& own : entry.source.configurations) {
            if (std::ranges::none_of(report_.targets, [&own](const Target& target) {
                    return target.configuration == own.name && target.bdsPlatform == own.bdsPlatform;
                })) {
                report_.targets.push_back({own.name, own.platform, own.bdsPlatform});
            }
        }
    }
}

Report Run::Execute()
{
    try {
        const fs::path& start = request_.group.empty() ? request_.projects.front() : request_.group;
        settings_ = LoadSettings(start.parent_path());
        AddProjects(request_.projects, true);
        const auto toWrite = [](const Entry& entry) { return entry.wanted && !entry.upToDate; };
        const bool projects = std::ranges::any_of(entries_, toWrite);
        // To replace files is the second run, in which the projects of the first one are up to date already.
        const bool solution = request_.only.empty() &&
                              (projects || !request_.outdatedOnly || request_.replace || request_.group.empty() ||
                               IsOutdated(request_.solution, request_.group));
        const bool anything = projects || solution; // otherwise only the targets are of interest
        if (!anything && !request_.only.empty()) {
            entries_.clear();
            group_.clear();
            AddProjects({request_.only}, true);
        }
        if (anything && !settings_.allProjects.empty()) {
            std::string text;
            if (const std::wstring error = ReadFileBytes(settings_.allProjects, text); !error.empty()) {
                throw xml::Error(L"Cannot read " + settings_.allProjects.wstring() + L"\n" + error);
            }
            AddProjects(ProjectPaths(settings_.allProjects, text), false);
        }
        progress_.total = (anything ? 2 : 1) * entries_.size() +
                          static_cast<size_t>(std::ranges::count_if(entries_, toWrite));

        ReadProjects();
        if (Canceled()) {
            return std::move(report_);
        }
        if (anything) {
            FindDependencies();
        }
        if (Canceled()) {
            return std::move(report_);
        }
        FindConfigurations();
        if (anything) {
            WriteProjects();
        }
        AddTargets();
        // A solution without one of its projects would be worse than the old one.
        if (!Canceled() && solution && report_.errors.empty()) {
            WriteIfChanged(request_.solution,
                           MakeSolution(entries_, group_, GroupDependencies(), settings_, SolutionConfigurations(),
                                        request_.solution, files_),
                           request_.replace ? fs::path() : request_.solution, report_, mutex_,
                           request_.outdatedOnly ? request_.group : fs::path());
        }
    } catch (const xml::Error& error) {
        report_.errors.push_back(error.Message());
    } catch (const std::exception&) { // such as no memory; it must not end the process
        report_.errors.push_back(L"The files could not be generated.");
    }
    for (std::vector<std::wstring>* lines : {&report_.makefiles, &report_.notes, &report_.errors}) {
        std::ranges::stable_sort(*lines, LessByName); // the threads finish in any order
    }
    std::ranges::sort(report_.written);
    std::ranges::sort(report_.foreign);
    report_.foreign.erase(std::ranges::unique(report_.foreign).begin(), report_.foreign.end());
    return std::move(report_);
}

} // namespace

fs::path FindDevenv()
{
    std::vector<fs::path> folders = VisualStudioFolders();
    std::ranges::stable_partition(folders, HasToolset);
    for (const fs::path& folder : folders) {
        std::error_code error; // the Build Tools have none
        if (fs::path devenv = folder / LR"(Common7\IDE\devenv.com)"; fs::exists(devenv, error)) {
            return devenv;
        }
    }
    return {};
}

namespace {

void WriteTemporary(const xml::Node& solution, const fs::path& file)
{
    if (IsForeign(file)) {
        throw xml::Error(file.wstring() + L" does not come from CbprojEditor. The build needs this name for a temporary file.");
    }
    if (const std::wstring error = WriteFileBytes(file, std::format("<!-- {}. -->\r\n", kGeneratedBy) + xml::Write(solution));
        !error.empty()) {
        throw xml::Error(L"Cannot write " + file.wstring() + L"\n" + error);
    }
}

} // namespace

void WriteBuildSolution(const fs::path& solution, const fs::path& file)
{
    xml::Node root = xml::Load(solution);
    std::erase_if(root.children, [](const xml::Node& node) {
        return node.name == L"Properties" && EqualNoCase(node.Attribute(L"Name"), L"VisualSVN");
    });
    WriteTemporary(root, file);
}

void WriteBuildSolution(const fs::path& project, const std::vector<Target>& targets, const fs::path& file)
{
    std::vector<Configuration> configurations;
    for (const Target& target : targets) {
        configurations.push_back({target.configuration, target.platform, target.bdsPlatform});
    }
    const fs::path folder = file.parent_path();
    xml::Node root = SolutionBase({}, configurations, folder);
    root.children.push_back({L"Project", {}, {{L"Path", SolutionPath(folder, project)}}, {}, {}});
    msbuild::Files files;
    AddIds(root, folder, {}, files);
    WriteTemporary(root, file);
}

Report Generate(const Request& request, LoadProgress& progress, const std::stop_token& stop)
{
    if (request.projects.empty()) {
        Report report;
        report.errors.push_back(L"There is no project.");
        return report;
    }
    return Run(request, progress, stop).Execute();
}

void Generator::Start(Request request, HWND window, UINT message)
{
    Cancel();
    progress_.done  = 0;
    progress_.total = 0;
    thread_ = std::jthread([this, window, message, run = run_, request = std::move(request)](std::stop_token stop) {
        report_ = std::make_unique<Report>(Generate(request, progress_, stop));
        PostMessageW(window, message, run, 0);
    });
}

void Generator::Cancel()
{
    if (Running()) {
        thread_.request_stop();
        thread_.join();
    }
    report_.reset();
    ++run_;
}

std::unique_ptr<Report> Generator::Take(WPARAM run)
{
    if (run != run_ || !Running()) {
        return nullptr;
    }
    thread_.join();
    return std::move(report_);
}

} // namespace vs
