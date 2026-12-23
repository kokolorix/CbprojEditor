#include "Json.h"

#include <algorithm>
#include <format>

namespace json {

std::wstring Quote(std::wstring_view text)
{
    std::wstring result = L"\"";
    for (const wchar_t c : text) {
        switch (c) {
        case L'"':  result += L"\\\""; break;
        case L'\\': result += L"\\\\"; break;
        case L'\n': result += L"\\n"; break;
        case L'\r': result += L"\\r"; break;
        case L'\t': result += L"\\t"; break;
        default:
            if (c < 0x20) {
                result += std::format(L"\\u{:04x}", static_cast<unsigned>(c));
            } else {
                result += c;
            }
        }
    }
    return result + L'"';
}

void ObjectWriter::Begin(std::wstring_view name)
{
    text_ += first_ ? L"{\r\n" : L",\r\n";
    first_ = false;
    text_ += L"  " + Quote(name) + L": {";
    members_.clear();
}

void ObjectWriter::Add(std::wstring_view name, std::wstring_view value)
{
    const auto it = std::ranges::find(members_, name, &std::pair<std::wstring, std::wstring>::first);
    if (it != members_.end()) {
        it->second = value;
    } else {
        members_.emplace_back(name, value);
    }
}

void ObjectWriter::End()
{
    const wchar_t* separator = L"\r\n";
    for (const auto& [name, value] : members_) {
        text_ += separator + (L"    " + Quote(name)) + L": " + Quote(value);
        separator = L",\r\n";
    }
    text_ += members_.empty() ? L"}" : L"\r\n  }";
}

std::wstring ObjectWriter::Finish()
{
    text_ += first_ ? L"{}\r\n" : L"\r\n}\r\n";
    return std::move(text_);
}

} // namespace json
