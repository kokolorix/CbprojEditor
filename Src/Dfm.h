#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Xml.h"

/// The text of a form file (.dfm) as a tree. Everything knows its place in the text, so that DfmEdit.h can
/// change single places and leave all else as it is.
namespace dfm {

/// In bytes of the UTF-8 text.
struct Span {
    size_t begin = 0;
    size_t end = 0;
};

/// The text is no form, or has an error at a place. An xml::Error, as all that reads and changes files here
/// deals with those.
class Error : public xml::Error {
public:
    Error(const std::wstring& message, size_t line);
    size_t Line() const { return line_; } ///< From 0.

private:
    size_t line_;
};

struct Item;

struct Value {
    enum class Kind {
        Integer,
        Float,
        String,     ///< Its parts are joined and its characters decoded.
        Name,       ///< Such as True, clBtnFace, nil, a component or a method.
        Set,        ///< [akLeft, akTop]
        List,       ///< ('a' 'b')
        Collection, ///< <item ... end>
        Binary,     ///< {FFD8...}
    };
    Kind kind = Kind::Name;
    Span span;
    std::wstring text;         ///< The string, otherwise as in the file; empty for the last three kinds.
    long long number = 0;      ///< Of an integer.
    std::vector<Value> values; ///< Of a set or a list.
    std::vector<Item> items;   ///< Of a collection.
    std::string binary;        ///< The bytes of binary data.
};

struct Property {
    std::wstring name; ///< With dots, such as "Font.Color".
    Span nameSpan;
    Value value;
};

/// What has properties: a component or an item of a collection.
struct Owner {
    std::vector<Property> properties;
    std::optional<int> index; ///< In brackets after the class, or after "item".
    Span span;                ///< From its first word to its "end".
    size_t headerEnd = 0;     ///< After the line that begins it.

    /// Names are not case-sensitive.
    const Property* Find(std::wstring_view name) const;
};

struct Item : Owner {};

struct Object : Owner {
    enum class Kind {
        Object,
        Inherited, ///< The ancestor of the form has it, too.
        Inline,    ///< A frame.
    };
    Kind kind = Kind::Object;
    std::wstring name; ///< May be empty.
    std::wstring className;
    Span nameSpan;
    Span classSpan;
    std::vector<std::unique_ptr<Object>> children;
};

/// Reads the text of a form. Throws Error.
std::unique_ptr<Object> Parse(std::string_view text);

/// Whether the bytes are a form in binary form, as old versions of C++Builder wrote it.
bool IsBinary(std::string_view bytes);

} // namespace dfm
