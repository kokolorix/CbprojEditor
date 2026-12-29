#include "StartHistory.h"

#include <algorithm>
#include <functional>
#include <iterator>
#include <optional>
#include <system_error>

#include "TextFile.h"
#include "Xml.h"

namespace {

constexpr wchar_t kRoot[] = L"CbprojEditor";

/// Throws xml::Error.
xml::Node Read(const std::filesystem::path& file)
{
    std::error_code error;
    if (!std::filesystem::exists(file, error)) {
        xml::Node root;
        root.name = kRoot;
        return root;
    }
    xml::Node root = xml::Load(file, xml::Space::Keep); // parameters can begin with a space
    if (root.name != kRoot) {
        throw xml::Error(L"The file is not one of CbprojEditor.");
    }
    return root;
}

xml::Node* FindProject(xml::Node& root, const std::filesystem::path& project)
{
    const auto found = std::ranges::find_if(root.children, [&project](const xml::Node& node) {
        return node.name == L"Project" && EqualNoCase(node.Attribute(L"Path"), project.native());
    });
    return found == root.children.end() ? nullptr : &*found;
}

StartValues ReadStart(const xml::Node& node)
{
    StartValues start;
    for (const xml::Node& variable : node.children) {
        if (variable.name == L"Variable") {
            start.variables.emplace_back(variable.Attribute(L"Name"), variable.text);
        }
    }
    return start;
}

xml::Node MakeStart(const StartValues& start)
{
    xml::Node node;
    node.name = L"Start";
    for (const auto& [name, value] : start.variables) {
        xml::Node variable;
        variable.name       = L"Variable";
        variable.attributes = {{L"Name", name}};
        std::ranges::copy_if(value, std::back_inserter(variable.text), // without what XML does not have
                             [](wchar_t c) { return c >= L' ' || c == L'\t'; });
        node.children.push_back(std::move(variable));
    }
    return node;
}

std::wstring Change(const std::filesystem::path& file, const std::function<void(xml::Node&)>& change)
{
    try {
        xml::Node root = Read(file);
        change(root);
        std::erase_if(root.children, [](const xml::Node& project) { return project.children.empty(); });
        std::error_code error;
        std::filesystem::create_directories(file.parent_path(), error);
        return WriteFileBytes(file, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n" + xml::Write(root));
    } catch (const xml::Error& error) {
        return error.Message();
    }
}

bool Contains(const std::vector<StartValues>& starts, const StartValues& start)
{
    return std::ranges::find(starts, start) != starts.end();
}

/// The present values with those of an entry instead, which can lack a variable that the project did not refer to then.
/// Nothing if they have no variable in common.
std::optional<StartValues> Over(StartValues present, const StartValues& stored)
{
    bool known = false;
    for (auto& [name, value] : present.variables) {
        if (const std::wstring* own = stored.Find(name)) {
            value = *own;
            known = true;
        }
    }
    return known ? std::optional(std::move(present)) : std::nullopt;
}

} // namespace

bool StartValues::Empty() const
{
    return std::ranges::all_of(variables, [](const auto& variable) { return variable.second.empty(); });
}

const std::wstring* StartValues::Find(const std::wstring& name) const
{
    const auto found = std::ranges::find_if(variables, [&name](const auto& variable) { return EqualNoCase(variable.first, name); });
    return found == variables.end() ? nullptr : &found->second;
}

StartValues ReadStartValues(const StartOptions& start, const studio::Variables& variables)
{
    StartValues values;
    for (const StartOption* option : {&start.host, &start.parameters, &start.folder}) {
        if (!option->variable.empty() && !values.Find(option->variable)) {
            const auto present = variables.find(option->variable);
            values.variables.emplace_back(option->variable, present == variables.end() ? std::wstring() : present->second);
        }
    }
    return values;
}

std::vector<StartValues> LoadStarts(const std::filesystem::path& file, const std::filesystem::path& project,
                                    const StartValues& present)
{
    std::vector<StartValues> starts;
    try {
        xml::Node root = Read(file);
        if (const xml::Node* node = FindProject(root, project)) {
            for (const xml::Node& child : node->children) {
                if (std::optional<StartValues> start = Over(present, ReadStart(child));
                    start && !start->Empty() && !Contains(starts, *start)) {
                    starts.push_back(std::move(*start));
                }
            }
        }
    } catch (const xml::Error&) { // a change will tell
    }
    return starts;
}

std::wstring AddStarts(const std::filesystem::path& file, const std::vector<StartChange>& changes)
{
    return Change(file, [&changes](xml::Node& root) {
        for (const StartChange& change : changes) {
            xml::Node* project = FindProject(root, change.project);
            if (!project) {
                xml::Node node;
                node.name       = L"Project";
                node.attributes = {{L"Path", change.project.wstring()}};
                root.children.push_back(std::move(node));
                project = &root.children.back();
            }
            std::vector<StartValues> starts;
            std::ranges::transform(project->children, std::back_inserter(starts), ReadStart);
            if (!change.before.Empty() && !Contains(starts, change.before)) {
                starts.insert(starts.begin(), change.before);
            }
            if (!change.now.Empty()) {
                std::erase(starts, change.now);
                starts.insert(starts.begin(), change.now);
            }
            starts.resize(std::min(starts.size(), kMaxStarts));
            project->text.clear();
            project->children.clear();
            std::ranges::transform(starts, std::back_inserter(project->children), MakeStart);
        }
    });
}

std::wstring RemoveStarts(const std::filesystem::path& file, const std::filesystem::path& project,
                          const StartValues& present, const std::vector<StartValues>& starts)
{
    return Change(file, [&](xml::Node& root) {
        if (xml::Node* node = FindProject(root, project)) {
            std::erase_if(node->children, [&](const xml::Node& child) {
                const std::optional<StartValues> start = Over(present, ReadStart(child));
                return start && Contains(starts, *start);
            });
        }
    });
}
