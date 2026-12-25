#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Xml.h"

/// Changes the text of an XML file at single places. All other bytes stay as they are: the order, the
/// indentation, the line ends, comments, the way empty elements and entities are written.
namespace xml {

/// Replaces the bytes from begin to end.
struct Change {
    size_t begin = 0;
    size_t end = 0;
    std::string text;
};

/// A new element. It has either a text or children.
struct NewElement {
    std::wstring name;
    std::vector<std::pair<std::wstring, std::wstring>> attributes;
    std::wstring text;
    std::vector<NewElement> children;
    bool cdata = false; ///< The text is written as a CDATA section.
};

/// Applies the changes, whose places are all in the given text. Those at the same place are applied in
/// their order. Throws Error if they overlap.
std::string Apply(std::string_view text, std::vector<Change> changes);

/// Replaces the text of an element without children, as far as it differs. A CDATA section stays one.
Change SetText(std::string_view text, const Node& node, std::wstring_view value);
/// Puts another element in the place of one.
Change Replace(std::string_view text, const Node& node, const NewElement& element);
/// Replaces the value of an attribute, or adds it as the last one.
Change SetAttribute(std::string_view text, const Node& node, std::wstring_view attribute, std::wstring_view value);
/// Removes the attribute and the space before it.
Change RemoveAttribute(std::string_view text, const Node& node, std::wstring_view attribute);
/// Removes the element, with its lines if there is nothing else on them.
Change Remove(std::string_view text, const Node& node);
/// Inserts an element on lines of its own, indented like its neighbor.
Change InsertAfter(std::string_view text, const Node& neighbor, const NewElement& element);
Change InsertBefore(std::string_view text, const Node& neighbor, const NewElement& element);
/// Inserts an element as the last child.
Change Append(std::string_view text, const Node& parent, const NewElement& element);

} // namespace xml
