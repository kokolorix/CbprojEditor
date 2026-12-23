#include "Project.h"

#include <windows.h>

#include <algorithm>
#include <climits>
#include <cwchar>
#include <map>
#include <iterator>
#include <optional>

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
            members.push_back(MakeFile(directory, item.header));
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
            members.push_back(std::move(file));
        }
        if (members.empty()) {
            continue;
        }
        for (const SourceFile& member : members) {
            claim(member.path);
        }
        members.push_back(item.file);
        std::ranges::sort(members, [](const SourceFile& a, const SourceFile& b) {
            return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
        });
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

std::vector<BuildConfiguration> ConfigurationsBelow(const std::vector<ConfigurationItem>& items,
                                                    const std::wstring& parent, size_t depth = 0)
{
    std::vector<BuildConfiguration> result;
    if (depth > items.size()) { // a cycle in the file
        return result;
    }
    for (const ConfigurationItem& item : items) {
        if (item.parent == parent && item.key != parent) {
            result.push_back({item.name, ConfigurationsBelow(items, item.key, depth + 1)});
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
    for (const xml::Node& group : root.children) {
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
                    configurations.push_back({std::wstring(include), std::wstring(node.ChildText(L"Key")),
                                              std::wstring(node.ChildText(L"CfgParent"))});
                    continue;
                }
                Item item;
                item.type = node.name;
                item.file = MakeFile(directory, include == L"$(MainSource)" ? mainSource : include);
                item.header = node.ChildText(L"DependentOn");
                item.formType = node.ChildText(L"FormType");
                if (const std::wstring order(node.ChildText(L"BuildOrder")); !order.empty()) {
                    item.buildOrder = static_cast<int>(std::wcstol(order.c_str(), nullptr, 10));
                }
                items.push_back(std::move(item));
            }
        }
    }

    project.name = file.stem().wstring() + TargetExtension(appType, projectType);
    project.files = BuildFiles(directory, std::move(items));

    // "Base" is the root that Debug and Release derive from, not a configuration one can build.
    for (BuildConfiguration& top : ConfigurationsBelow(configurations, L"")) {
        if (top.name == L"Base") {
            std::ranges::move(top.children, std::back_inserter(project.configurations));
        } else {
            project.configurations.push_back(std::move(top));
        }
    }

    if (const xml::Node* extensions = root.Child(L"ProjectExtensions")) {
        if (const xml::Node* borland = extensions->Child(L"BorlandProject")) {
            if (const xml::Node* platforms = borland->Child(L"Platforms")) {
                for (const xml::Node& platform : platforms->children) {
                    if (EqualNoCase(platform.text, L"True")) {
                        project.platforms.emplace_back(platform.Attribute(L"value"));
                    }
                }
            }
        }
    }
    return project;
}

ProjectGroup LoadProjectGroup(const fs::path& file)
{
    const xml::Node root = LoadMsBuildFile(file);
    const fs::path directory = file.parent_path();

    ProjectGroup group;
    group.path = file;
    group.name = file.stem().wstring();
    for (const xml::Node& items : root.children) {
        if (items.name != L"ItemGroup") {
            continue;
        }
        for (const xml::Node& node : items.children) {
            const std::wstring_view include = node.Attribute(L"Include");
            if (node.name != L"Projects" || include.empty()) {
                continue;
            }
            const fs::path path = (directory / include).lexically_normal();
            try {
                group.projects.push_back(LoadProject(path));
            } catch (const xml::Error& error) {
                Project project;
                project.path = path;
                project.name = path.filename().wstring();
                project.error = error.Message();
                group.projects.push_back(std::move(project));
            }
        }
    }

    if (const auto active = ReadActiveProject(file)) {
        const auto it = std::ranges::find_if(group.projects, [&active](const Project& project) {
            return EqualNoCase(project.path.wstring(), *active);
        });
        if (it != group.projects.end()) {
            group.active = static_cast<size_t>(it - group.projects.begin());
        }
    }
    return group;
}
