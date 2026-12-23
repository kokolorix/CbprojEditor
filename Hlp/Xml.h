#pragma once

#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/// A small read-only XML tree. Namespaces, comments and processing instructions are dropped.
namespace xml {

struct Node {
    std::wstring name;
    std::wstring text; ///< Text directly in this element, trimmed.
    std::vector<std::pair<std::wstring, std::wstring>> attributes;
    std::vector<Node> children;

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

/// Reads the file and returns its root element. Throws Error.
Node Load(const std::filesystem::path& file);

} // namespace xml
