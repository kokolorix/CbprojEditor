#pragma once

#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/// A small XML tree. Namespaces, comments and processing instructions are dropped, but each element
/// knows its place in the file, so that XmlEdit.h can change the text and leave all else as it is.
namespace xml {

constexpr size_t kNoPosition = static_cast<size_t>(-1);

/// Where an element is, in bytes from the start of the file.
struct Extent {
    size_t begin = kNoPosition; ///< Of the start tag.
    size_t content = 0;         ///< After the start tag.
    size_t contentEnd = 0;      ///< Of the end tag; without one the same as the content.
    size_t end = 0;             ///< After the element.
};

struct Node {
    std::wstring name;
    std::wstring text; ///< Text directly in this element, trimmed.
    std::vector<std::pair<std::wstring, std::wstring>> attributes;
    std::vector<Node> children;
    Extent extent; ///< Without a position if the file is not UTF-8.

    /// The attribute's value, or an empty string.
    std::wstring_view Attribute(std::wstring_view attribute) const;
    /// The first child element of that name, or nullptr.
    const Node* Child(std::wstring_view child) const;
    /// The text of the first child element of that name, or an empty string.
    std::wstring_view ChildText(std::wstring_view child) const;
};

/// The file is missing, unreadable or not well-formed. what() is not meant for the user.
class Error : public std::runtime_error {
public:
    explicit Error(std::wstring message) : std::runtime_error("XML error"), message_(std::move(message)) {}
    const std::wstring& Message() const { return message_; }

private:
    std::wstring message_;
};

enum class Space {
    Trim, ///< None at the ends of a text.
    Keep  ///< A text is as in the file, also the indentation between elements.
};

/// Returns the root element. Throws Error.
Node Parse(std::string_view bytes, Space space = Space::Trim);
/// Likewise for a file.
Node Load(const std::filesystem::path& file, Space space = Space::Trim);

/// The text of a new file, in UTF-8 with CRLF and two spaces for each level. An element with children
/// loses its own text.
std::string Write(const Node& root);
/// Replaces the characters that have a meaning in XML, for a text or an attribute.
std::wstring Escape(std::wstring_view text);
/// Whether two trees are the same but for their places in the file.
bool SameContent(const Node& a, const Node& b);

} // namespace xml
