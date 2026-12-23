#include "Xml.h"

#include <windows.h>
#include <objbase.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <xmllite.h>

#include <format>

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

Node Load(const std::filesystem::path& file)
{
    ComPtr<IStream> stream;
    Check(SHCreateStreamOnFileEx(file.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL,
                                 FALSE, nullptr, &stream));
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
            Trim(open.back()->text);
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
    return std::move(document.children.front());
}

} // namespace xml
