#include "Json.h"

#include <algorithm>
#include <cwchar>
#include <format>

namespace json {

namespace {

class Parser {
public:
    explicit Parser(std::wstring_view text) : text_(text) {}

    std::optional<Value> Run()
    {
        Value value;
        if (!Read(value, 0)) {
            return std::nullopt;
        }
        SkipSpace();
        return position_ == text_.size() ? std::optional(std::move(value)) : std::nullopt;
    }

private:
    static constexpr int kMaxDepth = 100; // so that no text can overflow the stack

    void SkipSpace() { position_ = std::min(text_.find_first_not_of(L" \t\r\n", position_), text_.size()); }

    bool Take(std::wstring_view token)
    {
        if (!text_.substr(position_).starts_with(token)) {
            return false;
        }
        position_ += token.size();
        return true;
    }

    bool Read(Value& value, int depth)
    {
        SkipSpace();
        if (position_ == text_.size() || depth > kMaxDepth) {
            return false;
        }
        if (Take(L"{")) {
            value.type = Value::Type::Object;
            return ReadMembers(value, L"}", depth);
        }
        if (Take(L"[")) {
            value.type = Value::Type::Array;
            return ReadMembers(value, L"]", depth);
        }
        if (text_[position_] == L'"') {
            value.type = Value::Type::String;
            return ReadString(value.text);
        }
        if (Take(L"null")) {
            return true;
        }
        if (const bool on = Take(L"true"); on || Take(L"false")) {
            value.type   = Value::Type::Boolean;
            value.number = on;
            return true;
        }
        return ReadNumber(value);
    }

    bool ReadMembers(Value& value, std::wstring_view end, int depth)
    {
        SkipSpace();
        if (Take(end)) {
            return true;
        }
        do {
            auto& [name, member] = value.members.emplace_back();
            if (value.type == Value::Type::Object) {
                SkipSpace();
                if (!ReadString(name)) {
                    return false;
                }
                SkipSpace();
                if (!Take(L":")) {
                    return false;
                }
            }
            if (!Read(member, depth + 1)) {
                return false;
            }
            SkipSpace();
        } while (Take(L","));
        return Take(end);
    }

    bool ReadNumber(Value& value)
    {
        const size_t end = std::min(text_.find_first_not_of(L"+-.0123456789eE", position_), text_.size());
        const std::wstring digits(text_.substr(position_, end - position_));
        wchar_t* stop = nullptr;
        value.type    = Value::Type::Number;
        value.number  = std::wcstod(digits.c_str(), &stop);
        position_     = end;
        return !digits.empty() && *stop == L'\0';
    }

    bool ReadString(std::wstring& result)
    {
        if (!Take(L"\"")) {
            return false;
        }
        while (position_ < text_.size()) {
            const wchar_t c = text_[position_++];
            if (c == L'"') {
                return true;
            }
            if (c != L'\\') {
                result += c;
            } else if (!ReadEscape(result)) {
                return false;
            }
        }
        return false;
    }

    bool ReadEscape(std::wstring& result)
    {
        if (position_ == text_.size()) {
            return false;
        }
        const wchar_t c = text_[position_++];
        if (c == L'u') {
            const std::wstring digits(text_.substr(position_, 4));
            if (digits.size() != 4 || digits.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos) {
                return false;
            }
            result += static_cast<wchar_t>(std::wcstoul(digits.c_str(), nullptr, 16));
            position_ += 4;
            return true;
        }
        constexpr std::wstring_view kNames  = L"\"\\/bfnrt";
        constexpr std::wstring_view kValues = L"\"\\/\b\f\n\r\t";
        const size_t index = kNames.find(c);
        if (index == std::wstring_view::npos) {
            return false;
        }
        result += kValues[index];
        return true;
    }

    std::wstring_view text_;
    size_t position_ = 0;
};

} // namespace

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

const Value* Value::Find(std::wstring_view name) const
{
    const auto it = std::ranges::find(members, name, &std::pair<std::wstring, Value>::first);
    return type == Type::Object && it != members.end() ? &it->second : nullptr;
}

std::wstring Value::Text(std::wstring_view name) const
{
    const Value* value = Find(name);
    return value ? value->text : std::wstring();
}

double Value::Number(std::wstring_view name) const
{
    const Value* value = Find(name);
    return value && value->type == Type::Number ? value->number : 0;
}

std::optional<Value> Parse(std::wstring_view text)
{
    return Parser(text).Run();
}

} // namespace json
