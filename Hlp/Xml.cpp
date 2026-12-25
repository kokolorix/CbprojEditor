#include "Xml.h"

#include <windows.h>
#include <objbase.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <xmllite.h>

#include <algorithm>
#include <format>

#include "TextFile.h"

#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "xmllite.lib")

using Microsoft::WRL::ComPtr;

namespace xml {
namespace {

std::wstring SystemMessage(HRESULT hr)
{
    wchar_t buffer[512]{};
    DWORD length = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                                  static_cast<DWORD>(hr), 0, buffer, ARRAYSIZE(buffer), nullptr);
    while (length > 0 && iswspace(buffer[length - 1])) {
        --length;
    }
    return length > 0 ? std::wstring(buffer, length)
                      : std::format(L"Error 0x{:08X}", static_cast<unsigned>(hr));
}

void Check(HRESULT hr)
{
    if (FAILED(hr)) {
        throw Error(SystemMessage(hr));
    }
}

void Trim(std::wstring& s)
{
    constexpr std::wstring_view space = L" \t\r\n";
    s.erase(s.find_last_not_of(space) + 1); // npos + 1 == 0 clears a blank string
    s.erase(0, s.find_first_not_of(space));
}

std::wstring LocalName(IXmlReader& reader)
{
    const wchar_t* name = nullptr;
    UINT length = 0;
    Check(reader.GetLocalName(&name, &length));
    return {name, length};
}

std::wstring Value(IXmlReader& reader)
{
    const wchar_t* value = nullptr;
    UINT length = 0;
    Check(reader.GetValue(&value, &length));
    return {value, length};
}

void ReadAttributes(IXmlReader& reader, Node& node)
{
    HRESULT hr = reader.MoveToFirstAttribute();
    for (; hr == S_OK; hr = reader.MoveToNextAttribute()) {
        node.attributes.emplace_back(LocalName(reader), Value(reader));
    }
    Check(hr);
    Check(reader.MoveToElement());
}

/// Positions are only of use in a text that one can write, which is UTF-8.
bool IsEditable(std::string_view bytes)
{
    if (!IsUtf8(bytes) || bytes.find('\0') != std::string_view::npos) {
        return false;
    }
    const std::string_view start = bytes.substr(bytes.starts_with("\xEF\xBB\xBF") ? 3 : 0);
    if (!start.starts_with("<?xml")) {
        return true;
    }
    const std::string_view declaration = start.substr(0, start.find("?>"));
    const size_t encoding = declaration.find("encoding");
    if (encoding == std::string_view::npos) {
        return true;
    }
    const size_t quote = declaration.find_first_of("\"'", encoding);
    return quote != std::string_view::npos && _strnicmp(declaration.data() + quote + 1, "utf-8", 5) == 0;
}

/// Finds the tags of the elements below the document. The reader has accepted the text already, so
/// the tags are there in the order of the nodes.
void Locate(std::string_view text, Node& document)
{
    struct Open {
        Node* node;
        size_t next = 0; // of its children
    };
    std::vector<Open> open{{&document}};
    const auto after = [text](std::string_view mark, size_t from) {
        const size_t found = text.find(mark, from);
        return found == std::string_view::npos ? text.size() : found + mark.size();
    };
    for (size_t at = text.find('<'); at < text.size(); at = text.find('<', at)) {
        const std::string_view rest = text.substr(at);
        if (rest.starts_with("<!--")) {
            at = after("-->", at + 4);
        } else if (rest.starts_with("<![CDATA[")) {
            at = after("]]>", at);
        } else if (rest.starts_with("<?")) {
            at = after("?>", at);
        } else if (rest.starts_with("</")) {
            if (open.size() < 2) {
                throw Error(L"The elements of the file could not be located.");
            }
            Extent& extent = open.back().node->extent;
            extent.contentEnd = at;
            extent.end = at = after(">", at);
            open.pop_back();
        } else {
            Open& parent = open.back();
            if (parent.next >= parent.node->children.size()) {
                throw Error(L"The elements of the file could not be located.");
            }
            Node& node = parent.node->children[parent.next++];
            size_t end = at;
            for (char quote = '\0'; end < text.size() && (quote || text[end] != '>'); ++end) {
                if (quote ? text[end] == quote : text[end] == '"' || text[end] == '\'') {
                    quote = quote ? '\0' : text[end];
                }
            }
            node.extent.begin   = at;
            node.extent.content = std::min(end + 1, text.size());
            if (text[end - 1] == '/') {
                node.extent.contentEnd = node.extent.end = node.extent.content;
            } else {
                open.push_back({&node});
            }
            at = node.extent.content;
        }
    }
}

} // namespace

std::wstring_view Node::Attribute(std::wstring_view attribute) const
{
    for (const auto& [key, value] : attributes) {
        if (key == attribute) {
            return value;
        }
    }
    return {};
}

const Node* Node::Child(std::wstring_view child) const
{
    for (const Node& node : children) {
        if (node.name == child) {
            return &node;
        }
    }
    return nullptr;
}

std::wstring_view Node::ChildText(std::wstring_view child) const
{
    const Node* node = Child(child);
    return node ? std::wstring_view(node->text) : std::wstring_view();
}

Node Parse(std::string_view bytes, Space space)
{
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(bytes.data()), static_cast<UINT>(bytes.size())));
    if (!stream) {
        throw Error(L"There is not enough memory.");
    }
    ComPtr<IXmlReader> reader;
    Check(CreateXmlReader(IID_PPV_ARGS(&reader), nullptr));
    Check(reader->SetInput(stream.Get()));

    Node document;
    // The open elements. A parent's vector does not grow while one of its children is open,
    // so the pointers stay valid.
    std::vector<Node*> open{&document};

    XmlNodeType type = XmlNodeType_None;
    HRESULT hr = reader->Read(&type);
    for (; hr == S_OK; hr = reader->Read(&type)) {
        switch (type) {
        case XmlNodeType_Element: {
            const bool empty = reader->IsEmptyElement() != FALSE;
            Node& node = open.back()->children.emplace_back();
            node.name = LocalName(*reader.Get());
            ReadAttributes(*reader.Get(), node);
            if (!empty) {
                open.push_back(&node);
            }
            break;
        }
        case XmlNodeType_EndElement:
            if (space == Space::Trim) {
                Trim(open.back()->text);
            }
            open.pop_back();
            break;
        case XmlNodeType_Text:
        case XmlNodeType_CDATA:
        case XmlNodeType_Whitespace:
            open.back()->text += Value(*reader.Get());
            break;
        default:
            break;
        }
    }
    if (FAILED(hr)) {
        UINT line = 0;
        reader->GetLineNumber(&line);
        throw Error(std::format(L"The file is not valid XML (line {}, error 0x{:08X}).", line,
                                static_cast<unsigned>(hr)));
    }
    if (document.children.empty()) {
        throw Error(L"The file is empty.");
    }
    if (IsEditable(bytes)) {
        Locate(bytes, document);
    }
    return std::move(document.children.front());
}

Node Load(const std::filesystem::path& file, Space space)
{
    std::string bytes;
    if (const std::wstring error = ReadFileBytes(file, bytes); !error.empty()) {
        throw Error(error);
    }
    return Parse(bytes, space);
}

std::wstring Escape(std::wstring_view text)
{
    std::wstring result;
    for (const wchar_t c : text) {
        switch (c) {
        case L'&': result += L"&amp;"; break;
        case L'<': result += L"&lt;"; break;
        case L'>': result += L"&gt;"; break;
        case L'"': result += L"&quot;"; break;
        case L'\'': result += L"&apos;"; break;
        default: result += c;
        }
    }
    return result;
}

std::string Write(const Node& root)
{
    std::wstring text;
    const auto write = [&text](const auto& self, const Node& node, size_t depth) -> void {
        const std::wstring indent(depth * 2, L' ');
        text += indent + L'<' + node.name;
        for (const auto& [name, value] : node.attributes) {
            text += L' ' + name + L"=\"" + Escape(value) + L'"';
        }
        if (!node.children.empty()) {
            text += L">\r\n";
            for (const Node& child : node.children) {
                self(self, child, depth + 1);
            }
            text += indent + L"</" + node.name + L">\r\n";
        } else if (node.text.empty()) {
            text += L" />\r\n";
        } else {
            text += L'>' + Escape(node.text) + L"</" + node.name + L">\r\n";
        }
    };
    write(write, root, 0);
    return ToUtf8(text);
}

bool SameContent(const Node& a, const Node& b)
{
    return a.name == b.name && a.text == b.text && a.attributes == b.attributes &&
           std::ranges::equal(a.children, b.children, SameContent);
}

} // namespace xml
