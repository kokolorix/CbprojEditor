#include "Project.h"

#include <windows.h>

#include <algorithm>
#include <climits>
#include <cwchar>
#include <format>
#include <iterator>
#include <map>
#include <optional>
#include <regex>

#include "BdsLib.h"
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

struct ConfigurationItem {
    std::wstring name;
    std::wstring key;
    std::wstring parent;
};

/// The configuration and those it derives from, the nearest first and without "Base".
std::vector<std::wstring> WithParents(const std::vector<ConfigurationItem>& items, const std::wstring& name)
{
    std::vector<std::wstring> result;
    auto item = std::ranges::find_if(
        items, [&name](const ConfigurationItem& other) { return EqualNoCase(other.name, name); });
    while (item != items.end() && item->name != L"Base" && result.size() < items.size()) { // a cycle ends, too
        result.push_back(item->name);
        item = std::ranges::find(items, item->parent, &ConfigurationItem::key);
    }
    return result;
}

/// The project names a .bpi without its folder, and it is rarely next to the project. Looks for it
/// where C++Builder has its own, in the folder of the platform and the configuration, or of one the
/// configuration derives from. If it is not there either, the path stays as it is.
void FindImportLibrary(SourceFile& file, const std::wstring& platform, const std::vector<std::wstring>& configurations)
{
    std::error_code error;
    if (file.path.find(L"$(") != std::wstring::npos || fs::exists(file.path, error)) {
        return;
    }
    std::vector<Property>& properties = file.sections.front().properties; // see MakeFile()
    if (BdsLibFolder().empty()) {
        properties.push_back({L"Not found", L"The library folder of C++Builder (BDSLIB) is unknown"});
        return;
    }
    const fs::path folder = BdsLibFolder() / platform;
    for (const std::wstring& configuration : configurations) {
        const fs::path path = (folder / configuration / file.name).lexically_normal();
        if (fs::exists(path, error)) {
            file.path = path.wstring();
            std::ranges::find(properties, L"Path", &Property::name)->value = file.path;
            return;
        }
    }
    properties.push_back({L"Not found", L"Neither here nor below " + folder.wstring()});
}

/// The property groups by the key in their condition: "Cfg_1" for a configuration on all
/// platforms, "Cfg_1_Win64x" for it on one platform.
using KeyedProperties = std::map<std::wstring, std::vector<Property>>;

std::vector<Property> ReadProperties(const xml::Node& group)
{
    std::vector<Property> properties;
    for (const xml::Node& node : group.children) {
        properties.push_back({node.name, node.text});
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

/// Adds what is set for the key: first the option sets, then the project's own values, which win.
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
    if (it != settings.properties.end() && !it->second.empty()) {
        sections.push_back({title, it->second});
    }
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

/// The active project's path from the .groupproj.local next to the group, if there is one.
std::optional<std::wstring> ReadActiveProject(const fs::path& group)
{
    fs::path local = group;
    local += L".local";
    try {
        const xml::Node root = xml::Load(local);
        if (const xml::Node* personality = root.Child(L"Default.Personality")) {
            if (const xml::Node* projects = personality->Child(L"Projects")) {
                return std::wstring(projects->Attribute(L"ActiveProject"));
            }
        }
    } catch (const xml::Error&) {
        // The IDE's own state; the group is complete without it.
    }
    return std::nullopt;
}

xml::Node LoadMsBuildFile(const fs::path& file)
{
    xml::Node root = xml::Load(file);
    if (root.name != L"Project") {
        throw xml::Error(L"The file is not an MSBuild project.");
    }
    return root;
}

/// Never throws xml::Error: a project is worth showing without its option set.
OptionSet LoadOptionSet(const fs::path& directory, std::wstring_view include)
{
    const SourceFile file = MakeFile(directory, include);
    OptionSet set;
    set.path = file.path;
    set.name = file.name;
    set.sections = file.sections;
    try {
        for (const xml::Node& group : LoadMsBuildFile(set.path).children) {
            if (group.name == L"PropertyGroup" && !group.children.empty()) {
                set.options.push_back({std::wstring(group.Attribute(L"Condition")), ReadProperties(group)});
            }
        }
    } catch (const xml::Error& error) {
        set.error = error.Message();
        set.sections.front().properties.push_back({L"Error", set.error});
    }
    for (const PropertySection& options : set.options) {
        set.sections.push_back({options.title.empty() ? L"Options" : L"Options, if " + options.title,
                                options.properties});
    }
    return set;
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
        try {
            group.projects.push_back(LoadProject(path));
        } catch (const xml::Error& error) {
            group.projects.push_back(UnreadableProject(path, error.Message()));
        }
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

} // namespace

bool EqualNoCase(std::wstring_view a, std::wstring_view b)
{
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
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

Project LoadProject(const fs::path& file)
{
    const xml::Node root = LoadMsBuildFile(file);
    const fs::path directory = file.parent_path();

    Project project;
    project.path = file;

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
    PropertySection general{L"Project", {}};
    for (const xml::Node& group : root.children) {
        if (group.name == L"PropertyGroup") {
            take(appType, group, L"AppType");
            take(projectType, group, L"ProjectType");
            take(mainSource, group, L"MainSource");
            take(project.activeConfiguration, group, L"Config");
            take(project.activePlatform, group, L"Platform");
            const std::wstring_view condition = group.Attribute(L"Condition");
            if (condition.empty()) {
                std::ranges::move(ReadProperties(group), std::back_inserter(general.properties));
            } else if (const auto key = SettingsKey(condition)) {
                std::ranges::move(ReadProperties(group), std::back_inserter(settings.properties[*key]));
            }
        } else if (group.name == L"Import") {
            const std::wstring_view include = group.Attribute(L"Project");
            if (EqualNoCase(fs::path(include).extension().wstring(), L".optset")) {
                // Without a condition of the usual form it applies everywhere, like Base.
                const std::wstring key = SettingsKey(group.Attribute(L"Condition")).value_or(L"Base");
                settings.optionSets[key].push_back(LoadOptionSet(directory, include));
            }
        } else if (group.name == L"ItemGroup") {
            for (const xml::Node& node : group.children) {
                const std::wstring_view include = node.Attribute(L"Include");
                if (include.empty()) {
                    continue;
                }
                if (node.name == L"BuildConfiguration") {
                    configurations.push_back({std::wstring(include), std::wstring(node.ChildText(L"Key")),
                                              std::wstring(node.ChildText(L"CfgParent"))});
                    continue;
                }
                Item item;
                item.type = node.name;
                item.file = MakeFile(directory, include == L"$(MainSource)" ? mainSource : include);
                PropertySection details{L"Project item", {{L"Type", node.name}}};
                std::ranges::move(ReadProperties(node), std::back_inserter(details.properties));
                item.file.sections.push_back(std::move(details));
                item.header = node.ChildText(L"DependentOn");
                item.formType = node.ChildText(L"FormType");
                if (const std::wstring order(node.ChildText(L"BuildOrder")); !order.empty()) {
                    item.buildOrder = static_cast<int>(std::wcstol(order.c_str(), nullptr, 10));
                }
                items.push_back(std::move(item));
            }
        }
    }

    const std::wstring extension = TargetExtension(appType, projectType);
    project.name = file.stem().wstring() + extension;
    project.package = extension == L".bpl";
    const std::vector<std::wstring> active = WithParents(configurations, project.activeConfiguration);
    std::vector<Item> contained;
    for (Item& item : items) {
        if (item.type == L"PackageImport") {
            FindImportLibrary(item.file, project.activePlatform, active);
            if (project.package) {
                project.requiredPackages.push_back(std::move(item.file));
                continue;
            }
        }
        contained.push_back(std::move(item));
    }
    SortByName(project.requiredPackages);
    project.files = BuildFiles(directory, std::move(contained));
    if (project.package) {
        SortByName(project.files);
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
                    }
                    allPlatforms.push_back(std::move(name));
                }
                project.platformSections.push_back(std::move(enabled));
            }
        }
    }
    for (TargetPlatform& platform : project.platforms) {
        for (const ConfigurationItem& configuration : configurations) {
            AddSections(platform.sections,
                        configuration.name == L"Base" ? std::wstring(L"All configurations") : configuration.name,
                        settings, configuration.key + L'_' + platform.name);
        }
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
    const xml::Node root = LoadMsBuildFile(file);

    ProjectGroup group;
    group.path = file;
    group.name = file.stem().wstring();
    LoadProjects(group, ProjectPaths(root, file.parent_path()), progress, stop);

    if (!group.projects.empty()) {
        group.active = 0;
    }
    if (const auto active = ReadActiveProject(file)) {
        const auto it = std::ranges::find_if(group.projects, [&active](const Project& project) {
            return EqualNoCase(project.path.native(), *active);
        });
        if (it != group.projects.end()) {
            group.active = static_cast<size_t>(it - group.projects.begin());
        }
    }

    for (const xml::Node& properties : root.children) {
        if (properties.name == L"PropertyGroup") {
            std::ranges::move(ReadProperties(properties), std::back_inserter(group.properties));
        }
    }
    DescribeGroup(group);
    return group;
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

size_t FailedProjects(const ProjectGroup& group)
{
    return static_cast<size_t>(
        std::ranges::count_if(group.projects, [](const Project& project) { return !project.error.empty(); }));
}
