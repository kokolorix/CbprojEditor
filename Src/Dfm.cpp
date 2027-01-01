#include "Dfm.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <utility>

#include "Project.h"
#include "TextFile.h"

namespace dfm {
namespace {

constexpr int kMaxDepth = 200; // a form is never nested that deeply; the parser is recursive

bool IsDigit(char c)
{
    return c >= '0' && c <= '9';
}

bool IsHexDigit(char c)
{
    return IsDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool IsNameStart(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || static_cast<unsigned char>(c) >= 0x80;
}

/// The grammar is that of ObjectTextToBinary in the RTL.
class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) { Next(); }

    std::unique_ptr<Object> ParseForm()
    {
        if (!AtObject()) {
            Fail(L"A form begins with \"object\" or \"inherited\"");
        }
        std::unique_ptr<Object> root = ParseObject(0);
        if (type_ != Type::End) {
            Fail(L"There is more text after the end of the form");
        }
        return root;
    }

private:
    enum class Type { End, Name, String, Integer, Float, Binary, Symbol };

    [[noreturn]] void Fail(const std::wstring& message) const { FailAt(message, token_.begin); }
    [[noreturn]] void FailAt(const std::wstring& message, size_t at) const
    {
        throw Error(message, static_cast<size_t>(std::ranges::count(text_.substr(0, at), '\n')));
    }

    char At(size_t position) const { return position < text_.size() ? text_[position] : '\0'; }

    void Next()
    {
        last_ = token_.end;
        size_t at = token_.end;
        while (at < text_.size() && static_cast<unsigned char>(text_[at]) <= ' ') {
            ++at;
        }
        token_ = {at, at};
        if (at == text_.size()) {
            type_ = Type::End;
            return;
        }
        const char c = text_[at];
        if (IsNameStart(c)) {
            type_ = Type::Name;
            while (IsNameStart(At(at)) || IsDigit(At(at)) || (At(at) == '.' && IsNameStart(At(at + 1)))) {
                ++at;
            }
        } else if (c == '\'' || c == '#') {
            type_ = Type::String;
            at = ReadString(at);
        } else if (c == '$' && IsHexDigit(At(at + 1))) {
            type_ = Type::Integer;
            ++at;
            while (IsHexDigit(At(at))) {
                ++at;
            }
        } else if (IsDigit(c) || ((c == '-' || c == '+') && IsDigit(At(at + 1)))) {
            at = ReadNumber(at);
        } else if (c == '{') {
            type_ = Type::Binary;
            for (++at; At(at) != '}'; ++at) {
                if (at >= text_.size() || !(IsHexDigit(text_[at]) || static_cast<unsigned char>(text_[at]) <= ' ')) {
                    FailAt(L"Binary data has only hexadecimal digits up to a \"}\"", std::min(at, text_.size()));
                }
            }
            ++at;
        } else {
            type_ = Type::Symbol;
            ++at;
        }
        token_.end = at;
    }

    /// Quoted parts and character codes without anything between them.
    size_t ReadString(size_t at)
    {
        string_.clear();
        std::string quoted;
        for (;;) {
            if (At(at) == '\'') {
                quoted.clear();
                for (++at;; ++at) {
                    if (at >= text_.size() || text_[at] == '\r' || text_[at] == '\n') {
                        FailAt(L"The closing quote of a text is missing", std::min(at, text_.size()));
                    }
                    if (text_[at] == '\'') {
                        if (At(at + 1) != '\'') {
                            break;
                        }
                        ++at;
                    }
                    quoted += text_[at];
                }
                ++at;
                string_ += FromUtf8(quoted);
            } else if (At(at) == '#') {
                ++at;
                const bool hex = At(at) == '$';
                at += hex;
                unsigned code = 0;
                const auto result = std::from_chars(text_.data() + at, text_.data() + text_.size(), code, hex ? 16 : 10);
                if (result.ec != std::errc() || code > 0xFFFF) {
                    FailAt(L"\"#\" needs the code of a character", at);
                }
                string_ += static_cast<wchar_t>(code);
                at = static_cast<size_t>(result.ptr - text_.data());
            } else {
                return at;
            }
        }
    }

    size_t ReadNumber(size_t at)
    {
        type_ = Type::Integer;
        ++at;
        while (IsDigit(At(at))) {
            ++at;
        }
        if (At(at) == '.' && IsDigit(At(at + 1))) {
            type_ = Type::Float;
            ++at;
            while (IsDigit(At(at))) {
                ++at;
            }
        }
        if ((At(at) == 'e' || At(at) == 'E') &&
            (IsDigit(At(at + 1)) || ((At(at + 1) == '-' || At(at + 1) == '+') && IsDigit(At(at + 2))))) {
            type_ = Type::Float;
            at += 2;
            while (IsDigit(At(at))) {
                ++at;
            }
        }
        // Single, currency and date have a letter behind the number.
        if (const char c = At(at); (c == 's' || c == 'S' || c == 'c' || c == 'C' || c == 'd' || c == 'D') &&
                                   !IsNameStart(At(at + 1)) && !IsDigit(At(at + 1))) {
            type_ = Type::Float;
            ++at;
        }
        return at;
    }

    std::string_view Token() const { return text_.substr(token_.begin, token_.end - token_.begin); }
    bool IsSymbol(char c) const { return type_ == Type::Symbol && text_[token_.begin] == c; }

    bool IsWord(std::string_view word) const
    {
        return type_ == Type::Name && std::ranges::equal(Token(), word, [](char a, char b) {
                   return (a >= 'A' && a <= 'Z' ? a + ('a' - 'A') : a) == b;
               });
    }

    bool AtObject() const { return IsWord("object") || IsWord("inherited") || IsWord("inline"); }

    void Expect(char symbol)
    {
        if (!IsSymbol(symbol)) {
            Fail(std::format(L"\"{}\" is missing", static_cast<wchar_t>(symbol)));
        }
        Next();
    }

    std::wstring ExpectName(const wchar_t* what)
    {
        if (type_ != Type::Name) {
            Fail(std::format(L"{} is missing", what));
        }
        std::wstring name = FromUtf8(Token());
        Next();
        return name;
    }

    void ReadIndex(Owner& owner)
    {
        if (!IsSymbol('[')) {
            return;
        }
        Next();
        if (type_ != Type::Integer) {
            Fail(L"The position in the brackets is missing");
        }
        owner.index = static_cast<int>(ReadInteger());
        Next();
        Expect(']');
    }

    long long ReadInteger() const
    {
        std::string_view digits = Token();
        const bool hex = digits.starts_with('$');
        if (hex || digits.starts_with('+')) {
            digits.remove_prefix(1);
        }
        long long number = 0;
        if (hex) {
            unsigned long long bits = 0;
            if (std::from_chars(digits.data(), digits.data() + digits.size(), bits, 16).ec != std::errc()) {
                Fail(L"The number is too large");
            }
            return static_cast<long long>(bits);
        }
        if (std::from_chars(digits.data(), digits.data() + digits.size(), number).ec != std::errc()) {
            Fail(L"The number is too large");
        }
        return number;
    }

    std::string ReadBinary() const
    {
        const auto digit = [](char c) { return IsDigit(c) ? c - '0' : (c | 0x20) - 'a' + 10; };
        std::string bytes;
        bytes.reserve((token_.end - token_.begin) / 2);
        int high = -1;
        for (const char c : Token()) {
            if (!IsHexDigit(c)) {
                continue;
            }
            if (high < 0) {
                high = digit(c);
            } else {
                bytes += static_cast<char>(high << 4 | digit(c));
                high = -1;
            }
        }
        return bytes;
    }

    std::unique_ptr<Object> ParseObject(int depth)
    {
        if (depth > kMaxDepth) {
            Fail(L"The components are nested too deeply");
        }
        auto object = std::make_unique<Object>();
        object->kind = IsWord("object")      ? Object::Kind::Object
                       : IsWord("inherited") ? Object::Kind::Inherited
                                             : Object::Kind::Inline;
        object->span.begin = token_.begin;
        Next();
        const Span first  = token_;
        object->className = ExpectName(L"The name of the component");
        object->nameSpan  = {first.begin, first.begin};
        object->classSpan = first;
        if (IsSymbol(':')) {
            Next();
            object->name      = std::exchange(object->className, {});
            object->nameSpan  = first;
            object->classSpan = token_;
            object->className = ExpectName(L"The class of the component");
        }
        ReadIndex(*object);
        object->headerEnd = last_;
        while (!IsWord("end") && !AtObject()) {
            object->properties.push_back(ParseProperty(depth));
        }
        while (AtObject()) {
            object->children.push_back(ParseObject(depth + 1));
        }
        if (!IsWord("end")) {
            Fail(L"\"end\" is missing, or a property stands after a component");
        }
        object->span.end = token_.end;
        Next();
        return object;
    }

    Property ParseProperty(int depth)
    {
        Property property;
        property.nameSpan = token_;
        property.name     = ExpectName(type_ == Type::End ? L"\"end\"" : L"The name of a property");
        Expect('=');
        property.value = ParseValue(depth);
        return property;
    }

    Value ParseValue(int depth)
    {
        if (depth > kMaxDepth) {
            Fail(L"The values are nested too deeply");
        }
        Value value;
        value.span = token_;
        switch (type_) {
        case Type::Name:
            value.kind = Value::Kind::Name;
            value.text = FromUtf8(Token());
            Next();
            break;
        case Type::Integer:
            value.kind   = Value::Kind::Integer;
            value.text   = FromUtf8(Token());
            value.number = ReadInteger();
            Next();
            break;
        case Type::Float:
            value.kind = Value::Kind::Float;
            value.text = FromUtf8(Token());
            Next();
            break;
        case Type::String:
            value.kind = Value::Kind::String;
            value.text = string_;
            Next();
            while (IsSymbol('+')) {
                Next();
                if (type_ != Type::String) {
                    Fail(L"After \"+\" the text has to go on");
                }
                value.text += string_;
                Next();
            }
            break;
        case Type::Binary:
            value.kind   = Value::Kind::Binary;
            value.binary = ReadBinary();
            Next();
            break;
        case Type::Symbol:
            if (IsSymbol('[')) {
                value.kind = Value::Kind::Set;
                Next();
                while (!IsSymbol(']')) {
                    Value& element = value.values.emplace_back();
                    element.span   = token_;
                    element.kind   = type_ == Type::Integer ? Value::Kind::Integer : Value::Kind::Name;
                    element.text   = FromUtf8(Token());
                    if (type_ != Type::Name && type_ != Type::Integer) {
                        Fail(L"\"]\" is missing");
                    }
                    Next();
                    if (!IsSymbol(']')) {
                        Expect(',');
                    }
                }
                Next();
                break;
            }
            if (IsSymbol('(')) {
                value.kind = Value::Kind::List;
                Next();
                while (!IsSymbol(')')) {
                    value.values.push_back(ParseValue(depth + 1));
                }
                Next();
                break;
            }
            if (IsSymbol('<')) {
                value.kind = Value::Kind::Collection;
                Next();
                while (!IsSymbol('>')) {
                    value.items.push_back(ParseItem(depth + 1));
                }
                Next();
                break;
            }
            [[fallthrough]];
        default:
            Fail(L"The value is missing or not complete");
        }
        value.span.end = last_;
        return value;
    }

    Item ParseItem(int depth)
    {
        Item item;
        item.span = token_;
        if (!IsWord("item")) {
            Fail(L"\"item\" or \">\" is missing");
        }
        Next();
        ReadIndex(item);
        item.headerEnd = last_;
        while (!IsWord("end")) {
            item.properties.push_back(ParseProperty(depth));
        }
        item.span.end = token_.end;
        Next();
        return item;
    }

    std::string_view text_;
    Type type_ = Type::End;
    Span token_;
    size_t last_ = 0; ///< Where the token before ends.
    std::wstring string_;
};

} // namespace

Error::Error(const std::wstring& message, size_t line)
    : xml::Error(std::format(L"Line {}: {}.", line + 1, message)), line_(line)
{
}

const Property* Owner::Find(std::wstring_view name) const
{
    const auto it = std::ranges::find_if(properties, [name](const Property& p) { return EqualNoCase(p.name, name); });
    return it != properties.end() ? &*it : nullptr;
}

std::unique_ptr<Object> Parse(std::string_view text)
{
    return Parser(text).ParseForm();
}

bool IsBinary(std::string_view bytes)
{
    using namespace std::string_view_literals;
    return bytes.starts_with("TPF0"sv) || bytes.starts_with("\xFF\x0A\x00"sv); // the latter as a resource
}

} // namespace dfm
