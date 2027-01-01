#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "Symbols.h"

/// The structure of a C++ file for the outline, and moving its declarations. Like the symbols it is found out without a
/// compiler. All places are bytes in the text, which is in UTF-8.
namespace outline {

constexpr size_t kNone = static_cast<size_t>(-1);

enum class Kind : uint8_t { Namespace, Class, Enum, Function, Variable, Type, Other, Access, Directive, Comment };

struct Item {
    Kind kind = Kind::Other;
    std::string text;        ///< Such as "Button1Click(TObject *Sender)", without the class.
    std::string owner;       ///< The class of a method that is defined outside of it, such as "TForm1".
    std::string declaration; ///< As it is written, up to the body, in one line; cut off if it is long.
    std::string comment;     ///< What belongs to it, without the signs of a comment, in lines.
    size_t at = 0;           ///< Of the name.
    size_t begin = 0;        ///< Of its first line, with the comment above it and the line of dashes above that.
    size_t end = 0;          ///< Behind the last line.
    size_t parent = kNone;   ///< The namespace or the class around it.
    size_t region = 0;       ///< The branch of #if that it begins in; 0 for none.
    bool published = false;  ///< What follows it is __published.
    bool separated = false;  ///< Begins with a line of dashes.
    bool separator = false;  ///< A comment that is nothing but such lines.
    bool whole = false;      ///< Has its lines for itself.
    bool movable = false;
};

struct Outline {
    std::vector<Item> items; ///< In the order of the text, so that what is in a namespace or a class follows it.
    bool complete = true;    ///< The brackets match. Otherwise nothing can be moved.
};

/// @param file  The symbols of the same text.
Outline Read(std::string_view text, const symbols::FileSymbols& file);

/// Whether the items are the same, maybe at other places.
bool SameItems(const Outline& a, const Outline& b);

/// The innermost item at a place; kNone if there is none.
size_t ItemAt(const Outline& outline, size_t position);

/// Why an item cannot go before or behind another one; empty if it can.
std::wstring Problem(const Outline& outline, size_t item, size_t target, bool after);

/// The next place for an item upwards or downwards: before or behind the item that is returned. kNone if there is none.
size_t Neighbor(const Outline& outline, size_t item, bool down);

/// Replaces a part of the text, in which an item has moved with its comment.
struct Change {
    size_t begin = 0;
    size_t end = 0;
    std::string text;   ///< Instead of that part; empty if there is nothing to do.
    size_t at = 0;      ///< Where the name of the item is then.

    /// Where a place of the text is then.
    size_t Moved(size_t position) const;

    // For Moved(): what moves, what is removed with it, and where it goes, all in the text as it was.
    size_t blockBegin = 0;
    size_t blockEnd = 0;
    size_t removedBegin = 0;
    size_t removedEnd = 0;
    size_t insertedAt = 0;
    size_t inserted = 0; ///< Bytes.
    size_t before = 0;   ///< Of these, those before the block.
};

/// @param text  That the outline was read from. There must be no Problem().
Change Move(const Outline& outline, std::string_view text, size_t item, size_t target, bool after);

} // namespace outline
