#pragma once

#include <string>
#include <string_view>
#include <vector>

/// How objects of certain classes are shown in the debugger, from the .natvis files of Visual Studio.
///
/// Of these files it knows Type with AlternativeType, DisplayString, and in Expand the elements Item, ArrayItems,
/// IndexListItems, LinkedListItems and ExpandedItem, each with a Condition. What else is in them is passed over.
namespace debug {

struct Visualizer {
    struct Text {
        std::wstring condition; ///< Empty if there is none.
        std::wstring text;      ///< With expressions in braces.
    };
    struct Part {
        enum class Kind { Item, Array, Indexed, Linked, Expanded };
        Kind kind = Kind::Item;
        std::wstring name;
        std::wstring condition;
        std::wstring size;  ///< The number of elements; for a linked list it may be missing.
        std::wstring first; ///< The pointer to the first element.
        std::wstring next;  ///< In an element of a linked list.
        std::wstring value; ///< In an indexed list with "$i" for the index.
    };
    std::vector<std::wstring> classes; ///< Without spaces; "*" stands for any text.
    std::vector<Text> texts;           ///< The first one counts whose condition is met.
    std::vector<Part> parts;
    bool hideRaw = false; ///< What is really inside is not offered.

    bool Matches(std::wstring_view className) const;
};

/// Throws xml::Error.
std::vector<Visualizer> ParseVisualizers(std::string_view bytes);
/// For some classes of the VCL and of the runtime library.
const std::vector<Visualizer>& BuiltInVisualizers();

} // namespace debug
