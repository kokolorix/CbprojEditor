#include "ToolFile.h"

#include <algorithm>
#include <iterator>
#include <string_view>
#include <system_error>

#include "Project.h"
#include "TextFile.h"
#include "Xml.h"

namespace {

constexpr wchar_t kRoot[] = L"CbprojEditor";

// By the values of Tool::Kind and Tool::Window.
constexpr const wchar_t* kKinds[]{L"program", L"powershell", L"cmd"};
constexpr const wchar_t* kWindows[]{L"normal", L"open", L"hidden"};

/// The position of the name, or the first one if it is unknown.
template <typename Value, size_t size>
Value FromName(const wchar_t* const (&names)[size], std::wstring_view name)
{
    const auto found = std::ranges::find_if(names, [name](const wchar_t* other) { return EqualNoCase(other, name); });
    return static_cast<Value>(found == std::end(names) ? 0 : found - std::begin(names));
}

/// With the line ends of the file, and without characters that XML does not have.
std::wstring FileText(const std::wstring& text)
{
    std::wstring result;
    for (const wchar_t c : text) {
        if (c == L'\n') {
            result += L"\r\n";
        } else if (c >= L' ' || c == L'\t') {
            result += c;
        }
    }
    return result;
}

xml::Node MakeNode(const wchar_t* name, const std::wstring& text)
{
    xml::Node node;
    node.name = name;
    node.text = FileText(text);
    return node;
}

xml::Node MakeTool(const Tool& tool)
{
    xml::Node node = MakeNode(L"Tool", {});
    node.attributes = {{L"Name", FileText(tool.name)},
                       {L"Kind", kKinds[static_cast<size_t>(tool.kind)]},
                       {L"Window", kWindows[static_cast<size_t>(tool.window)]},
                       {L"SaveFirst", tool.saveFirst ? L"true" : L"false"}};
    node.children = {MakeNode(L"Command", tool.command), MakeNode(L"Arguments", tool.arguments),
                     MakeNode(L"Folder", tool.folder)};
    if (!tool.icon.empty()) {
        node.children.push_back(MakeNode(L"Icon", tool.icon));
    }
    return node;
}

Tool ReadTool(const xml::Node& node)
{
    Tool tool;
    tool.name      = node.Attribute(L"Name");
    tool.kind      = FromName<Tool::Kind>(kKinds, node.Attribute(L"Kind"));
    tool.window    = FromName<Tool::Window>(kWindows, node.Attribute(L"Window"));
    tool.saveFirst = !EqualNoCase(node.Attribute(L"SaveFirst"), L"false");
    tool.command   = node.ChildText(L"Command");
    tool.arguments = node.ChildText(L"Arguments");
    tool.folder    = node.ChildText(L"Folder");
    tool.icon      = node.ChildText(L"Icon");
    return tool;
}

} // namespace

std::filesystem::path EditorFile(const std::filesystem::path& project)
{
    std::filesystem::path file = project;
    file += L".editor";
    return file;
}

ToolFile ReadToolFile(const std::filesystem::path& file)
{
    ToolFile content;
    std::error_code error;
    if (!std::filesystem::exists(file, error)) {
        return content;
    }
    const xml::Node root = xml::Load(file, xml::Space::Keep); // a script begins and ends as it was typed
    if (root.name != kRoot) {
        throw xml::Error(L"The file is not one of CbprojEditor.");
    }
    if (const xml::Node* active = root.Child(L"Active")) {
        content.configuration = active->Attribute(L"Config");
        content.platform      = active->Attribute(L"Platform");
    }
    if (const xml::Node* tools = root.Child(L"Tools")) {
        for (const xml::Node& node : tools->children) {
            if (node.name == L"Tool") {
                content.tools.push_back(ReadTool(node));
            }
        }
    }
    return content;
}

std::wstring ChangeToolFile(const std::filesystem::path& file, const std::function<void(ToolFile&)>& change)
{
    ToolFile content;
    try {
        content = ReadToolFile(file);
    } catch (const xml::Error& error) {
        return error.Message();
    }
    change(content);
    std::error_code error;
    if (content.Empty()) {
        std::filesystem::remove(file, error);
        return error ? L"The file cannot be deleted." : std::wstring();
    }
    xml::Node root = MakeNode(kRoot, {});
    if (!content.configuration.empty() || !content.platform.empty()) {
        xml::Node active = MakeNode(L"Active", {});
        for (const auto& [name, value] : {std::pair{L"Config", &content.configuration}, {L"Platform", &content.platform}}) {
            if (!value->empty()) {
                active.attributes.emplace_back(name, FileText(*value));
            }
        }
        root.children.push_back(std::move(active));
    }
    if (!content.tools.empty()) {
        xml::Node tools = MakeNode(L"Tools", {});
        std::ranges::transform(content.tools, std::back_inserter(tools.children), MakeTool);
        root.children.push_back(std::move(tools));
    }
    std::filesystem::create_directories(file.parent_path(), error);
    return WriteFileBytes(file, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n" + xml::Write(root));
}
