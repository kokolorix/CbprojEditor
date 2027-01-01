#include "ProjectEdit.h"

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <iterator>
#include <map>
#include <optional>
#include <regex>
#include <set>

#include "MsBuild.h"
#include "NewProject.h"
#include "Project.h"
#include "ProjectOptions.h"
#include "TextFile.h"
#include "Unit.h"
#include "XmlEdit.h"

namespace fs = std::filesystem;

namespace {

/// The root element, whose positions are certain to be there.
xml::Node ParseForEditing(std::string_view text)
{
    xml::Node root = xml::Parse(text);
    if (root.extent.begin == xml::kNoPosition) {
        throw xml::Error(L"Only files in UTF-8 can be changed.");
    }
    return root;
}

/// Makes sure that the result can be read before anyone gets to see it.
std::string ApplyChecked(std::string_view text, std::vector<xml::Change> changes)
{
    std::string result = xml::Apply(text, std::move(changes));
    xml::Parse(result);
    return result;
}

const xml::Node* FindAt(const xml::Node& node, size_t position)
{
    if (node.extent.begin == position) {
        return &node;
    }
    for (const xml::Node& child : node.children) {
        if (child.extent.begin <= position && position < child.extent.end) {
            return FindAt(child, position);
        }
    }
    return nullptr;
}

const xml::Node& NodeAt(const xml::Node& root, size_t position)
{
    const xml::Node* node = FindAt(root, position);
    if (!node || node == &root) {
        throw xml::Error(L"The place in the file was not found.");
    }
    return *node;
}

std::wstring_view Trimmed(std::wstring_view text)
{
    constexpr std::wstring_view space = L" \t\r\n";
    const size_t first = text.find_first_not_of(space);
    return first == std::wstring_view::npos ? std::wstring_view()
                                            : text.substr(first, text.find_last_not_of(space) - first + 1);
}

// --- Levels ---

/// A level such as "Cfg_1_Win64x": the key of the configuration and the platform, which may be empty.
struct Level {
    std::wstring configuration;
    std::wstring platform;
};

struct Configuration {
    std::wstring name;
    std::wstring key;
    std::wstring parent;
};

std::vector<Configuration> Configurations(const xml::Node& root)
{
    std::vector<Configuration> result;
    for (const xml::Node& group : root.children) {
        for (const xml::Node& node : group.children) {
            if (group.name == L"ItemGroup" && node.name == L"BuildConfiguration") {
                result.push_back({std::wstring(node.Attribute(L"Include")), std::wstring(node.ChildText(L"Key")),
                                  std::wstring(node.ChildText(L"CfgParent"))});
            }
        }
    }
    return result;
}

Level SplitLevel(const std::wstring& level, const std::vector<Configuration>& configurations)
{
    Level best;
    for (const Configuration& configuration : configurations) {
        const std::wstring& key = configuration.key;
        if (key.size() <= best.configuration.size()) {
            continue;
        }
        if (level == key) {
            return {key, {}};
        }
        if (level.starts_with(key + L'_')) {
            best = {key, level.substr(key.size() + 1)};
        }
    }
    if (best.configuration.empty()) {
        throw xml::Error(L"The project has no configuration for " + level + L".");
    }
    return best;
}

/// The level whose settings the group holds; empty if it holds none, see SettingsKey() in Project.cpp.
std::wstring SettingsOf(const xml::Node& group)
{
    static const std::wregex pattern(LR"(\s*'\$\((\w+)\)'\s*!=\s*''\s*(?:[Aa][Nn][Dd]\s+Exists\(.*\)\s*)?)");
    const std::wstring condition(group.Attribute(L"Condition"));
    std::wsmatch match;
    return (group.name == L"PropertyGroup" || group.name == L"Import") && std::regex_match(condition, match, pattern)
               ? match[1].str()
               : std::wstring();
}

/// Whether the group sets the properties of the level; in an option set it is the condition of the group.
bool HoldsLevel(const xml::Node& group, const std::wstring& level)
{
    return group.name == L"PropertyGroup" &&
           (group.Attribute(L"Condition") == level || (!level.empty() && SettingsOf(group) == level));
}

/// The configuration and those it derives from, the nearest first.
std::vector<std::wstring> Chain(const std::vector<Configuration>& configurations, std::wstring key)
{
    std::vector<std::wstring> chain;
    while (!key.empty() && std::ranges::find(chain, key) == chain.end()) {
        chain.push_back(key);
        const auto it = std::ranges::find(configurations, key, &Configuration::key);
        key = it != configurations.end() ? it->parent : std::wstring();
    }
    return chain;
}

/// The configuration whose levels the group switches on, and the key of the level; both are empty for another group.
std::pair<std::wstring, std::wstring> SwitchOf(const xml::Node& group, const std::vector<Configuration>& configurations)
{
    const std::wstring condition(group.Attribute(L"Condition"));
    if (group.name != L"PropertyGroup" || condition.empty() || !SettingsOf(group).empty()) {
        return {};
    }
    // The first element sets the key itself, the others those that it derives from. Very old files have another order.
    for (const xml::Node& node : group.children) {
        if (condition.find(L"'$(" + node.name + L")'!=''") == std::wstring::npos) {
            continue;
        }
        try {
            return {SplitLevel(node.name, configurations).configuration, node.name};
        } catch (const xml::Error&) {
            // Of a configuration that is gone.
        }
    }
    return {};
}

/// The group that switches a level on.
///
/// @param parents  The keys of the configurations that it derives from, the nearest first.
xml::NewElement MakeSwitch(const std::wstring& key, const std::wstring& condition, const std::vector<std::wstring>& parents)
{
    xml::NewElement group{L"PropertyGroup", {{L"Condition", condition + L" or '$(" + key + L")'!=''"}}};
    group.children.push_back({key, {}, L"true"});
    if (!parents.empty()) {
        group.children.push_back({L"CfgParent", {}, parents.front()});
    }
    for (const std::wstring& parent : parents) {
        group.children.push_back({parent, {}, L"true"});
    }
    return group;
}

/// The groups for a level that has none: one that switches the level on, unless it is there, and one
/// with the property. Both come behind those that they depend on.
std::vector<xml::Change> MakeLevel(std::string_view text, const xml::Node& root, const std::wstring& key,
                                   xml::NewElement property)
{
    const std::vector<Configuration> configurations = Configurations(root);
    const Level level = SplitLevel(key, configurations);
    const std::vector<std::wstring> chain = Chain(configurations, level.configuration);

    const xml::Node* lastGroup = nullptr;
    std::map<std::wstring, const xml::Node*> switches; // the last one for each configuration
    std::map<std::wstring, const xml::Node*> settings;
    bool switched = false;
    for (const xml::Node& group : root.children) {
        if (group.name == L"PropertyGroup") {
            lastGroup = &group;
        }
        if (const std::wstring own = SettingsOf(group); !own.empty()) {
            try {
                settings[SplitLevel(own, configurations).configuration] = &group;
            } catch (const xml::Error&) {
                // Settings of a configuration that is gone.
            }
        } else if (const auto [configuration, switchKey] = SwitchOf(group, configurations); !switchKey.empty()) {
            switches[configuration] = &group;
            switched = switched || switchKey == key;
        }
    }
    if (!lastGroup) {
        throw xml::Error(L"The project has no settings.");
    }
    const auto nearest = [&](const std::map<std::wstring, const xml::Node*>& groups) -> const xml::Node* {
        for (const std::wstring& configuration : chain) {
            if (const auto it = groups.find(configuration); it != groups.end()) {
                return it->second;
            }
        }
        return nullptr;
    };

    std::vector<xml::Change> changes;
    const xml::Node* lastSwitch = nearest(switches);
    if (lastSwitch && chain.size() > 1) { // those that derive from it switch it on, which the one for a platform needs
        for (const auto& [configuration, group] : switches) {
            const std::vector<std::wstring> above = Chain(configurations, configuration);
            if (std::ranges::find(above, level.configuration) != above.end() &&
                lastSwitch->extent.begin < group->extent.begin) {
                lastSwitch = group;
            }
        }
    }
    if (!switched) {
        if (!lastSwitch) {
            throw xml::Error(L"The project does not define its configurations in the usual way.");
        }
        const auto it = std::ranges::find(configurations, level.configuration, &Configuration::key);
        std::vector<std::wstring> parents = chain;
        std::wstring condition = L"('$(Platform)'=='" + level.platform + L"' and '$(" + level.configuration + L")'=='true')";
        if (level.platform.empty()) {
            condition = L"'$(Config)'=='" + it->name + L"'";
            parents.erase(parents.begin());
        }
        changes.push_back(xml::InsertAfter(text, *lastSwitch, MakeSwitch(key, condition, parents)));
    }

    const xml::Node* behind = nearest(settings);
    if (!behind) {
        behind = lastGroup;
    }
    xml::NewElement group{L"PropertyGroup", {{L"Condition", L"'$(" + key + L")'!=''"}}};
    group.children.push_back(std::move(property));
    changes.push_back(xml::InsertAfter(text, *behind, group));
    return changes;
}

// --- Files ---

fs::path FullPath(const fs::path& directory, std::wstring_view include)
{
    return (directory / include).lexically_normal();
}

bool SamePath(const fs::path& a, const fs::path& b)
{
    return EqualNoCase(a.native(), b.native());
}

const wchar_t* ItemType(const fs::path& file)
{
    static constexpr struct {
        const wchar_t* extension;
        const wchar_t* type;
    } types[]{
        {L".cpp", L"CppCompile"},     {L".cc", L"CppCompile"},     {L".cxx", L"CppCompile"},
        {L".c", L"CppCompile"},       {L".pas", L"DelphiCompile"}, {L".asm", L"AsmCompile"},
        {L".rc", L"ResourceCompile"}, {L".res", L"ResFiles"},      {L".dcr", L"ResFiles"},
        {L".dfm", L"FormResources"},  {L".fmx", L"FormResources"}, {L".lib", L"LibFiles"},
        {L".a", L"LibFiles"},         {L".obj", L"ObjFiles"},      {L".o", L"ObjFiles"},
        {L".bpi", L"PackageImport"},
    };
    const std::wstring extension = file.extension().wstring();
    for (const auto& entry : types) {
        if (EqualNoCase(extension, entry.extension)) {
            return entry.type;
        }
    }
    return L"None";
}

std::wstring FileNameOf(const xml::Node& item)
{
    return fs::path(item.Attribute(L"Include")).filename().wstring();
}

bool LessNoCase(const std::wstring& a, const std::wstring& b)
{
    return _wcsicmp(a.c_str(), b.c_str()) < 0;
}

/// Where a new item goes: by name if the files are sorted by name, otherwise next to those of its type,
/// among them by name if these are sorted.
xml::Change InsertItem(std::string_view text, const xml::Node& items, const xml::NewElement& item)
{
    const std::wstring name = fs::path(item.attributes.front().second).filename().wstring();
    std::vector<const xml::Node*> files;
    std::vector<const xml::Node*> same;
    const xml::Node* firstConfiguration = nullptr;
    for (const xml::Node& node : items.children) {
        if (node.name == item.name) {
            same.push_back(&node);
        }
        if (node.name != L"BuildConfiguration") {
            files.push_back(&node);
        } else if (!firstConfiguration) {
            firstConfiguration = &node;
        }
    }
    for (const std::vector<const xml::Node*>& neighbors : {files, same}) {
        if (neighbors.size() < 2 || !std::ranges::is_sorted(neighbors, [](const xml::Node* a, const xml::Node* b) {
                return LessNoCase(FileNameOf(*a), FileNameOf(*b));
            })) {
            continue;
        }
        for (const xml::Node* node : neighbors) {
            if (LessNoCase(name, FileNameOf(*node))) {
                return xml::InsertBefore(text, *node, item);
            }
        }
        return xml::InsertAfter(text, *neighbors.back(), item);
    }
    if (!same.empty() || !files.empty()) {
        return xml::InsertAfter(text, same.empty() ? *files.back() : *same.back(), item);
    }
    return firstConfiguration ? xml::InsertBefore(text, *firstConfiguration, item) : xml::Append(text, items, item);
}

// --- Virtual folders ---

const xml::Node* FindPersonality(const xml::Node& root)
{
    const xml::Node* extensions = root.Child(L"ProjectExtensions");
    const xml::Node* borland = extensions ? extensions->Child(L"BorlandProject") : nullptr;
    return borland ? borland->Child(L"CPlusPlusBuilder.Personality") : nullptr;
}

const xml::Node* FindFolderIn(const xml::Node& parent, std::wstring_view id)
{
    for (const xml::Node& node : parent.children) {
        if (node.name == L"VFOLDER" && EqualNoCase(node.Attribute(L"ID"), id)) {
            return &node;
        }
        if (const xml::Node* below = FindFolderIn(node, id)) {
            return below;
        }
    }
    return nullptr;
}

const xml::Node& FolderNode(const xml::Node& root, std::wstring_view id)
{
    const xml::Node* personality = FindPersonality(root);
    const xml::Node* folders = personality ? personality->Child(L"VFOLDERS") : nullptr;
    const xml::Node* folder = folders ? FindFolderIn(*folders, id) : nullptr;
    if (!folder) {
        throw xml::Error(L"The virtual folder was not found.");
    }
    return *folder;
}

/// Puts an item into a folder, or into none if the ID is empty.
void SetFolder(std::vector<xml::Change>& changes, std::string_view text, const xml::Node& item, const std::wstring& id)
{
    const xml::Node* present = item.Child(L"VirtualFolder");
    if (present) {
        changes.push_back(!id.empty()                  ? xml::SetText(text, *present, id)
                          : item.children.size() == 1 ? xml::SetText(text, item, {}) // back to <None Include="..."/>
                                                      : xml::Remove(text, *present));
    } else if (!id.empty()) { // C++Builder has it first
        const xml::NewElement folder{L"VirtualFolder", {}, id};
        changes.push_back(item.children.empty() ? xml::Append(text, item, folder)
                                                : xml::InsertBefore(text, item.children.front(), folder));
    }
}

// --- Groups ---

std::vector<std::wstring> Split(std::wstring_view list)
{
    std::vector<std::wstring> result;
    while (!list.empty()) {
        const size_t end = std::min(list.find(L';'), list.size());
        if (const std::wstring_view entry = Trimmed(list.substr(0, end)); !entry.empty()) {
            result.emplace_back(entry);
        }
        list.remove_prefix(std::min(end + 1, list.size()));
    }
    return result;
}

std::wstring Join(const std::vector<std::wstring>& entries)
{
    std::wstring result;
    for (const std::wstring& entry : entries) {
        result += (result.empty() ? L"" : L";") + entry;
    }
    return result;
}

/// A place in a group with the rank of the project that it belongs to.
using RankedNode = std::pair<size_t, const xml::Node*>;

/// Sorts the elements by their rank. Each one moves as it is written, into the place of another.
void Reorder(std::vector<xml::Change>& changes, std::string_view text, const std::vector<RankedNode>& nodes)
{
    std::vector<RankedNode> sorted = nodes;
    std::ranges::stable_sort(sorted, {}, &RankedNode::first);
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (sorted[i].second != nodes[i].second) {
            const xml::Extent& place = nodes[i].second->extent;
            const xml::Extent& from  = sorted[i].second->extent;
            changes.push_back({place.begin, place.end, std::string(text.substr(from.begin, from.end - from.begin))});
        }
    }
}

/// The three targets that build all projects, with what is added to the name of a project's target.
constexpr struct {
    const wchar_t* name;
    const wchar_t* suffix;
} kAllTargets[]{{L"Build", L""}, {L"Clean", L":Clean"}, {L"Make", L":Make"}};

const xml::Node* FindTarget(const xml::Node& root, std::wstring_view name)
{
    for (const xml::Node& node : root.children) {
        if (node.name == L"Target" && EqualNoCase(node.Attribute(L"Name"), name)) {
            return &node;
        }
    }
    return nullptr;
}

std::vector<const xml::Node*> ProjectNodes(const xml::Node& root)
{
    std::vector<const xml::Node*> result;
    for (const xml::Node& items : root.children) {
        for (const xml::Node& node : items.children) {
            if (items.name == L"ItemGroup" && node.name == L"Projects" && !node.Attribute(L"Include").empty()) {
                result.push_back(&node);
            }
        }
    }
    return result;
}

/// The project's name without what a target must not contain, and unlike all others.
std::wstring TargetName(const fs::path& project, const xml::Node& root)
{
    std::wstring name = project.stem().wstring();
    std::ranges::replace_if(name, [](wchar_t c) { return std::wcschr(L"$@();%*?.:", c) != nullptr; }, L'_');
    std::wstring unique = name;
    for (int i = 2; FindTarget(root, unique); ++i) {
        unique = name + L'_' + std::to_wstring(i);
    }
    return unique;
}

/// Behind the last project, with its three targets behind those of the others, and in the targets
/// that build all of them.
std::string AddProject(std::string_view text, const fs::path& directory, const fs::path& project)
{
    const xml::Node root = ParseForEditing(text);
    const std::vector<const xml::Node*> present = ProjectNodes(root);
    if (std::ranges::any_of(present, [&](const xml::Node* node) {
            return SamePath(FullPath(directory, node->Attribute(L"Include")), project);
        })) {
        return std::string(text);
    }

    const xml::Node* items = root.Child(L"ItemGroup");
    const xml::Node* lastTarget = nullptr; // of a single project
    const xml::Node* last = nullptr;       // the last one that a target can follow
    for (const xml::Node& node : root.children) {
        if (node.name == L"Target" && node.Child(L"MSBuild")) {
            lastTarget = &node;
        }
        if (node.name != L"Import") {
            last = &node;
        }
    }
    if (!items) {
        throw xml::Error(L"The group has no list of projects.");
    }

    const std::wstring include = ProjectEdit::RelativePath(project, directory);
    const std::wstring name = TargetName(project, root);
    const xml::Node* build = FindTarget(root, kAllTargets[0].name);
    std::vector<xml::Change> changes;
    const xml::NewElement item{L"Projects", {{L"Include", include}}, {}, {{L"Dependencies"}}};
    changes.push_back(present.empty() ? xml::Append(text, *items, item) : xml::InsertAfter(text, *present.back(), item));

    std::vector<xml::NewElement> missing;
    for (const auto& all : kAllTargets) {
        xml::NewElement msBuild{L"MSBuild", {{L"Projects", include}}};
        if (*all.suffix) {
            msBuild.attributes.emplace_back(L"Targets", all.name);
        }
        const xml::NewElement target{L"Target", {{L"Name", name + all.suffix}}, {}, {std::move(msBuild)}};
        changes.push_back(lastTarget ? xml::InsertAfter(text, *lastTarget, target)
                          : build    ? xml::InsertBefore(text, *build, target)
                                     : xml::InsertAfter(text, *last, target));

        const xml::Node* common = FindTarget(root, all.name);
        if (!common) {
            missing.push_back({L"Target", {{L"Name", all.name}}, {},
                               {{L"CallTarget", {{L"Targets", name + all.suffix}}}}});
        } else if (const xml::Node* call = common->Child(L"CallTarget")) {
            std::vector<std::wstring> called = Split(call->Attribute(L"Targets"));
            called.push_back(name + all.suffix);
            changes.push_back(xml::SetAttribute(text, *call, L"Targets", Join(called)));
        } else {
            changes.push_back(xml::Append(text, *common, {L"CallTarget", {{L"Targets", name + all.suffix}}}));
        }
    }
    for (const xml::NewElement& target : missing) {
        changes.push_back(xml::InsertAfter(text, *last, target));
    }
    return ApplyChecked(text, std::move(changes));
}

// --- Build events ---

/// The configuration and the platform whose build events the group at the end of a project holds; the names are
/// empty for another group, also for the ones of a single file.
std::pair<std::wstring, std::wstring> EventsOf(const xml::Node& group)
{
    static const std::wregex pattern(
        LR"(\s*'\$\(Config\)'\s*==\s*'([^']+)'\s+[Aa][Nn][Dd]\s+'\$\(Platform\)'\s*==\s*'([^']+)'\s*)");
    const std::wstring condition(group.Attribute(L"Condition"));
    std::wsmatch match;
    if (group.name != L"PropertyGroup" || !std::regex_match(condition, match, pattern) ||
        std::ranges::none_of(group.children, [](const xml::Node& node) { return options::IsEventProperty(node.name); })) {
        return {};
    }
    return {match[1].str(), match[2].str()};
}

/// As C++Builder writes them there: joined to one command.
std::vector<xml::NewElement> EventElements(const wchar_t* name, const options::Event& event)
{
    std::wstring command;
    for (const wchar_t c : event.commands) {
        command += c == L'\n' ? std::wstring(L"&&") : std::wstring(1, c);
    }
    return {{name, {}, std::move(command)},
            {std::wstring(name) + L"IgnoreExitCode", {}, event.cancelOnError ? L"False" : L"True"}};
}

/// C++Builder keeps the build events for each configuration and platform that can be built, see UpdateBuildEvents(). Adds
/// the groups that are missing, if the project has any.
std::string AddMissingEvents(const fs::path& project, std::string_view text, const UnsavedText& unsaved)
{
    const xml::Node root = ParseForEditing(text);
    std::vector<const xml::Node*> groups;
    for (const xml::Node& group : root.children) {
        if (!EventsOf(group).first.empty()) {
            groups.push_back(&group);
        }
    }
    if (groups.empty()) {
        return std::string(text);
    }
    const ProjectLevels levels = ReadLevels(project, text, unsaved);
    std::vector<xml::Change> changes;
    for (const ProjectLevels::Configuration& configuration : levels.configurations) {
        for (const ProjectLevels::Platform& platform : levels.platforms) {
            const bool present = std::ranges::any_of(groups, [&](const xml::Node* group) {
                const auto [ownConfiguration, ownPlatform] = EventsOf(*group);
                return EqualNoCase(ownConfiguration, configuration.name) && EqualNoCase(ownPlatform, platform.name);
            });
            if (configuration.parent.empty() || !platform.enabled || present) { // "Base" cannot be built
                continue;
            }
            xml::NewElement added{L"PropertyGroup",
                                  {{L"Condition", L"'$(Config)'=='" + configuration.name + L"' And '$(Platform)'=='" +
                                                      platform.name + L"'"}}};
            for (const wchar_t* event : options::kEvents) {
                std::ranges::move(EventElements(event, options::EventOf(levels, configuration.key, platform.name, event)),
                                  std::back_inserter(added.children));
            }
            changes.push_back(xml::InsertAfter(text, *groups.back(), added));
        }
    }
    return ApplyChecked(text, std::move(changes));
}

// --- Configurations and platforms ---

const Configuration& ConfigurationOf(const std::vector<Configuration>& configurations, const std::wstring& name)
{
    const auto it = std::ranges::find_if(configurations, [&name](const Configuration& other) { return EqualNoCase(other.name, name); });
    if (it == configurations.end() || it->key.empty()) {
        throw xml::Error(L"The project has no configuration \"" + name + L"\".");
    }
    return *it;
}

/// What an option set sets without a condition. Throws xml::Error if the text is none.
std::vector<Property> OptionsOf(std::string_view content)
{
    const xml::Node root = xml::Parse(content);
    if (root.name != L"Project") {
        throw xml::Error(L"The file is not an option set.");
    }
    std::vector<Property> result;
    for (const xml::Node& group : root.children) {
        for (const xml::Node& node : group.children) {
            if (group.name == L"PropertyGroup" && group.Attribute(L"Condition").empty() && node.children.empty()) {
                result.push_back({node.name, node.text});
            }
        }
    }
    return result;
}

/// Where the project lists its platforms. Throws xml::Error if it does not.
const xml::Node& PlatformsNode(const xml::Node& root)
{
    const xml::Node* node = &root;
    for (const wchar_t* name : {L"ProjectExtensions", L"BorlandProject", L"Platforms"}) {
        node = node ? node->Child(name) : nullptr;
    }
    if (!node) {
        throw xml::Error(L"The project has no list of platforms. C++Builder adds it when it saves the project.");
    }
    return *node;
}

const xml::Node* FindPlatform(const xml::Node& platforms, const std::wstring& name)
{
    const auto it = std::ranges::find_if(platforms.children, [&name](const xml::Node& platform) {
        return EqualNoCase(platform.Attribute(L"value"), name);
    });
    return it != platforms.children.end() ? &*it : nullptr;
}

/// The platforms of Windows with their bits in TargetedPlatforms.
constexpr std::pair<const wchar_t*, unsigned long> kWindowsPlatforms[]{{L"Win32", 1}, {L"Win64", 2}, {L"Win64x", 0x100000}};

/// Brings the sum of all enabled platforms up to date. The bits of other systems stay as they are.
void SetTargeted(std::vector<xml::Change>& changes, std::string_view text, const xml::Node& root, const std::wstring& platform,
                 bool enabled)
{
    const auto bit = std::ranges::find_if(kWindowsPlatforms, [&platform](const auto& other) { return platform == other.first; });
    for (const xml::Node& group : root.children) {
        const xml::Node* targeted = group.name == L"PropertyGroup" ? group.Child(L"TargetedPlatforms") : nullptr;
        if (targeted && bit != std::end(kWindowsPlatforms)) {
            const unsigned long present = std::wcstoul(targeted->text.c_str(), nullptr, 10);
            changes.push_back(xml::SetText(text, *targeted,
                                           std::to_wstring(enabled ? present | bit->second : present & ~bit->second)));
            return;
        }
    }
}

/// Of which kind C++Builder would have made the project.
newproject::Kind KindOf(const xml::Node& root)
{
    std::wstring appType;
    std::wstring projectType;
    for (const xml::Node& group : root.children) {
        if (group.name == L"PropertyGroup") {
            appType     = appType.empty() ? std::wstring(group.ChildText(L"AppType")) : appType;
            projectType = projectType.empty() ? std::wstring(group.ChildText(L"ProjectType")) : projectType;
        }
    }
    using newproject::Kind;
    return EqualNoCase(appType, L"Package")         ? Kind::Package
           : EqualNoCase(appType, L"Library")       ? Kind::Library
           : EqualNoCase(appType, L"StaticLibrary") ? Kind::StaticLibrary
           : EqualNoCase(appType, L"Console")       ? Kind::Console
           : projectType == L"CppVCLApplication"    ? Kind::Vcl
                                                    : Kind::WinApi;
}

/// A value to set, by the key of its level.
struct Setting {
    std::wstring level;
    std::wstring name;
    std::wstring value;
};

std::string ApplySettings(std::string text, const std::vector<Setting>& settings)
{
    for (const Setting& setting : settings) {
        text = ProjectEdit::SetProperty(text, setting.level, setting.name, setting.value);
    }
    return text;
}

/// What C++Builder sets for a platform of Windows that is new to the project, in its order.
std::vector<Setting> PlatformSettings(const options::Editor& editor, const xml::Node& root, const std::wstring& platform)
{
    using Level = options::Editor::Level;
    std::vector<Setting> result;
    const auto set = [&](const Level& level, const std::wstring& name, const std::wstring& value) {
        if (editor.Inherited(level, name) != value) {
            result.push_back({level.Key(), name, value});
        }
    };
    const ProjectLevels& levels = editor.Levels();
    const auto base = std::ranges::find_if(levels.configurations, [](const auto& other) { return other.parent.empty(); });
    if (base == levels.configurations.end()) {
        return result;
    }
    std::wstring header;
    for (const xml::Node& items : root.children) {
        for (const xml::Node& item : items.children) {
            if (items.name == L"ItemGroup" && item.name == L"PCHCompile" && header.empty()) {
                header = item.Attribute(L"Include");
            }
        }
    }
    const newproject::Kind kind = KindOf(root);
    const auto framework = std::ranges::find(levels.general, L"FrameworkType", &Property::name);
    const bool vcl = framework != levels.general.end() && EqualNoCase(framework->value, L"VCL");
    const bool fmx = framework != levels.general.end() && EqualNoCase(framework->value, L"FMX");
    const bool win32 = platform == L"Win32";
    // The two older platforms need the same folders; those of the project are better than the usual ones.
    const std::wstring sibling = win32 ? L"Win64" : platform == L"Win64" ? L"Win32" : L"";
    std::wstring include = sibling.empty() ? std::wstring()
                                           : editor.Own({base->key, sibling}, L"IncludePath").value_or(std::wstring());
    if (include.empty() && !sibling.empty() && (vcl || fmx)) {
        include = std::wstring(L"$(BDSINCLUDE)\\windows\\") + (vcl ? L"vcl" : L"fmx") + L";$(IncludePath)";
    }
    const Level all{base->key, platform};
    if (!include.empty()) {
        set(all, L"IncludePath", include);
    }
    for (const auto& [name, value] : newproject::PlatformDefaults(kind, platform, header)) {
        if (name != L"IncludePath") {
            set(all, name, value);
        }
    }
    for (const ProjectLevels::Configuration& configuration : levels.configurations) {
        if (configuration.parent != base->key) {
            continue; // the others inherit it
        }
        const Level level{configuration.key, platform};
        if (kind == newproject::Kind::Vcl) {
            set(level, L"AppDPIAwarenessMode", L"PerMonitorV2");
        }
        // The IDE would complete the list of packages, but MSBuild links only "rtl" without one.
        constexpr const wchar_t* kImports = L"LinkPackageImports";
        if ((kind == newproject::Kind::Vcl || fmx) && EqualNoCase(editor.Get(level, L"UsePackages"), L"true") &&
            msbuild::SplitList(editor.Get(level, kImports)).empty()) {
            std::wstring imports = vcl ? L"rtl.bpi;vcl.bpi" : L"rtl.bpi;fmx.bpi";
            for (const ProjectLevels::Platform& other : levels.platforms) {
                const std::wstring present = other.name.starts_with(L"Win") ? editor.Get({configuration.key, other.name}, kImports)
                                                                            : std::wstring();
                if (!msbuild::SplitList(present).empty()) {
                    imports = present;
                    break;
                }
            }
            set(level, kImports, imports);
        }
        if (win32) { // without it MSBuild takes the classic compiler, which does not know modern C++
            set(level, L"BCC_UseClassicCompiler", L"false");
            if (editor.Own(Level{configuration.key, {}}, L"ILINK_LibraryPath").value_or(std::wstring()).find(L"$(BDSLIB)\\$(PLATFORM)\\debug") !=
                std::wstring::npos) {
                set(level, L"ILINK_LibraryPath", L"$(BDSLIB)\\$(PLATFORM)$(CC_SUFFIX)\\debug;$(ILINK_LibraryPath)");
            }
        }
    }
    return result;
}

/// What a new configuration that derives from "Base" needs to be built like the others, although C++Builder keeps it with
/// each of them: the compiler for Win32 and the packages to link.
std::vector<Setting> ConfigurationSettings(const options::Editor& editor, const std::wstring& key)
{
    std::vector<Setting> result;
    const ProjectLevels& levels = editor.Levels();
    const auto self = std::ranges::find(levels.configurations, key, &ProjectLevels::Configuration::key);
    for (const ProjectLevels::Platform& platform : levels.platforms) {
        for (const wchar_t* name : {L"AppDPIAwarenessMode", L"LinkPackageImports", L"LinkPackageStatics", L"BCC_UseClassicCompiler"}) {
            if (!editor.Get({key, platform.name}, name).empty()) {
                continue;
            }
            for (const ProjectLevels::Configuration& other : levels.configurations) {
                const std::wstring value = other.key != key && other.parent == self->parent
                                               ? editor.Get({other.key, platform.name}, name)
                                               : std::wstring();
                if (!value.empty()) {
                    result.push_back({key + L'_' + platform.name, name, value});
                    break;
                }
            }
        }
    }
    return result;
}

} // namespace

namespace ProjectEdit {

std::string SetValue(std::string_view text, size_t position, std::wstring_view value)
{
    const xml::Node root = ParseForEditing(text);
    const xml::Node& node = NodeAt(root, position);
    if (!node.children.empty()) {
        throw xml::Error(L"This is not a simple value.");
    }
    return ApplyChecked(text, {xml::SetText(text, node, Trimmed(value))});
}

std::string SetProperty(std::string_view text, const std::wstring& level, const std::wstring& name,
                        std::wstring_view value, bool cdata)
{
    const bool valid = !name.empty() && (std::iswalpha(name.front()) || name.front() == L'_') &&
                       std::ranges::all_of(name, [](wchar_t c) { return std::iswalnum(c) || c == L'_' || c == L'-'; });
    if (!valid) {
        throw xml::Error(L"\"" + name + L"\" is not a name for a property.");
    }
    const xml::Node root = ParseForEditing(text);
    const xml::Node* last = nullptr;
    const xml::Node* present = nullptr;
    for (const xml::Node& group : root.children) {
        if (!HoldsLevel(group, level)) {
            continue;
        }
        last = &group;
        for (const xml::Node& node : group.children) {
            if (EqualNoCase(node.name, name)) {
                present = &node; // the last one wins
            }
        }
    }
    xml::NewElement property{name, {}, std::wstring(Trimmed(value)), {}, cdata};
    if (present) {
        return cdata && present->text.empty() && present->children.empty() && !property.text.empty()
                   ? ApplyChecked(text, {xml::Replace(text, *present, property)})
                   : SetValue(text, present->extent.begin, value);
    }
    if (last) {
        return ApplyChecked(text, {xml::Append(text, *last, property)});
    }
    if (level.empty()) { // an option set without options
        const xml::NewElement group{L"PropertyGroup", {}, {}, {std::move(property)}};
        return ApplyChecked(text, {root.children.empty() ? xml::Append(text, root, group)
                                                         : xml::InsertBefore(text, root.children.front(), group)});
    }
    return ApplyChecked(text, MakeLevel(text, root, level, std::move(property)));
}

std::string RemoveProperty(std::string_view text, const std::wstring& level, const std::wstring& name)
{
    std::vector<size_t> positions;
    for (const xml::Node& group : ParseForEditing(text).children) {
        for (const xml::Node& node : group.children) {
            if (HoldsLevel(group, level) && EqualNoCase(node.name, name)) {
                positions.push_back(node.extent.begin);
            }
        }
    }
    return RemoveElements(text, positions);
}

std::string RemoveElements(std::string_view text, const std::vector<size_t>& positions)
{
    const xml::Node root = ParseForEditing(text);
    std::vector<xml::Change> changes;
    for (const size_t position : std::set<size_t>(positions.begin(), positions.end())) {
        changes.push_back(xml::Remove(text, NodeAt(root, position)));
    }
    return ApplyChecked(text, std::move(changes));
}

std::string UpdateBuildEvents(const fs::path& project, std::string_view before, std::string_view after,
                              const UnsavedText& unsaved)
{
    using Events = std::vector<options::Event>;
    const auto eventsOf = [](const ProjectLevels& levels, const std::wstring& configuration, const std::wstring& platform) {
        Events events;
        for (const wchar_t* event : options::kEvents) {
            events.push_back(options::EventOf(levels, configuration, platform, event));
        }
        return events;
    };
    struct Target {
        std::wstring configuration;
        ProjectLevels::Platform platform;
        Events before;
        Events after;
    };
    const ProjectLevels old     = ReadLevels(project, before, unsaved);
    const ProjectLevels present = ReadLevels(project, after, unsaved);
    std::vector<Target> targets;
    for (const ProjectLevels::Configuration& configuration : present.configurations) {
        if (configuration.parent.empty()) { // "Base" cannot be built
            continue;
        }
        for (const ProjectLevels::Platform& platform : present.platforms) {
            targets.push_back({configuration.name, platform, eventsOf(old, configuration.key, platform.name),
                               eventsOf(present, configuration.key, platform.name)});
        }
    }
    if (std::ranges::all_of(targets, [](const Target& target) { return target.before == target.after; })) {
        return std::string(after);
    }

    const xml::Node root = ParseForEditing(after);
    std::vector<const xml::Node*> groups;
    for (const xml::Node& group : root.children) {
        if (!EventsOf(group).first.empty()) {
            groups.push_back(&group);
        }
    }
    std::vector<xml::Change> changes;
    const bool any = std::ranges::any_of(targets, [](const Target& target) {
        return std::ranges::any_of(target.after, [](const options::Event& event) { return !event.commands.empty(); });
    });
    if (!any) { // C++Builder has these groups only if there is a command
        for (const xml::Node* group : groups) {
            const auto isEvent = [](const xml::Node& node) { return options::IsEventProperty(node.name); };
            if (std::ranges::all_of(group->children, isEvent)) {
                changes.push_back(xml::Remove(after, *group));
                continue;
            }
            for (const xml::Node& node : group->children) {
                if (isEvent(node)) {
                    changes.push_back(xml::Remove(after, node));
                }
            }
        }
        return ApplyChecked(after, std::move(changes));
    }

    for (const Target& target : targets) {
        const auto group = std::ranges::find_if(groups, [&target](const xml::Node* other) {
            const auto [configuration, platform] = EventsOf(*other);
            return EqualNoCase(configuration, target.configuration) && EqualNoCase(platform, target.platform.name);
        });
        if (group == groups.end()) {
            if (!groups.empty() && !target.platform.enabled) {
                continue; // the project has them only for some platforms
            }
            xml::NewElement added{L"PropertyGroup",
                                  {{L"Condition", L"'$(Config)'=='" + target.configuration + L"' And '$(Platform)'=='" +
                                                      target.platform.name + L"'"}}};
            for (size_t i = 0; i < options::kEvents.size(); ++i) {
                std::ranges::move(EventElements(options::kEvents[i], target.after[i]), std::back_inserter(added.children));
            }
            changes.push_back(groups.empty() ? xml::Append(after, root, added)
                                             : xml::InsertAfter(after, *groups.back(), added));
            continue;
        }
        for (size_t i = 0; i < options::kEvents.size(); ++i) {
            if (target.before[i] == target.after[i]) {
                continue;
            }
            for (const xml::NewElement& element : EventElements(options::kEvents[i], target.after[i])) {
                const xml::Node* node = (*group)->Child(element.name);
                changes.push_back(node ? xml::SetText(after, *node, element.text) : xml::Append(after, **group, element));
            }
        }
    }
    return ApplyChecked(after, std::move(changes));
}

std::string AddConfiguration(std::string_view text, const fs::path& project, const std::wstring& parent,
                             const std::wstring& name, const UnsavedText& unsaved)
{
    const xml::Node root = ParseForEditing(text);
    const std::vector<Configuration> configurations = Configurations(root);
    const Configuration& above = ConfigurationOf(configurations, parent);
    if (std::ranges::any_of(configurations, [&name](const Configuration& other) { return EqualNoCase(other.name, name); })) {
        throw xml::Error(L"The project has a configuration \"" + name + L"\" already.");
    }
    // Nothing of another configuration may be left for the key, also of one that is gone.
    int number = 1;
    while (text.find("Cfg_" + std::to_string(number)) != std::string_view::npos) {
        ++number;
    }
    const std::wstring key = L"Cfg_" + std::to_wstring(number);

    const xml::Node* last = nullptr;   // the last switch
    const xml::Node* parentSwitch = nullptr;
    const xml::Node* lastItem = nullptr;
    for (const xml::Node& group : root.children) {
        if (const std::wstring switched = SwitchOf(group, configurations).second; !switched.empty()) {
            last         = &group;
            parentSwitch = switched == above.key ? &group : parentSwitch;
        }
        for (const xml::Node& node : group.children) {
            if (group.name == L"ItemGroup" && node.name == L"BuildConfiguration") {
                lastItem = &node;
            }
        }
    }
    if (!parentSwitch || !lastItem) {
        throw xml::Error(L"The project does not define its configurations in the usual way.");
    }
    // It switches on what it derives from. MSBuild goes through the groups in their order, so those for the platforms of
    // its parent have to come later.
    const xml::Node& behind = above.parent.empty() ? *last : *parentSwitch;
    const xml::NewElement item{L"BuildConfiguration", {{L"Include", name}}, {}, {{L"Key", {}, key}, {L"CfgParent", {}, above.key}}};
    std::string result = ApplyChecked(
        text, {xml::InsertAfter(text, behind, MakeSwitch(key, L"'$(Config)'=='" + name + L"'", Chain(configurations, above.key))),
               xml::InsertAfter(text, *lastItem, item)});
    if (above.parent.empty()) { // another one has all that from its parent
        result = ApplySettings(result, ConfigurationSettings(options::Editor(project, result, unsaved), key));
    }
    return AddMissingEvents(project, result, unsaved);
}

std::string ReferenceOptionSet(std::string_view text, const fs::path& project, const std::wstring& configuration,
                               const fs::path& file, std::string_view content, const UnsavedText& unsaved)
{
    OptionsOf(content); // throws if it is none
    const fs::path directory = project.parent_path();
    const std::wstring include = RelativePath(file, directory);
    std::wstring key;
    {
        const xml::Node root = ParseForEditing(text);
        key = ConfigurationOf(Configurations(root), configuration).key;
        for (const xml::Node& group : root.children) {
            const std::wstring_view path = group.Attribute(L"Project");
            if (group.name != L"Import" || SettingsOf(group) != key ||
                !EqualNoCase(fs::path(path).extension().native(), L".optset")) {
                continue;
            }
            if (SamePath(FullPath(directory, path), file.lexically_normal())) {
                return std::string(text);
            }
        }
    }
    // C++Builder names only one option set there, also if the configuration imports more.
    const ProjectLevels levels = ReadLevels(project, text, unsaved);
    const auto own = levels.own.find(key);
    const bool first = own == levels.own.end() || std::ranges::none_of(own->second, [](const Property& property) {
        return property.name == L"CfgDependentOn" && !property.value.empty();
    });
    // This makes the group of the configuration as well if it has none.
    const std::string named = first ? SetProperty(text, key, L"CfgDependentOn", include) : std::string(text);
    const xml::Node root = ParseForEditing(named);
    std::vector<xml::Change> changes;
    const auto group = std::ranges::find_if(root.children, [&key](const xml::Node& other) { return HoldsLevel(other, key); });
    std::wstring quoted; // an apostrophe would end the name in the condition
    for (const wchar_t c : include) {
        quoted += c == L'\'' ? std::wstring(L"%27") : std::wstring(1, c);
    }
    changes.push_back(xml::InsertBefore(
        named, *group,
        {L"Import", {{L"Project", include}, {L"Condition", L"'$(" + key + L")'!='' And Exists('" + quoted + L"')"}}}));
    for (const xml::Node& items : root.children) {
        for (const xml::Node& item : items.children) {
            if (items.name == L"ItemGroup" && item.name == L"BuildConfiguration" && item.ChildText(L"Key") == key &&
                item.ChildText(L"DependentOn").empty()) {
                const xml::Node* present = item.Child(L"DependentOn");
                changes.push_back(present ? xml::SetText(named, *present, include)
                                          : xml::Append(named, item, {L"DependentOn", {}, include}));
            }
        }
    }
    return UpdateBuildEvents(project, text, ApplyChecked(named, std::move(changes)), unsaved);
}

std::string CopyOptionSet(std::string_view text, const fs::path& project, const std::wstring& configuration,
                          std::string_view content, bool replace, const UnsavedText& unsaved)
{
    const options::Editor::Level level{ConfigurationOf(Configurations(ParseForEditing(text)), configuration).key, {}};
    options::Editor editor(project, text, unsaved);
    const options::Editor present = editor;
    for (const Property& option : OptionsOf(content)) {
        if (!EqualNoCase(option.name, L"CfgDependentOn") && (replace || !present.Own(level, option.name))) {
            editor.Set(level, option.name, option.value);
        }
    }
    return editor.Changed() ? editor.Apply(text, unsaved) : std::string(text);
}

std::string NewOptionSet()
{
    return "\xEF\xBB\xBF"
           "<Project xmlns=\"http://schemas.microsoft.com/developer/msbuild/2003\">\r\n"
           "    <PropertyGroup>\r\n"
           "    </PropertyGroup>\r\n"
           "    <ProjectExtensions>\r\n"
           "        <Borland.Personality>CPlusPlusBuilder.Personality.12</Borland.Personality>\r\n"
           "        <Borland.ProjectType>OptionSet</Borland.ProjectType>\r\n"
           "        <BorlandProject>\r\n"
           "            <CPlusPlusBuilder.Personality/>\r\n"
           "        </BorlandProject>\r\n"
           "        <ProjectFileVersion>12</ProjectFileVersion>\r\n"
           "    </ProjectExtensions>\r\n"
           "</Project>\r\n";
}

std::vector<std::wstring> PlatformsToAdd(const Project& project)
{
    std::vector<std::wstring> result;
    if (project.platformSections.empty()) { // from before there were platforms
        return result;
    }
    for (const auto& [name, bit] : kWindowsPlatforms) {
        if (!FindName(PlatformNames(project), name)) {
            result.emplace_back(name);
        }
    }
    const bool vcl = std::ranges::any_of(project.sections, [](const PropertySection& section) {
        return std::ranges::any_of(section.properties, [](const Property& property) {
            return property.name == L"FrameworkType" && EqualNoCase(property.value, L"VCL");
        });
    });
    if (vcl) { // it is there for Windows only
        return result;
    }
    std::ranges::copy_if(project.otherPlatforms, std::back_inserter(result), [&result](const std::wstring& name) {
        return std::ranges::none_of(result, [&name](const std::wstring& other) { return EqualNoCase(other, name); });
    });
    return result;
}

std::string AddPlatform(std::string_view text, const fs::path& project, const std::wstring& platform, const UnsavedText& unsaved)
{
    const xml::Node root = ParseForEditing(text);
    const xml::Node& platforms = PlatformsNode(root);
    std::vector<xml::Change> changes;
    if (const xml::Node* present = FindPlatform(platforms, platform)) {
        changes.push_back(xml::SetText(text, *present, L"True"));
    } else {
        changes.push_back(xml::Append(text, platforms, {L"Platform", {{L"value", platform}}, L"True"}));
    }
    SetTargeted(changes, text, root, platform, true);
    std::string result = ApplyChecked(text, std::move(changes));

    const std::vector<Configuration> configurations = Configurations(root);
    const bool known = std::ranges::any_of(root.children, [&](const xml::Node& group) {
        const std::wstring key = SettingsOf(group);
        return std::ranges::any_of(configurations, [&](const Configuration& configuration) {
            return key == configuration.key + L'_' + platform;
        });
    });
    const bool windows = std::ranges::any_of(kWindowsPlatforms, [&platform](const auto& other) { return platform == other.first; });
    if (!known && windows) {
        result = ApplySettings(result, PlatformSettings(options::Editor(project, result, unsaved), root, platform));
    }
    return AddMissingEvents(project, result, unsaved);
}

std::string RemovePlatform(std::string_view text, const std::wstring& platform)
{
    const xml::Node root = ParseForEditing(text);
    const xml::Node& platforms = PlatformsNode(root);
    const xml::Node* present = FindPlatform(platforms, platform);
    const auto other = std::ranges::find_if(platforms.children, [present](const xml::Node& node) {
        return &node != present && EqualNoCase(node.text, L"True");
    });
    if (!present || other == platforms.children.end()) {
        throw xml::Error(L"The project needs a platform.");
    }
    std::vector<xml::Change> changes{xml::SetText(text, *present, L"False")};
    SetTargeted(changes, text, root, platform, false);
    const std::vector<Configuration> configurations = Configurations(root);
    const auto concerns = [&](const std::wstring& key) {
        return std::ranges::any_of(configurations, [&](const Configuration& configuration) {
            return !key.empty() && key == configuration.key + L'_' + platform;
        });
    };
    for (const xml::Node& group : root.children) {
        if (concerns(SettingsOf(group)) || concerns(SwitchOf(group, configurations).second) ||
            EqualNoCase(EventsOf(group).second, platform)) {
            changes.push_back(xml::Remove(text, group));
            continue;
        }
        const xml::Node* active = group.name == L"PropertyGroup" ? group.Child(L"Platform") : nullptr;
        if (active && EqualNoCase(active->text, platform)) {
            changes.push_back(xml::SetText(text, *active, other->Attribute(L"value")));
        }
    }
    return ApplyChecked(text, std::move(changes));
}

std::string AddFiles(std::string_view text, const fs::path& project, const std::vector<fs::path>& files,
                     const std::wstring& folder, const unit::Reader& read)
{
    std::error_code error;
    const auto exists = [&](const fs::path& file) {
        std::string bytes;
        return (read && read(file, bytes)) || fs::exists(file, error);
    };
    const auto content = [&read](const fs::path& file) { // empty if it cannot be read, the item just says less then
        std::string bytes;
        if (!read || !read(file, bytes)) {
            ReadFileBytes(file, bytes);
        }
        return bytes;
    };
    if (!folder.empty()) {
        FolderNode(ParseForEditing(text), folder); // throws if it is gone
    }
    const fs::path directory = project.parent_path();
    std::string result(text);

    std::vector<fs::path> wanted = files;
    const auto wants = [&wanted](const fs::path& file) {
        return std::ranges::any_of(wanted, [&file](const fs::path& other) { return SamePath(other, file); });
    };
    for (size_t i = 0; i < wanted.size(); ++i) {
        // A form belongs to its unit, so the unit is what gets added.
        const std::wstring type = ItemType(wanted[i]);
        fs::path source = wanted[i];
        if (type == L"FormResources" && exists(source.replace_extension(L".cpp")) && !wants(source)) {
            wanted.push_back(source);
        }
    }
    // Units first, as they bring their forms and headers.
    std::ranges::stable_partition(wanted, [](const fs::path& file) {
        const std::wstring type = ItemType(file);
        return type == L"CppCompile" || type == L"DelphiCompile";
    });

    for (const fs::path& path : wanted) {
        const fs::path file = path.lexically_normal();
        const xml::Node root = ParseForEditing(result);
        const xml::Node* items = nullptr;
        std::wstring mainSource;
        int buildOrder = -1;
        bool present = false;
        for (const xml::Node& group : root.children) {
            if (group.name == L"PropertyGroup" && mainSource.empty()) {
                mainSource = group.ChildText(L"MainSource");
            }
            if (group.name != L"ItemGroup") {
                continue;
            }
            if (!items) {
                items = &group;
            }
            for (const xml::Node& node : group.children) {
                if (node.name == L"BuildConfiguration") {
                    continue;
                }
                const std::wstring_view include = node.Attribute(L"Include");
                const std::wstring_view header = node.ChildText(L"DependentOn");
                present = present ||
                          SamePath(FullPath(directory, include == L"$(MainSource)" ? mainSource : include), file) ||
                          (!header.empty() && SamePath(FullPath(directory, header), file)) ||
                          (node.name == L"PackageImport" && EqualNoCase(include, file.filename().native()));
                if (const std::wstring order(node.ChildText(L"BuildOrder")); !order.empty()) {
                    buildOrder = std::max(buildOrder, static_cast<int>(std::wcstol(order.c_str(), nullptr, 10)));
                }
            }
        }
        if (present) {
            continue;
        }
        if (!items) {
            throw xml::Error(L"The project has no list of files.");
        }

        const std::wstring type = ItemType(file);
        const std::wstring include = type == L"PackageImport" ? file.filename().wstring()
                                                              : RelativePath(file, directory);
        xml::NewElement item{type, {{L"Include", include}}};
        if (!folder.empty() && type != L"FormResources" && type != L"PackageImport") {
            item.children.push_back({L"VirtualFolder", {}, folder});
        }
        const auto sibling = [](fs::path of, const wchar_t* extension) { return of.replace_extension(extension); };
        std::vector<xml::NewElement> forms;
        if (type == L"CppCompile" || type == L"DelphiCompile") {
            for (const wchar_t* extension : {L".dfm", L".fmx"}) {
                const fs::path formFile = sibling(file, extension);
                if (!exists(formFile)) {
                    continue;
                }
                const unit::Form form = unit::ReadForm(content(formFile));
                if (!form.name.empty()) {
                    item.children.push_back({L"Form", {}, FromUtf8(form.name)});
                }
                item.children.push_back({L"FormType", {}, extension + 1});
                if (const std::string base = unit::DesignClass(content(sibling(file, L".h")), form.className); !base.empty()) {
                    item.children.push_back({L"DesignClass", {}, FromUtf8(base)});
                }
                const bool listed = std::ranges::any_of(items->children, [&](const xml::Node& node) {
                    return node.name == L"FormResources" &&
                           SamePath(FullPath(directory, node.Attribute(L"Include")), formFile);
                });
                if (!listed) {
                    forms.push_back({L"FormResources", {{L"Include", sibling(include, extension).wstring()}}});
                }
                break;
            }
            if (type == L"CppCompile" && exists(sibling(file, L".h"))) {
                item.children.push_back({L"DependentOn", {}, sibling(include, L".h").wstring()});
            }
        } else if (type == L"ResourceCompile") {
            item.children.push_back({L"Form", {}, sibling(include, L".res").wstring()});
        }
        if (type != L"FormResources" && (type != L"None" || EqualNoCase(file.extension().native(), L".h"))) {
            item.children.push_back({L"BuildOrder", {}, std::to_wstring(buildOrder + 1)});
        }

        std::vector<xml::Change> changes{InsertItem(result, *items, item)};
        for (const xml::NewElement& form : forms) {
            changes.push_back(InsertItem(result, *items, form));
        }
        result = ApplyChecked(result, std::move(changes));
    }
    return result;
}

std::string AddFolder(std::string_view text, const std::wstring& parent, const std::wstring& id,
                      const std::wstring& name)
{
    const xml::Node root = ParseForEditing(text);
    const xml::Node* personality = FindPersonality(root);
    if (!personality) {
        throw xml::Error(L"The project has no section for C++Builder, which holds the virtual folders.");
    }
    const xml::NewElement folder{L"VFOLDER", {{L"ID", id}, {L"name", name}}};
    const xml::Node* above = parent.empty() ? personality->Child(L"VFOLDERS") : &FolderNode(root, parent);
    if (!above) {
        const xml::NewElement folders{L"VFOLDERS", {}, {}, {folder}};
        const xml::Node* packages = personality->Child(L"Excluded_Packages");
        return ApplyChecked(text, {packages ? xml::InsertAfter(text, *packages, folders)
                                            : xml::Append(text, *personality, folders)});
    }
    for (const xml::Node& other : above->children) {
        if (LessNoCase(name, std::wstring(other.Attribute(L"name")))) {
            return ApplyChecked(text, {xml::InsertBefore(text, other, folder)});
        }
    }
    return ApplyChecked(text, {xml::Append(text, *above, folder)});
}

std::string RenameFolder(std::string_view text, const std::wstring& id, const std::wstring& name)
{
    const xml::Node root = ParseForEditing(text);
    return ApplyChecked(text, {xml::SetAttribute(text, FolderNode(root, id), L"name", name)});
}

std::string RemoveFolder(std::string_view text, const std::wstring& id)
{
    const xml::Node root = ParseForEditing(text);
    const xml::Node& folder = FolderNode(root, id);
    const xml::Node& folders = *FindPersonality(root)->Child(L"VFOLDERS");
    std::wstring above;
    const xml::Node* parent = nullptr;
    for (const xml::Node* node = &folders; node != &folder;) {
        parent = node;
        above = node->Attribute(L"ID"); // none for the top
        node = &*std::ranges::find_if(node->children, [&folder](const xml::Node& child) {
            return child.extent.begin <= folder.extent.begin && folder.extent.end <= child.extent.end;
        });
    }
    std::vector<xml::Change> changes{parent->children.size() == 1 ? xml::SetText(text, *parent, {}) // <VFOLDERS/>
                                                                  : xml::Remove(text, folder)};
    for (const xml::Node& items : root.children) {
        for (const xml::Node& item : items.children) {
            const std::wstring_view own = item.ChildText(L"VirtualFolder");
            if (items.name == L"ItemGroup" && !own.empty() &&
                (EqualNoCase(own, id) || FindFolderIn(folder, own))) {
                SetFolder(changes, text, item, above);
            }
        }
    }
    return ApplyChecked(text, std::move(changes));
}

std::string MoveToFolder(std::string_view text, const std::vector<size_t>& positions, const std::wstring& id)
{
    const xml::Node root = ParseForEditing(text);
    if (!id.empty()) {
        FolderNode(root, id); // throws if it is gone
    }
    std::vector<xml::Change> changes;
    for (const size_t position : std::set<size_t>(positions.begin(), positions.end())) {
        SetFolder(changes, text, NodeAt(root, position), id);
    }
    return ApplyChecked(text, std::move(changes));
}

std::string CloneUnit(std::string_view text, const std::vector<size_t>& positions, const std::wstring& unit,
                      const std::wstring& newUnit, const std::wstring& newForm)
{
    const xml::Node root = ParseForEditing(text);
    int buildOrder = -1;
    for (const xml::Node& group : root.children) {
        for (const xml::Node& node : group.children) {
            if (const std::wstring order(node.ChildText(L"BuildOrder")); group.name == L"ItemGroup" && !order.empty()) {
                buildOrder = std::max(buildOrder, static_cast<int>(std::wcstol(order.c_str(), nullptr, 10)));
            }
        }
    }
    const auto renamed = [&](std::wstring_view include) {
        const fs::path path(include);
        const size_t length = path.filename().native().size();
        return EqualNoCase(path.stem().native(), unit)
                   ? std::wstring(include.substr(0, include.size() - length)) + newUnit + path.extension().wstring()
                   : std::wstring(include);
    };
    std::vector<xml::Change> changes;
    for (const size_t position : std::set<size_t>(positions.begin(), positions.end())) {
        const xml::Node& node = NodeAt(root, position);
        const auto items = std::ranges::find_if(root.children, [position](const xml::Node& group) {
            return group.extent.begin < position && position < group.extent.end;
        });
        const auto copy = [&](const auto& self, const xml::Node& from) -> xml::NewElement {
            xml::NewElement element{from.name, from.attributes, from.text};
            for (const xml::Node& child : from.children) {
                element.children.push_back(self(self, child));
            }
            return element;
        };
        xml::NewElement item = copy(copy, node);
        for (auto& [name, value] : item.attributes) {
            if (name == L"Include") {
                value = renamed(value);
            }
        }
        if (item.attributes.empty() || item.attributes.front().second == node.attributes.front().second) {
            continue; // a file of another name, which both units share
        }
        for (xml::NewElement& child : item.children) {
            if (child.name == L"DependentOn") {
                child.text = renamed(child.text);
            } else if (child.name == L"Form" && !newForm.empty()) {
                child.text = newForm;
            } else if (child.name == L"BuildOrder") {
                child.text = std::to_wstring(++buildOrder);
            }
        }
        changes.push_back(InsertItem(text, *items, item));
    }
    return ApplyChecked(text, std::move(changes));
}

std::string RenameForm(std::string_view text, const std::vector<size_t>& positions, const std::wstring& form,
                       const std::wstring& newForm)
{
    const xml::Node root = ParseForEditing(text);
    std::vector<xml::Change> changes;
    for (const size_t position : std::set<size_t>(positions.begin(), positions.end())) {
        const xml::Node& node = NodeAt(root, position);
        const xml::Node* name = node.name == L"ResourceCompile" ? nullptr : node.Child(L"Form"); // there it is a file
        if (name && EqualNoCase(node.ChildText(L"Form"), form)) {
            changes.push_back(xml::SetText(text, *name, newForm));
        }
    }
    return changes.empty() ? std::string(text) : ApplyChecked(text, std::move(changes));
}

std::string AddProjects(std::string_view text, const fs::path& group, const std::vector<fs::path>& projects)
{
    std::string result(text);
    for (const fs::path& project : projects) {
        result = AddProject(result, group.parent_path(), project.lexically_normal());
    }
    return result;
}

std::string RemoveProject(std::string_view text, const fs::path& group, const fs::path& project)
{
    const fs::path directory = group.parent_path();
    const xml::Node root = ParseForEditing(text);
    std::vector<xml::Change> changes;

    const auto isProject = [&](std::wstring_view path) {
        return SamePath(FullPath(directory, path), project.lexically_normal());
    };
    for (const xml::Node* node : ProjectNodes(root)) {
        if (isProject(node->Attribute(L"Include"))) {
            changes.push_back(xml::Remove(text, *node));
            continue;
        }
        if (const xml::Node* dependencies = node->Child(L"Dependencies")) {
            std::vector<std::wstring> paths = Split(dependencies->text);
            if (std::erase_if(paths, isProject) > 0) {
                changes.push_back(xml::SetText(text, *dependencies, Join(paths)));
            }
        }
    }
    if (changes.empty()) {
        throw xml::Error(L"The group does not contain the project.");
    }

    std::vector<std::wstring> names;
    std::vector<const xml::Node*> others;
    for (const xml::Node& target : root.children) {
        if (target.name != L"Target") {
            continue;
        }
        const xml::Node* msBuild = target.Child(L"MSBuild");
        if (msBuild && isProject(msBuild->Attribute(L"Projects"))) {
            names.emplace_back(target.Attribute(L"Name"));
            changes.push_back(xml::Remove(text, target));
        } else {
            others.push_back(&target);
        }
    }
    const auto isRemoved = [&names](const std::wstring& name) {
        return std::ranges::any_of(names, [&name](const std::wstring& other) { return EqualNoCase(other, name); });
    };
    for (const xml::Node* target : others) {
        std::vector<std::wstring> needed = Split(target->Attribute(L"DependsOnTargets"));
        if (std::erase_if(needed, isRemoved) > 0) {
            changes.push_back(needed.empty() ? xml::RemoveAttribute(text, *target, L"DependsOnTargets")
                                             : xml::SetAttribute(text, *target, L"DependsOnTargets", Join(needed)));
        }
        for (const xml::Node& call : target->children) {
            std::vector<std::wstring> called = Split(call.Attribute(L"Targets"));
            if (call.name == L"CallTarget" && std::erase_if(called, isRemoved) > 0) {
                changes.push_back(xml::SetAttribute(text, call, L"Targets", Join(called)));
            }
        }
    }
    return ApplyChecked(text, std::move(changes));
}

std::string AddDependencies(std::string_view text, const fs::path& group, const fs::path& project,
                            const std::vector<fs::path>& others)
{
    const xml::Node root = ParseForEditing(text);
    const std::vector<const xml::Node*> nodes = ProjectNodes(root);
    const auto find = [&](const fs::path& path) -> const xml::Node* {
        const auto it = std::ranges::find_if(nodes, [&](const xml::Node* node) {
            return SamePath(FullPath(group.parent_path(), node->Attribute(L"Include")), path.lexically_normal());
        });
        return it != nodes.end() ? *it : nullptr;
    };
    const auto dependenciesOf = [&](const xml::Node& node) {
        std::vector<const xml::Node*> result;
        for (const std::wstring& path : Split(node.ChildText(L"Dependencies"))) {
            if (const xml::Node* other = find(FullPath(group.parent_path(), path))) {
                result.push_back(other);
            }
        }
        return result;
    };
    const xml::Node* self = find(project);
    if (!self) {
        return std::string(text);
    }
    std::vector<std::wstring> paths = Split(self->ChildText(L"Dependencies"));
    const std::vector<const xml::Node*> present = dependenciesOf(*self);
    std::vector<const xml::Node*> direct;
    std::vector<const xml::Node*> needed; // with all that these need
    for (const fs::path& path : others) {
        const xml::Node* other = find(path);
        if (!other || std::ranges::find(direct, other) != direct.end()) {
            continue;
        }
        direct.push_back(other);
        if (std::ranges::find(needed, other) == needed.end()) {
            needed.push_back(other);
        }
        for (size_t i = 0; i < needed.size(); ++i) {
            if (needed[i] == self) {
                throw xml::Error(path.filename().wstring() + L" depends on " + project.filename().wstring() +
                                 L" already, so it cannot be built before it.");
            }
            for (const xml::Node* next : dependenciesOf(*needed[i])) {
                if (std::ranges::find(needed, next) == needed.end()) {
                    needed.push_back(next);
                }
            }
        }
        if (std::ranges::find(present, other) == present.end()) {
            paths.emplace_back(other->Attribute(L"Include"));
        }
    }
    if (direct.empty()) {
        return std::string(text);
    }
    std::vector<xml::Change> changes;
    if (paths.size() > Split(self->ChildText(L"Dependencies")).size()) {
        const xml::Node* list = self->Child(L"Dependencies");
        changes.push_back(list ? xml::SetText(text, *list, Join(paths))
                               : xml::Append(text, *self, {L"Dependencies", {}, Join(paths)}));
    }

    // The targets of a single project go by names. Those for "Clean" need no order.
    const auto targetOf = [&](const xml::Node* item, std::wstring_view kind) -> const xml::Node* {
        for (const xml::Node& target : root.children) {
            const xml::Node* msBuild = target.name == L"Target" ? target.Child(L"MSBuild") : nullptr;
            if (msBuild && msBuild->Attribute(L"Targets") == kind &&
                find(FullPath(group.parent_path(), msBuild->Attribute(L"Projects"))) == item) {
                return &target;
            }
        }
        return nullptr;
    };
    for (const wchar_t* kind : {L"", L"Make"}) {
        const xml::Node* target = targetOf(self, kind);
        if (!target) {
            continue;
        }
        std::vector<std::wstring> names = Split(target->Attribute(L"DependsOnTargets"));
        const size_t count = names.size();
        for (const xml::Node* other : direct) {
            const xml::Node* first = targetOf(other, kind);
            const std::wstring name(first ? first->Attribute(L"Name") : std::wstring_view());
            if (!name.empty() && std::ranges::none_of(names, [&name](const std::wstring& known) {
                    return EqualNoCase(known, name);
                })) {
                names.push_back(name);
            }
        }
        if (names.size() > count) {
            changes.push_back(xml::SetAttribute(text, *target, L"DependsOnTargets", Join(names)));
        }
    }
    const std::string result = ApplyChecked(text, std::move(changes));

    std::vector<fs::path> order;
    const auto add = [&](const xml::Node* node) { order.push_back(FullPath(group.parent_path(), node->Attribute(L"Include"))); };
    const auto place = std::ranges::find(nodes, self);
    std::for_each(nodes.begin(), place, add);
    std::for_each(place, nodes.end(), [&](const xml::Node* node) { // those that are needed keep their order
        if (std::ranges::find(needed, node) != needed.end()) {
            add(node);
        }
    });
    std::for_each(place, nodes.end(), [&](const xml::Node* node) {
        if (std::ranges::find(needed, node) == needed.end()) {
            add(node);
        }
    });
    return OrderProjects(result, group, order);
}

std::string OrderProjects(std::string_view text, const fs::path& group, const std::vector<fs::path>& order)
{
    const fs::path directory = group.parent_path();
    const xml::Node root = ParseForEditing(text);
    const auto rankOf = [&](std::wstring_view include) -> std::optional<size_t> {
        const fs::path path = FullPath(directory, include);
        const auto it = std::ranges::find_if(order, [&path](const fs::path& project) { return SamePath(project, path); });
        return it != order.end() ? std::optional(static_cast<size_t>(it - order.begin())) : std::nullopt;
    };

    std::vector<xml::Change> changes;
    std::vector<RankedNode> projects;
    for (const xml::Node* node : ProjectNodes(root)) {
        if (const auto rank = rankOf(node->Attribute(L"Include"))) {
            projects.emplace_back(*rank, node);
        }
    }
    Reorder(changes, text, projects);

    // A project has a target for each of "Build", "Clean" and "Make". They change places only among their kind, so that
    // it does not matter whether the file lists them by project or by kind.
    std::map<std::wstring, std::vector<RankedNode>> targets;
    std::vector<std::pair<std::wstring, size_t>> names;
    for (const xml::Node& target : root.children) {
        const xml::Node* msBuild = target.name == L"Target" ? target.Child(L"MSBuild") : nullptr;
        if (const auto rank = msBuild ? rankOf(msBuild->Attribute(L"Projects")) : std::nullopt) {
            targets[std::wstring(msBuild->Attribute(L"Targets"))].emplace_back(*rank, &target);
            names.emplace_back(target.Attribute(L"Name"), *rank);
        }
    }
    for (const auto& [kind, nodes] : targets) {
        Reorder(changes, text, nodes);
    }

    for (const auto& all : kAllTargets) {
        const xml::Node* target = FindTarget(root, all.name);
        if (!target) {
            continue;
        }
        for (const xml::Node& call : target->children) {
            if (call.name != L"CallTarget") {
                continue;
            }
            std::vector<std::wstring> called = Split(call.Attribute(L"Targets"));
            std::vector<size_t> places;
            std::vector<std::pair<size_t, std::wstring>> sorted;
            for (size_t i = 0; i < called.size(); ++i) {
                const auto it = std::ranges::find_if(
                    names, [&](const auto& name) { return EqualNoCase(name.first, called[i]); });
                if (it != names.end()) {
                    places.push_back(i);
                    sorted.emplace_back(it->second, called[i]);
                }
            }
            std::ranges::stable_sort(sorted, {}, &std::pair<size_t, std::wstring>::first);
            bool changed = false;
            for (size_t i = 0; i < places.size(); ++i) {
                changed = changed || called[places[i]] != sorted[i].second;
                called[places[i]] = sorted[i].second;
            }
            if (changed) {
                changes.push_back(xml::SetAttribute(text, call, L"Targets", Join(called)));
            }
        }
    }
    return ApplyChecked(text, std::move(changes));
}

std::string SetActiveProject(std::string_view text, const fs::path& project)
{
    constexpr std::string_view empty = "\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n"
                                       "<BorlandProject>\r\n"
                                       "  <Transactions/>\r\n"
                                       "  <Default.Personality>\r\n"
                                       "    <Projects/>\r\n"
                                       "  </Default.Personality>\r\n"
                                       "</BorlandProject>\r\n";
    if (text.empty()) {
        text = empty;
    }
    const xml::Node root = ParseForEditing(text);
    if (root.name != L"BorlandProject") {
        throw xml::Error(L"The file is not one of C++Builder for a project group.");
    }
    const std::wstring& path = project.native();
    const xml::NewElement projects{L"Projects", {{L"ActiveProject", path}}};
    const xml::Node* personality = root.Child(L"Default.Personality");
    if (!personality) {
        return ApplyChecked(text, {xml::Append(text, root, {L"Default.Personality", {}, {}, {projects}})});
    }
    const xml::Node* present = personality->Child(L"Projects");
    return ApplyChecked(text, {present ? xml::SetAttribute(text, *present, L"ActiveProject", path)
                                       : xml::Append(text, *personality, projects)});
}

std::wstring RelativePath(const fs::path& file, const fs::path& directory)
{
    const fs::path relative = file.lexically_normal().lexically_relative(directory.lexically_normal());
    if (!relative.empty()) {
        return relative.wstring();
    }
    // lexically_relative() compares exactly, so another drive letter case would look like another drive.
    std::error_code error;
    const fs::path resolved = fs::relative(file, directory, error);
    return error || resolved.empty() ? file.wstring() : resolved.wstring();
}

} // namespace ProjectEdit
