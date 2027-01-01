#include "Project.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <climits>
#include <cwchar>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <regex>
#include <set>

#include "BdsLib.h"
#include "StudioVariables.h"
#include "TextFile.h"
#include "ToolFile.h"
#include "Xml.h"

namespace fs = std::filesystem;

namespace {

struct Item {
    std::wstring type;
    SourceFile file;
    std::wstring header;   // DependentOn
    std::wstring formType; // "dfm" or "fmx" if the unit has a form
    int buildOrder = INT_MAX;
    bool claimed = false;  // shown below its unit
};

SourceFile MakeFile(const fs::path& directory, std::wstring_view include)
{
    const fs::path relative(include);
    SourceFile file;
    file.name = relative.filename().wstring();
    file.path = include.find(L"$(") != std::wstring_view::npos
                    ? std::wstring(include)
                    : (directory / relative).lexically_normal().wstring();
    file.sections.push_back({L"File", {{L"Name", file.name}, {L"Path", file.path}}});
    return file;
}

bool IsUnitSource(const std::wstring& path)
{
    const std::wstring extension = fs::path(path).extension().wstring();
    for (const wchar_t* known : {L".cpp", L".cc", L".cxx", L".c", L".pas"}) {
        if (EqualNoCase(extension, known)) {
            return true;
        }
    }
    return false;
}

void SortByName(std::vector<SourceFile>& files)
{
    std::ranges::stable_sort(files, [](const SourceFile& a, const SourceFile& b) {
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
}

std::vector<SourceFile> BuildFiles(const fs::path& directory, std::vector<Item> items)
{
    std::ranges::stable_sort(items, {}, &Item::buildOrder);

    const auto claim = [&items](const std::wstring& path) {
        for (Item& item : items) {
            if (EqualNoCase(item.file.path, path)) {
                item.claimed = true;
            }
        }
    };

    for (Item& item : items) {
        if (!IsUnitSource(item.file.path)) {
            continue;
        }
        std::vector<SourceFile> members;
        if (!item.header.empty()) {
            SourceFile header = MakeFile(directory, item.header);
            // Its own item, if there is one, says more than the unit's reference to it.
            const auto own = std::ranges::find_if(
                items, [&header](const Item& other) { return EqualNoCase(other.file.path, header.path); });
            members.push_back(own != items.end() ? own->file : std::move(header));
        }
        // The form is an item of its own (FormResources) that shares only the name with its unit.
        const std::wstring stem = fs::path(item.file.path).replace_extension().wstring();
        const auto form = std::ranges::find_if(items, [&stem](const Item& other) {
            return other.type == L"FormResources" &&
                   EqualNoCase(fs::path(other.file.path).replace_extension().wstring(), stem);
        });
        if (form != items.end()) {
            members.push_back(form->file);
        } else if (!item.formType.empty()) {
            SourceFile file;
            file.path = stem + L'.' + item.formType;
            file.name = fs::path(file.path).filename().wstring();
            file.sections.push_back({L"File", {{L"Name", file.name}, {L"Path", file.path}}});
            members.push_back(std::move(file));
        }
        if (members.empty()) {
            continue;
        }
        for (const SourceFile& member : members) {
            claim(member.path);
        }
        members.push_back(item.file);
        SortByName(members);
        item.file.members = std::move(members);
    }

    std::vector<SourceFile> files;
    for (Item& item : items) {
        if (!item.claimed) {
            files.push_back(std::move(item.file));
        }
    }
    return files;
}

std::vector<VirtualFolder> ReadFolders(const xml::Node& parent)
{
    std::vector<VirtualFolder> folders;
    for (const xml::Node& node : parent.children) {
        if (node.name != L"VFOLDER" || node.Attribute(L"ID").empty()) {
            continue;
        }
        VirtualFolder folder;
        folder.id       = node.Attribute(L"ID");
        folder.name     = node.Attribute(L"name");
        folder.children = ReadFolders(node);
        folder.sections = {{L"Virtual folder", {{L"Name", folder.name}, {L"ID", folder.id}}}};
        folders.push_back(std::move(folder));
    }
    return folders;
}

struct ConfigurationItem {
    std::wstring name;
    std::wstring key;
    std::wstring parent;
};

/// The property groups by the key in their condition: "Cfg_1" for a configuration on all
/// platforms, "Cfg_1_Win64x" for it on one platform.
using KeyedProperties = std::map<std::wstring, std::vector<Property>>;

std::vector<Property> ReadProperties(const xml::Node& group)
{
    std::vector<Property> properties;
    for (const xml::Node& node : group.children) {
        properties.push_back({node.name, node.text, node.children.empty() ? node.extent.begin : Property::kReadOnly});
    }
    return properties;
}

/// For another file than the one of the project or group itself.
std::vector<Property> ReadOnly(std::vector<Property> properties)
{
    for (Property& property : properties) {
        property.position = Property::kReadOnly;
    }
    return properties;
}

/// Everything the project sets, by key.
struct Settings {
    KeyedProperties properties;
    std::map<std::wstring, std::vector<OptionSet>> optionSets;
};

/// The key of a group that holds settings, whose condition is '$(Key)'!='', or of an option set's
/// import, which adds "And Exists('...')". The groups that only switch keys on have another
/// condition and yield nothing.
std::optional<std::wstring> SettingsKey(std::wstring_view condition)
{
    static const std::wregex pattern(LR"(\s*'\$\((\w+)\)'\s*!=\s*''\s*(?:[Aa][Nn][Dd]\s+Exists\(.*\)\s*)?)");
    std::wcmatch match;
    if (std::regex_match(condition.data(), condition.data() + condition.size(), match, pattern)) {
        return match[1].str();
    }
    return std::nullopt;
}

/// The configuration and those it derives from, the nearest first, so "Base" is the last.
std::vector<ConfigurationItem> WithParents(const std::vector<ConfigurationItem>& items, const std::wstring& name)
{
    std::vector<ConfigurationItem> result;
    auto item = std::ranges::find_if(
        items, [&name](const ConfigurationItem& other) { return EqualNoCase(other.name, name); });
    while (item != items.end() && result.size() < items.size()) { // a cycle ends, too
        result.push_back(*item);
        item = std::ranges::find(items, item->parent, &ConfigurationItem::key);
    }
    return result;
}

/// The values of MSBuild properties for one configuration and platform, by name.
using Values = std::map<std::wstring, std::wstring, studio::LessNoCase>;

std::wstring ValueOf(const Values& values, const std::wstring& name)
{
    const auto it = values.find(name);
    return it != values.end() ? it->second : std::wstring();
}

/// Replaces the macros. As in MSBuild an unknown one is an environment variable, first of C++Builder, or empty.
std::wstring Expand(const std::wstring& text, const Values& values)
{
    std::wstring result;
    size_t position = 0;
    for (;;) {
        const size_t begin = text.find(L"$(", position);
        const size_t end = begin == std::wstring::npos ? begin : text.find(L')', begin);
        if (end == std::wstring::npos) {
            return result + text.substr(position);
        }
        const std::wstring name = text.substr(begin + 2, end - begin - 2);
        result += text.substr(position, begin - position);
        result += values.contains(name) ? ValueOf(values, name) : studio::ValueOf(name);
        position = end + 1;
    }
}

void Apply(Values& values, const std::vector<Property>& properties)
{
    for (const Property& property : properties) {
        values.insert_or_assign(property.name, Expand(property.value, values));
    }
}

/// The folders of C++Builder by their macros, such as BDSCOMMONDIR. MSBuild has them from the file in which the IDE keeps
/// its environment variables, unless rsvars.bat has set them.
const Values& StudioFolders()
{
    static const Values folders = [] {
        Values values;
        const fs::path& lib = BdsLibFolder();
        if (lib.empty()) {
            return values;
        }
        const fs::path root = lib.parent_path();
        values = {{L"BDS", root.wstring()}, {L"BDSLIB", lib.wstring()}};
        std::string text;
        const fs::path file = fs::path(EnvironmentVariable(L"APPDATA")) / L"Embarcadero" / L"BDS" / root.filename() / L"environment.proj";
        if (!ReadFileBytes(file, text).empty()) {
            return values;
        }
        try {
            for (const xml::Node& group : xml::Parse(text).children) {
                for (const xml::Node& property : group.children) {
                    if (EqualNoCase(std::wstring_view(property.name).substr(0, 3), L"BDS") && !values.contains(property.name)) {
                        const std::wstring variable = EnvironmentVariable(property.name.c_str());
                        values.emplace(property.name, variable.empty() ? Expand(property.text, values) : variable);
                    }
                }
            }
        } catch (const xml::Error&) { // the rest is known without it
        }
        return values;
    }();
    return folders;
}

/// What the project and its option sets set, without the defaults of C++Builder. A value can refer to
/// the one before, as in "Lib;$(ILINK_LibraryPath)".
///
/// @param texts  Gets the values as they are written.
Values Evaluate(const std::vector<Property>& general, const Settings& settings,
                const std::vector<ConfigurationItem>& configurations, const std::wstring& configuration,
                const std::wstring& platform, Values* texts = nullptr)
{
    Values values = StudioFolders();
    const auto apply = [&](const std::vector<Property>& properties) {
        Apply(values, properties);
        if (texts) {
            for (const Property& property : properties) {
                texts->insert_or_assign(property.name, property.value);
            }
        }
    };
    apply(general);
    values.insert_or_assign(L"Config", configuration);
    values.insert_or_assign(L"Platform", platform);
    const std::vector<ConfigurationItem> chain = WithParents(configurations, configuration);
    for (auto item = chain.rbegin(); item != chain.rend(); ++item) {
        for (const std::wstring& key : {item->key, item->key + L'_' + platform}) {
            if (const auto sets = settings.optionSets.find(key); sets != settings.optionSets.end()) {
                for (const OptionSet& set : sets->second) {
                    for (const PropertySection& options : set.options) {
                        if (options.title.empty()) {
                            apply(options.properties);
                        }
                    }
                }
            }
            if (const auto own = settings.properties.find(key); own != settings.properties.end()) {
                apply(own->second);
            }
        }
    }
    return values;
}

/// The entries of a list with semicolons.
std::vector<std::wstring> SplitList(const std::wstring& text)
{
    std::vector<std::wstring> result;
    for (size_t begin = 0; begin < text.size();) {
        const size_t end = std::min(text.find(L';', begin), text.size());
        const size_t first = text.find_first_not_of(L" \t\r\n", begin);
        if (first < end) {
            result.push_back(text.substr(first, text.find_last_not_of(L" \t\r\n", end - 1) - first + 1));
        }
        begin = end + 1;
    }
    return result;
}

bool ContainsNoCase(const std::vector<std::wstring>& list, const std::wstring& text)
{
    return std::ranges::any_of(list, [&text](const std::wstring& other) { return EqualNoCase(other, text); });
}

/// The folders where the linker looks for a library, then those that C++Builder searches by default.
std::vector<std::wstring> LibraryFolders(const fs::path& directory, const Values& values,
                                         const std::vector<ConfigurationItem>& chain)
{
    std::vector<std::wstring> folders;
    const auto add = [&](const fs::path& folder) {
        const std::wstring path = (directory / folder / L"").lexically_normal().parent_path().wstring();
        if (!ContainsNoCase(folders, path)) {
            folders.push_back(path);
        }
    };
    for (const wchar_t* name : {L"ILINK_LibraryPath", L"BPILibOutputDir", L"FinalOutputDir"}) {
        std::ranges::for_each(SplitList(ValueOf(values, name)), add);
    }
    if (!BdsLibFolder().empty()) {
        const fs::path platform = BdsLibFolder() / ValueOf(values, L"Platform");
        for (const ConfigurationItem& configuration : chain) {
            if (configuration.name != L"Base") {
                add(platform / configuration.name);
            }
        }
        add(platform / L"Release");
        add(platform / L"Release" / L"psdk");
    }
    return folders;
}

/// A project names a library mostly without its folder. If it is in none of the folders, the path
/// stays as it is, in the folder of the project.
void FindLibrary(SourceFile& file, const std::vector<std::wstring>& folders)
{
    std::error_code error;
    if (file.path.find(L"$(") != std::wstring::npos || fs::exists(file.path, error)) {
        return;
    }
    std::vector<Property>& properties = file.sections.front().properties; // see MakeFile()
    std::wstring searched;
    for (const std::wstring& folder : folders) {
        const fs::path path = fs::path(folder) / file.name;
        if (fs::exists(path, error)) {
            file.path = path.wstring();
            std::ranges::find(properties, L"Path", &Property::name)->value = file.path;
            return;
        }
        searched += (searched.empty() ? L"" : L"; ") + folder;
    }
    properties.push_back({L"Not found in", searched});
    if (BdsLibFolder().empty()) {
        properties.push_back({L"Not searched", L"The library folder of C++Builder (BDSLIB) is unknown"});
    }
}

/// The libraries that an application or a DLL links: with runtime packages their .bpi files,
/// otherwise the static libraries. The IDE often keeps the list for one configuration only. If the
/// active one has none, it is taken from another, or from one for Win32.
std::vector<SourceFile> LinkedLibraries(const fs::path& directory, const std::vector<Property>& general,
                                        const Settings& settings, const std::vector<ConfigurationItem>& items,
                                        const std::wstring& activeConfiguration, const std::wstring& activePlatform)
{
    std::vector<std::wstring> configurations{activeConfiguration};
    for (const ConfigurationItem& item : items) {
        if (item.name != L"Base" && !ContainsNoCase(configurations, item.name)) {
            configurations.push_back(item.name);
        }
    }
    std::vector<std::wstring> platforms{activePlatform};
    if (!EqualNoCase(activePlatform, L"Win32")) {
        platforms.push_back(L"Win32");
    }
    const bool packages = EqualNoCase(
        ValueOf(Evaluate(general, settings, items, activeConfiguration, activePlatform), L"UsePackages"), L"true");

    std::vector<SourceFile> files;
    std::vector<std::wstring> names;
    const auto add = [&](const Values& values, const std::wstring& configuration, const std::wstring& platform,
                         const wchar_t* property, const wchar_t* extension) {
        for (const std::wstring& entry : SplitList(ValueOf(values, property))) {
            const std::wstring name = fs::path(entry).replace_extension(extension).wstring();
            if (ContainsNoCase(names, name)) {
                continue;
            }
            names.push_back(name);
            SourceFile file = MakeFile(directory, name);
            file.sections.push_back({L"Reference", {{L"Property", property},
                                                    {L"Set for", configuration + L", " + PlatformDisplayName(platform)}}});
            files.push_back(std::move(file));
        }
    };
    const auto addFirst = [&] { // of the first configuration that has any
        for (const std::wstring& platform : platforms) {
            for (const std::wstring& configuration : configurations) {
                const Values values = Evaluate(general, settings, items, configuration, platform);
                if (packages) {
                    add(values, configuration, platform, L"LinkPackageImports", L".bpi");
                    if (!names.empty()) {
                        // What Win32 links statically is a package on the other platforms.
                        add(values, configuration, platform, L"LinkPackageStatics",
                            EqualNoCase(platform, activePlatform) ? L".lib" : L".bpi");
                    }
                } else {
                    add(values, configuration, platform, L"LinkPackageStatics", L".lib");
                    if (names.empty()) {
                        add(values, configuration, platform, L"LinkPackageImports", L".lib");
                    }
                }
                if (!files.empty()) {
                    return;
                }
            }
        }
    };
    addFirst();
    if (!packages) { // these are linked in any case
        add(Evaluate(general, settings, items, activeConfiguration, activePlatform), activeConfiguration, activePlatform,
            L"AllPackageLibs", L".lib");
    }
    return files;
}

/// Adds what is set for the key: first the option sets, then the project's own values, which win. The
/// section for these is there even if it is empty.
void AddSections(std::vector<PropertySection>& sections, const std::wstring& title, const Settings& settings,
                 const std::wstring& key)
{
    if (const auto it = settings.optionSets.find(key); it != settings.optionSets.end()) {
        for (const OptionSet& set : it->second) {
            const std::wstring from = title + L" \u2013 from " + set.name;
            if (!set.error.empty()) {
                sections.push_back({from, {{L"Error", set.error}}});
            }
            for (const PropertySection& options : set.options) {
                sections.push_back({options.title.empty() ? from : from + L", if " + options.title,
                                    options.properties});
            }
        }
    }
    const auto it = settings.properties.find(key);
    sections.push_back({title, it != settings.properties.end() ? it->second : std::vector<Property>(), key});
}

/// The option sets of a configuration, for all platforms and for single ones.
std::vector<OptionSet> OptionSetsOf(const std::wstring& key, const Settings& settings,
                                    const std::vector<std::wstring>& platforms)
{
    std::vector<OptionSet> result;
    const auto add = [&](const std::wstring& settingsKey) {
        if (const auto it = settings.optionSets.find(settingsKey); it != settings.optionSets.end()) {
            result.insert(result.end(), it->second.begin(), it->second.end());
        }
    };
    add(key);
    for (const std::wstring& platform : platforms) {
        add(key + L'_' + platform);
    }
    return result;
}

std::vector<PropertySection> ConfigurationSections(const std::wstring& key, const Settings& settings,
                                                   const std::vector<std::wstring>& platforms)
{
    std::vector<PropertySection> sections;
    AddSections(sections, L"All platforms", settings, key);
    for (const std::wstring& platform : platforms) {
        AddSections(sections, PlatformDisplayName(platform), settings, key + L'_' + platform);
    }
    return sections;
}

/// Whether the project is linked with runtime packages for what is active and where that is set, then the levels that
/// set something about it.
std::vector<PropertySection> PackageSections(const Settings& settings, const std::vector<ConfigurationItem>& items,
                                             const std::vector<std::wstring>& platforms,
                                             const std::wstring& activeConfiguration, const std::wstring& activePlatform,
                                             const Values& values)
{
    const bool linked = EqualNoCase(ValueOf(values, L"UsePackages"), L"true");
    const auto levelText = [](const ConfigurationItem& item, const std::wstring& platform) {
        return (item.name == L"Base" ? L"All configurations" : item.name) + L", " +
               (platform.empty() ? L"all platforms" : PlatformDisplayName(platform));
    };
    const auto sets = [](const std::vector<Property>& properties) {
        return std::ranges::any_of(properties, [](const Property& property) { return EqualNoCase(property.name, L"UsePackages"); });
    };
    std::wstring source = L"Nowhere"; // the last one in the order of Evaluate() wins
    std::wstring active;
    const std::vector<ConfigurationItem> chain = WithParents(items, activeConfiguration);
    for (auto item = chain.rbegin(); item != chain.rend(); ++item) {
        for (const std::wstring& platform : {std::wstring(), activePlatform}) {
            active = platform.empty() ? item->key : item->key + L'_' + platform;
            if (const auto found = settings.optionSets.find(active); found != settings.optionSets.end()) {
                for (const OptionSet& set : found->second) {
                    for (const PropertySection& options : set.options) {
                        if (options.title.empty() && sets(options.properties)) {
                            source = levelText(*item, platform) + L" \u2013 from " + set.name;
                        }
                    }
                }
            }
            if (const auto own = settings.properties.find(active); own != settings.properties.end() && sets(own->second)) {
                source = levelText(*item, platform);
            }
        }
    }
    std::vector<PropertySection> sections{{L"Runtime packages for " + activeConfiguration + L", " + PlatformDisplayName(activePlatform),
                                           {{L"Link with runtime packages", linked ? L"true" : L"false"}, {L"Set for", source}}}};
    const std::wstring framework = ValueOf(values, L"FrameworkType");
    if (linked && (EqualNoCase(framework, L"VCL") || EqualNoCase(framework, L"FMX")) &&
        SplitList(ValueOf(values, L"LinkPackageImports")).empty()) { // see references::CompleteLists()
        sections.front().properties.push_back(
            {L"Missing", L"LinkPackageImports is empty, so only rtl.bpi is linked. Switch Link with Runtime Packages off and "
                         L"on again to fill it."});
    }
    for (const ConfigurationItem& item : items) {
        std::vector<std::wstring> all{std::wstring()};
        all.insert(all.end(), platforms.begin(), platforms.end());
        for (const std::wstring& platform : all) {
            const std::wstring key = platform.empty() ? item.key : item.key + L'_' + platform;
            PropertySection section{levelText(item, platform), {}, key};
            if (const auto own = settings.properties.find(key); own != settings.properties.end()) {
                std::ranges::copy_if(own->second, std::back_inserter(section.properties), [](const Property& property) {
                    return std::ranges::any_of(
                        std::array{L"UsePackages", L"PackageImports", L"LinkPackageImports", L"LinkPackageStatics", L"AllPackageLibs"},
                        [&property](const wchar_t* name) { return EqualNoCase(property.name, name); });
                });
            }
            if (!section.properties.empty() || key == active) { // a property can be added to the active one
                sections.push_back(std::move(section));
            }
        }
    }
    return sections;
}

std::vector<BuildConfiguration> ConfigurationsBelow(const std::vector<ConfigurationItem>& items,
                                                    const std::wstring& parent, const Settings& settings,
                                                    const std::vector<std::wstring>& platforms, size_t depth = 0)
{
    std::vector<BuildConfiguration> result;
    if (depth > items.size()) { // a cycle in the file
        return result;
    }
    for (const ConfigurationItem& item : items) {
        if (item.parent == parent && item.key != parent) {
            result.push_back({item.name, ConfigurationsBelow(items, item.key, settings, platforms, depth + 1),
                              ConfigurationSections(item.key, settings, platforms),
                              OptionSetsOf(item.key, settings, platforms)});
        }
    }
    return result;
}

const wchar_t* TargetExtension(std::wstring_view appType, std::wstring_view projectType)
{
    const auto is = [&](std::wstring_view app, std::wstring_view project) {
        return EqualNoCase(appType, app) || projectType.find(project) != std::wstring_view::npos;
    };
    if (is(L"StaticLibrary", L"StaticLibrary")) {
        return L".lib";
    }
    if (is(L"Package", L"Package")) {
        return L".bpl";
    }
    if (is(L"Library", L"DynamicLibrary")) {
        return L".dll";
    }
    return L".exe";
}

xml::Node ParseMsBuildFile(std::string_view text)
{
    xml::Node root = xml::Parse(text);
    if (root.name != L"Project") {
        throw xml::Error(L"The file is not an MSBuild project.");
    }
    return root;
}

std::string ReadBytes(const fs::path& file)
{
    std::string text;
    if (const std::wstring error = ReadFileBytes(file, text); !error.empty()) {
        throw xml::Error(error);
    }
    return text;
}

xml::Node LoadMsBuildFile(const fs::path& file)
{
    return ParseMsBuildFile(ReadBytes(file));
}

/// Never throws xml::Error: a project is worth showing without its option set.
OptionSet LoadOptionSet(const fs::path& directory, std::wstring_view include, const UnsavedText& unsaved)
{
    const SourceFile file = MakeFile(directory, include);
    OptionSet set;
    set.path = file.path;
    set.name = file.name;
    set.sections = file.sections;
    // The groups by condition. The one without is there even if the file does not have it.
    std::vector<PropertySection> levels{{L"Options", {}, L""}};
    try {
        const std::string* present = unsaved ? unsaved(set.path) : nullptr;
        const std::string text     = present ? *present : ReadBytes(set.path);
        set.hash = TextHash(text);
        for (const xml::Node& group : ParseMsBuildFile(text).children) {
            if (group.name != L"PropertyGroup") {
                continue;
            }
            const std::wstring condition(group.Attribute(L"Condition"));
            std::vector<Property> properties = ReadProperties(group);
            if (!properties.empty()) {
                set.options.push_back({condition, ReadOnly(properties)});
            }
            auto level = std::ranges::find(levels, condition, [](const PropertySection& section) { return *section.level; });
            if (level == levels.end()) {
                level = levels.insert(level, {L"Options, if " + condition, {}, condition});
            }
            std::ranges::move(properties, std::back_inserter(level->properties));
        }
        std::ranges::move(levels, std::back_inserter(set.sections));
    } catch (const xml::Error& error) {
        set.error = error.Message();
        set.sections.front().properties.push_back({L"Error", set.error});
    }
    return set;
}

/// Takes over what a group of the project, or the import of an option set, sets.
void ReadSettings(const xml::Node& group, const fs::path& directory, const UnsavedText& unsaved,
                  std::vector<Property>& general, Settings& settings)
{
    if (group.name == L"PropertyGroup") {
        const std::wstring_view condition = group.Attribute(L"Condition");
        if (condition.empty()) {
            std::ranges::move(ReadProperties(group), std::back_inserter(general));
        } else if (const auto key = SettingsKey(condition)) {
            std::ranges::move(ReadProperties(group), std::back_inserter(settings.properties[*key]));
        }
    } else if (group.name == L"Import") {
        const std::wstring_view include = group.Attribute(L"Project");
        if (EqualNoCase(fs::path(include).extension().wstring(), L".optset")) {
            // Without a condition of the usual form it applies everywhere, like Base.
            const std::wstring key = SettingsKey(group.Attribute(L"Condition")).value_or(L"Base");
            settings.optionSets[key].push_back(LoadOptionSet(directory, include, unsaved));
        }
    }
}

ConfigurationItem ReadConfiguration(const xml::Node& node)
{
    return {std::wstring(node.Attribute(L"Include")), std::wstring(node.ChildText(L"Key")),
            std::wstring(node.ChildText(L"CfgParent"))};
}

/// The paths of the projects in a .groupproj.
std::vector<fs::path> ProjectPaths(const xml::Node& root, const fs::path& directory)
{
    std::vector<fs::path> paths;
    for (const xml::Node& items : root.children) {
        if (items.name != L"ItemGroup") {
            continue;
        }
        for (const xml::Node& node : items.children) {
            const std::wstring_view include = node.Attribute(L"Include");
            if (node.name == L"Projects" && !include.empty()) {
                paths.push_back((directory / include).lexically_normal());
            }
        }
    }
    return paths;
}

Project UnreadableProject(const fs::path& path, const std::wstring& error)
{
    Project project;
    project.path = path;
    project.name = path.filename().wstring();
    project.error = error;
    project.sections.push_back(
        {L"File", {{L"Name", project.name}, {L"Path", path.wstring()}, {L"Error", project.error}}});
    return project;
}

void LoadProjects(ProjectGroup& group, const std::vector<fs::path>& paths, LoadProgress* progress,
                  const std::stop_token& stop)
{
    if (progress) {
        progress->total = paths.size();
    }
    for (const fs::path& path : paths) {
        if (stop.stop_requested()) {
            break;
        }
        group.projects.push_back(LoadProjectOrError(path));
        if (progress) {
            ++progress->done;
        }
    }
}

std::wstring DurationText(std::chrono::duration<double> time)
{
    return time.count() < 1.0 ? std::format(L"{:.1f} ms", time.count() * 1000.0)
                              : std::format(L"{:.2f} s", time.count());
}

StartOptions ReadStart(const Values& values, const Values& texts)
{
    const auto read = [&](const wchar_t* name) {
        StartOption option{DebuggerText(ValueOf(texts, name)), DebuggerText(ValueOf(values, name)), {}};
        if (const std::wstring macro = studio::SingleMacro(option.text); !macro.empty() && !values.contains(macro)) {
            option.variable = macro;
        }
        return option;
    };
    return {read(L"Debugger_HostApplication"), read(L"Debugger_RunParams"), read(L"Debugger_CWD")};
}

std::vector<std::wstring> UnknownMacros(const Values& values, const Values& texts)
{
    std::set<std::wstring, studio::LessNoCase> names;
    for (const auto& [property, text] : texts) {
        for (size_t begin = text.find(L"$("); begin != std::wstring::npos; begin = text.find(L"$(", begin + 2)) {
            const size_t end = text.find(L')', begin);
            if (end == std::wstring::npos) {
                break;
            }
            if (std::wstring name = text.substr(begin + 2, end - begin - 2); !values.contains(name)) {
                names.insert(std::move(name));
            }
        }
    }
    return {names.begin(), names.end()};
}

/// Makes the configuration and the platform active that the user has chosen, as far as the project still has them.
void ActivateChosen(Project& project, const xml::Node& root, const std::vector<ConfigurationItem>& configurations)
{
    ToolFile chosen;
    try {
        chosen = ReadToolFile(EditorFile(project.path));
    } catch (const xml::Error&) { // the project is complete without it
        return;
    }
    if (std::ranges::any_of(configurations, [&chosen](const ConfigurationItem& item) {
            return !item.parent.empty() && EqualNoCase(item.name, chosen.configuration);
        })) {
        project.activeConfiguration = chosen.configuration;
    }
    const xml::Node* node = &root;
    for (const wchar_t* name : {L"ProjectExtensions", L"BorlandProject", L"Platforms"}) {
        node = node ? node->Child(name) : nullptr;
    }
    if (node && std::ranges::any_of(node->children, [&chosen](const xml::Node& platform) {
            return EqualNoCase(platform.Attribute(L"value"), chosen.platform) && EqualNoCase(platform.text, L"True");
        })) {
        project.activePlatform = chosen.platform;
    }
}

} // namespace

bool EqualNoCase(std::wstring_view a, std::wstring_view b)
{
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

const VirtualFolder* FindFolder(const std::vector<VirtualFolder>& folders, std::wstring_view id)
{
    for (const VirtualFolder& folder : folders) {
        if (EqualNoCase(folder.id, id)) {
            return &folder;
        }
        if (const VirtualFolder* below = FindFolder(folder.children, id)) {
            return below;
        }
    }
    return nullptr;
}

std::vector<const std::wstring*> ConfigurationNames(const Project& project)
{
    std::vector<const std::wstring*> names;
    const auto add = [&names](const auto& self, const std::vector<BuildConfiguration>& configurations) -> void {
        for (const BuildConfiguration& configuration : configurations) {
            names.push_back(&configuration.name);
            self(self, configuration.children);
        }
    };
    add(add, project.configurations);
    return names;
}

std::vector<const std::wstring*> PlatformNames(const Project& project)
{
    std::vector<const std::wstring*> names;
    std::ranges::transform(project.platforms, std::back_inserter(names),
                           [](const TargetPlatform& platform) { return &platform.name; });
    return names;
}

const std::wstring* FindName(const std::vector<const std::wstring*>& names, std::wstring_view name)
{
    const auto it = std::ranges::find_if(names, [name](const std::wstring* other) { return EqualNoCase(*other, name); });
    return it != names.end() ? *it : nullptr;
}

std::wstring PlatformDisplayName(const std::wstring& platform)
{
    static const std::map<std::wstring_view, const wchar_t*> names{
        {L"Win32", L"Windows 32-bit"},
        {L"Win64", L"Windows 64-bit"},
        {L"Win64x", L"Windows 64-bit (Modern)"},
        {L"OSX32", L"macOS 32-bit"},
        {L"OSX64", L"macOS 64-bit"},
        {L"OSXARM64", L"macOS ARM 64-bit"},
        {L"iOSDevice32", L"iOS Device 32-bit"},
        {L"iOSDevice64", L"iOS Device 64-bit"},
        {L"iOSSimulator", L"iOS Simulator"},
        {L"iOSSimARM64", L"iOS Simulator ARM 64-bit"},
        {L"Android", L"Android 32-bit"},
        {L"Android64", L"Android 64-bit"},
        {L"Linux64", L"Linux 64-bit"},
    };
    const auto it = names.find(platform);
    return it != names.end() ? it->second : platform;
}

size_t TextHash(std::string_view text)
{
    return std::hash<std::string_view>()(text);
}

Project LoadProject(const fs::path& file)
{
    return LoadProject(file, ReadBytes(file));
}

Project LoadProjectOrError(const fs::path& file)
{
    try {
        return LoadProject(file);
    } catch (const xml::Error& error) {
        return UnreadableProject(file, error.Message());
    }
}

std::vector<fs::path> ProjectPaths(const fs::path& group, std::string_view text)
{
    return ProjectPaths(ParseMsBuildFile(text), group.parent_path());
}

std::vector<Property> EvaluateProject(const Project& project, std::string_view text, const UnsavedText& unsaved)
{
    std::vector<Property> general;
    Settings settings;
    std::vector<ConfigurationItem> configurations;
    for (const xml::Node& group : ParseMsBuildFile(text).children) {
        ReadSettings(group, project.path.parent_path(), unsaved, general, settings);
        if (group.name == L"ItemGroup") {
            for (const xml::Node& node : group.children) {
                if (node.name == L"BuildConfiguration") {
                    configurations.push_back(ReadConfiguration(node));
                }
            }
        }
    }
    std::vector<Property> properties;
    for (const auto& [name, value] :
         Evaluate(general, settings, configurations, project.activeConfiguration,
                  project.activePlatform.empty() ? L"Win32" : project.activePlatform)) {
        properties.push_back({name, value});
    }
    return properties;
}

ProjectLevels ReadLevels(const fs::path& project, std::string_view text, const UnsavedText& unsaved)
{
    const xml::Node root = ParseMsBuildFile(text);
    ProjectLevels levels;
    Settings settings;
    for (const xml::Node& group : root.children) {
        ReadSettings(group, project.parent_path(), unsaved, levels.general, settings);
        if (group.name == L"ItemGroup") {
            for (const xml::Node& node : group.children) {
                if (node.name == L"BuildConfiguration") {
                    ConfigurationItem item = ReadConfiguration(node);
                    levels.configurations.push_back({std::move(item.name), std::move(item.key), std::move(item.parent)});
                }
            }
        }
    }
    levels.own = std::move(settings.properties);
    for (const auto& [key, sets] : settings.optionSets) {
        for (const OptionSet& set : sets) {
            for (const PropertySection& options : set.options) {
                if (options.title.empty()) { // the others have a condition, as in Evaluate()
                    std::ranges::copy(options.properties, std::back_inserter(levels.optionSets[key]));
                }
            }
        }
    }
    const xml::Node* extensions = root.Child(L"ProjectExtensions");
    const xml::Node* borland = extensions ? extensions->Child(L"BorlandProject") : nullptr;
    if (const xml::Node* platforms = borland ? borland->Child(L"Platforms") : nullptr) {
        for (const xml::Node& platform : platforms->children) {
            levels.platforms.push_back({std::wstring(platform.Attribute(L"value")), EqualNoCase(platform.text, L"True")});
        }
    }
    if (levels.platforms.empty()) { // a project from before there were platforms
        levels.platforms.push_back({L"Win32", true});
    }
    return levels;
}

fs::path TargetPath(const Project& project, const std::vector<Property>& evaluated)
{
    const auto value = [&evaluated](const wchar_t* name) {
        const auto found = std::ranges::find_if(evaluated, [name](const Property& other) { return EqualNoCase(other.name, name); });
        return found == evaluated.end() ? std::wstring() : found->value;
    };
    const fs::path directory = project.path.parent_path();
    if (const std::wstring output = value(L"FinalOutput"); !output.empty()) {
        return (directory / output).lexically_normal();
    }
    std::wstring folder = value(L"FinalOutputDir");
    if (folder.empty()) { // that of a package is in the options of the IDE
        folder = value(project.package ? L"CBuilderBPLOutputPath" : L"IntermediateOutputDir");
    }
    if (folder.empty() && project.package) {
        return {};
    }
    std::wstring name = value(L"OutputName");
    if (name.empty()) {
        name = project.path.stem().wstring();
    }
    std::wstring extension = value(L"OutputExt");
    if (!extension.empty()) {
        extension = L'.' + extension;
    } else {
        extension = fs::path(project.name).extension().wstring();
        if (extension == L".lib" && EqualNoCase(value(L"Platform"), L"Win64")) {
            extension = L".a";
        }
    }
    name = value(L"DllPrefix") + name + value(L"DllSuffix") + extension + value(L"DllVersion");
    return (directory / folder / name).lexically_normal();
}

std::wstring DebuggerText(std::wstring_view value)
{
    std::wstring text;
    while (!value.empty()) {
        size_t length = 1;
        wchar_t c     = value.front();
        for (const auto& [name, character] : {std::pair{std::wstring_view(L"&quot;"), L'"'},
                                              {std::wstring_view(L"&apos;"), L'\''},
                                              {std::wstring_view(L"&lt;"), L'<'},
                                              {std::wstring_view(L"&gt;"), L'>'},
                                              {std::wstring_view(L"&amp;"), L'&'}}) {
            if (value.starts_with(name)) {
                length = name.size();
                c      = character;
                break;
            }
        }
        text += c;
        value.remove_prefix(length);
    }
    return text;
}

fs::path ProgramPath(const Project& project, const std::vector<Property>& evaluated)
{
    const auto value = [&evaluated](const wchar_t* name) {
        const auto found = std::ranges::find_if(evaluated, [name](const Property& other) { return EqualNoCase(other.name, name); });
        return found == evaluated.end() ? std::wstring() : found->value;
    };
    if (!EqualNoCase(value(L"Platform").substr(0, 3), L"Win")) {
        return {};
    }
    std::wstring host = DebuggerText(value(L"Debugger_HostApplication"));
    std::erase(host, L'"'); // no path has any
    if (const size_t first = host.find_first_not_of(L" \t"); first != std::wstring::npos) {
        host = host.substr(first, host.find_last_not_of(L" \t") - first + 1);
        const fs::path path = (project.path.parent_path() / host).lexically_normal();
        std::error_code error;
        // Without a folder it can also be a program that Windows finds, such as "rundll32.exe".
        return fs::path(host).has_parent_path() || fs::exists(path, error) ? path : fs::path(host);
    }
    const fs::path target = TargetPath(project, evaluated);
    return EqualNoCase(target.extension().native(), L".exe") ? target : fs::path();
}

Project LoadProject(const fs::path& file, std::string_view text, const UnsavedText& unsaved)
{
    const xml::Node root = ParseMsBuildFile(text);
    const fs::path directory = file.parent_path();

    Project project;
    project.path = file;
    project.hash = TextHash(text);

    std::wstring appType;
    std::wstring projectType;
    std::wstring mainSource;
    // The first value wins: the leading, unconditional group holds the project-wide settings.
    const auto take = [](std::wstring& target, const xml::Node& group, std::wstring_view name) {
        if (target.empty()) {
            target = group.ChildText(name);
        }
    };

    std::vector<Item> items;
    std::vector<ConfigurationItem> configurations;
    Settings settings;
    PropertySection general{L"Project", {}, L""};
    for (const xml::Node& group : root.children) {
        ReadSettings(group, directory, unsaved, general.properties, settings);
        if (group.name == L"PropertyGroup") {
            take(appType, group, L"AppType");
            take(projectType, group, L"ProjectType");
            take(mainSource, group, L"MainSource");
            take(project.activeConfiguration, group, L"Config");
            take(project.activePlatform, group, L"Platform");
        } else if (group.name == L"ItemGroup") {
            for (const xml::Node& node : group.children) {
                const std::wstring_view include = node.Attribute(L"Include");
                if (include.empty()) {
                    continue;
                }
                if (node.name == L"BuildConfiguration") {
                    configurations.push_back(ReadConfiguration(node));
                    continue;
                }
                Item item;
                item.type = node.name;
                item.file = MakeFile(directory, include == L"$(MainSource)" ? mainSource : include);
                PropertySection details{L"Project item", {{L"Type", node.name}}};
                std::ranges::move(ReadProperties(node), std::back_inserter(details.properties));
                item.file.sections.push_back(std::move(details));
                if (node.extent.begin != xml::kNoPosition) {
                    item.file.items = {node.extent.begin};
                }
                item.file.mainSource = include == L"$(MainSource)" || EqualNoCase(include, mainSource);
                item.file.folder = node.ChildText(L"VirtualFolder");
                if (item.file.path.find(L"$(") == std::wstring::npos) {
                    item.file.directory = fs::path(include).parent_path().lexically_normal().wstring();
                }
                item.header = node.ChildText(L"DependentOn");
                item.formType = node.ChildText(L"FormType");
                if (const std::wstring order(node.ChildText(L"BuildOrder")); !order.empty()) {
                    item.buildOrder = static_cast<int>(std::wcstol(order.c_str(), nullptr, 10));
                }
                items.push_back(std::move(item));
            }
        }
    }

    project.ownConfiguration = project.activeConfiguration;
    project.ownPlatform      = project.activePlatform;
    ActivateChosen(project, root, configurations);

    const std::wstring extension = TargetExtension(appType, projectType);
    project.package = extension == L".bpl";
    project.name = file.stem().wstring() + extension;

    std::vector<Item> contained;
    for (Item& item : items) {
        if (item.type == L"PackageImport") {
            project.references.push_back(std::move(item.file));
        } else {
            contained.push_back(std::move(item));
        }
    }
    project.files = BuildFiles(directory, std::move(contained));
    SortByName(project.files);

    // A project from before there were platforms is for Win32.
    const std::wstring activePlatform = project.activePlatform.empty() ? L"Win32" : project.activePlatform;
    for (const std::wstring& folder : SplitList(ValueOf(
             Evaluate(general.properties, settings, configurations, project.activeConfiguration, activePlatform), L"IncludePath"))) {
        if (folder.find(L"$(") == std::wstring::npos) {
            project.includeFolders.push_back((directory / folder / L"").lexically_normal().parent_path().wstring());
        }
    }
    Values texts;
    const Values values = Evaluate(general.properties, settings, configurations, project.activeConfiguration, activePlatform, &texts);
    std::vector<Property> evaluated;
    for (const auto& [name, value] : values) {
        evaluated.push_back({name, value});
    }
    project.program   = ProgramPath(project, evaluated);
    project.start     = ReadStart(values, texts);
    project.variables = UnknownMacros(values, texts);
    // A package names what it requires as items, the others as an option. A static library links nothing.
    if (extension != L".bpl" && extension != L".lib") {
        std::ranges::move(LinkedLibraries(directory, general.properties, settings, configurations,
                                          project.activeConfiguration, activePlatform),
                          std::back_inserter(project.references));
    }
    if (!project.references.empty()) {
        const std::vector<std::wstring> folders = LibraryFolders(
            directory,
            Evaluate(general.properties, settings, configurations, project.activeConfiguration, activePlatform),
            WithParents(configurations, project.activeConfiguration));
        for (SourceFile& reference : project.references) {
            FindLibrary(reference, folders);
        }
        SortByName(project.references);
    }

    project.sections.push_back(
        {L"File", {{L"Name", file.filename().wstring()}, {L"Path", file.wstring()}, {L"Target", project.name}}});
    project.sections.push_back(std::move(general));

    std::vector<std::wstring> allPlatforms; // the disabled ones too, as they can have settings
    if (const xml::Node* extensions = root.Child(L"ProjectExtensions")) {
        if (const xml::Node* borland = extensions->Child(L"BorlandProject")) {
            if (const xml::Node* platforms = borland->Child(L"Platforms")) {
                PropertySection enabled{L"Target platforms", {}};
                for (const xml::Node& platform : platforms->children) {
                    std::wstring name(platform.Attribute(L"value"));
                    enabled.properties.push_back({PlatformDisplayName(name), platform.text});
                    if (EqualNoCase(platform.text, L"True")) {
                        project.platforms.push_back({name, {}});
                    } else {
                        project.otherPlatforms.push_back(name);
                    }
                    allPlatforms.push_back(std::move(name));
                }
                project.platformSections.push_back(std::move(enabled));
            }
            const xml::Node* personality = borland->Child(L"CPlusPlusBuilder.Personality");
            if (const xml::Node* folders = personality ? personality->Child(L"VFOLDERS") : nullptr) {
                project.folders = ReadFolders(*folders);
            }
        }
    }
    for (SourceFile& source : project.files) {
        if (!FindFolder(project.folders, source.folder)) { // some name a folder that is gone
            source.folder.clear();
        }
    }
    for (TargetPlatform& platform : project.platforms) {
        for (const ConfigurationItem& configuration : configurations) {
            AddSections(platform.sections,
                        configuration.name == L"Base" ? std::wstring(L"All configurations") : configuration.name,
                        settings, configuration.key + L'_' + platform.name);
        }
    }

    if (extension != L".bpl" && extension != L".lib") {
        project.runtimePackages = EqualNoCase(ValueOf(values, L"UsePackages"), L"true");
        project.packageSections = PackageSections(settings, configurations, allPlatforms, project.activeConfiguration,
                                                  activePlatform, values);
    }

    // "Base" is the root that Debug and Release derive from, not a configuration one can build.
    for (BuildConfiguration& top : ConfigurationsBelow(configurations, L"", settings, allPlatforms)) {
        if (top.name == L"Base") {
            project.baseSections = std::move(top.sections);
            project.baseOptionSets = std::move(top.optionSets);
            std::ranges::move(top.children, std::back_inserter(project.configurations));
        } else {
            project.configurations.push_back(std::move(top));
        }
    }

    return project;
}

ProjectGroup LoadProjectGroup(const fs::path& file, LoadProgress* progress, std::stop_token stop)
{
    const std::string text = ReadBytes(file);
    const xml::Node root = ParseMsBuildFile(text);

    ProjectGroup group;
    group.path = file;
    group.hash = TextHash(text);
    group.name = file.stem().wstring();
    LoadProjects(group, ProjectPaths(root, file.parent_path()), progress, stop);

    std::string local; // the group is complete without it
    if (!ReadFileBytes(ActiveProjectFile(file), local).empty()) {
        local.clear();
    }
    group.active = FindActiveProject(group, local);

    for (const xml::Node& properties : root.children) {
        if (properties.name == L"PropertyGroup") {
            std::ranges::move(ReadOnly(ReadProperties(properties)), std::back_inserter(group.properties));
        }
    }
    DescribeGroup(group);
    return group;
}

fs::path ActiveProjectFile(const fs::path& group)
{
    fs::path file = group;
    file += L".local";
    return file;
}

size_t FindActiveProject(const ProjectGroup& group, std::string_view text)
{
    if (group.projects.empty()) {
        return ProjectGroup::kNoActive;
    }
    try {
        const xml::Node root = text.empty() ? xml::Node() : xml::Parse(text);
        const xml::Node* personality = root.Child(L"Default.Personality");
        if (const xml::Node* projects = personality ? personality->Child(L"Projects") : nullptr) {
            const std::wstring_view active = projects->Attribute(L"ActiveProject");
            for (size_t i = 0; i < group.projects.size(); ++i) {
                if (EqualNoCase(group.projects[i].path.native(), active)) {
                    return i;
                }
            }
        }
    } catch (const xml::Error&) {
        // The IDE's own state; the group is complete without it.
    }
    return 0;
}

ProjectGroup LoadTemporaryGroup(const std::vector<fs::path>& files, LoadProgress* progress, std::stop_token stop)
{
    ProjectGroup group = MakeTemporaryGroup();
    std::vector<fs::path> paths;
    const auto add = [&paths](const fs::path& path) {
        if (std::ranges::none_of(paths, [&path](const fs::path& other) {
                return EqualNoCase(other.native(), path.native());
            })) {
            paths.push_back(path);
        }
    };
    for (const fs::path& file : files) {
        if (!EqualNoCase(file.extension().native(), L".groupproj")) {
            add(file);
            continue;
        }
        try {
            std::ranges::for_each(ProjectPaths(LoadMsBuildFile(file), file.parent_path()), add);
        } catch (const xml::Error& error) {
            group.projects.push_back(UnreadableProject(file, error.Message()));
        }
    }
    LoadProjects(group, paths, progress, stop);
    DescribeGroup(group);
    return group;
}

ProjectGroup MakeTemporaryGroup()
{
    ProjectGroup group;
    group.kind = ProjectGroup::Kind::Temporary;
    group.name = L"Temporary group";
    DescribeGroup(group);
    return group;
}

void DescribeGroup(ProjectGroup& group)
{
    PropertySection file{L"File", {}};
    if (group.kind == ProjectGroup::Kind::Temporary) {
        file.properties = {{L"Name", group.name}, {L"Path", L"None, the group is in memory only"}};
    } else {
        file.properties = {{L"Name", group.path.filename().wstring()}, {L"Path", group.path.wstring()}};
    }

    PropertySection general{L"Project group", {{L"Projects", std::to_wstring(group.projects.size())}}};
    if (const size_t failed = FailedProjects(group); failed > 0) {
        general.properties.push_back({L"Could not be read", std::to_wstring(failed)});
    }
    general.properties.push_back({L"Load time", DurationText(group.loadTime)});
    if (group.active < group.projects.size()) {
        general.properties.push_back({L"Active project", group.projects[group.active].name});
    }
    std::ranges::copy(group.properties, std::back_inserter(general.properties));

    group.sections = {std::move(file), std::move(general)};
}

bool UsesOptionSet(const Project& project, const std::filesystem::path& file)
{
    if (!EqualNoCase(file.extension().native(), L".optset")) {
        return false;
    }
    const auto among = [&file](const std::vector<OptionSet>& sets) {
        return std::ranges::any_of(sets, [&file](const OptionSet& set) { return EqualNoCase(set.path.native(), file.native()); });
    };
    const auto below = [&among](const auto& self, const std::vector<BuildConfiguration>& configurations) -> bool {
        return std::ranges::any_of(configurations, [&](const BuildConfiguration& configuration) {
            return among(configuration.optionSets) || self(self, configuration.children);
        });
    };
    return among(project.baseOptionSets) || below(below, project.configurations);
}

size_t FailedProjects(const ProjectGroup& group)
{
    return static_cast<size_t>(
        std::ranges::count_if(group.projects, [](const Project& project) { return !project.error.empty(); }));
}
