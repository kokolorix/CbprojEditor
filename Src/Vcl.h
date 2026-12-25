#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/// What the classes of the VCL publish, from the resource VclCatalog.txt; see Tools/VclCatalog.cpp.
namespace vcl {

struct Class;

struct Type {
    enum class Kind { Integer, Float, String, Char, Enumeration, Set, Class, Event, Variant, Other };
    std::wstring name;
    Kind kind = Kind::Other;
    long long minimum = 0;           ///< Of an integer; of an enumeration the value of the first name.
    long long maximum = 0;
    std::vector<std::wstring> names; ///< Of an enumeration; of an event the types of its parameters.
    std::wstring result;             ///< Of an event; mostly empty.
    const Type* element = nullptr;   ///< Of a set; may be unknown.
    const Class* type = nullptr;     ///< Of a class; may be unknown, such as an interface.
};

struct Property {
    std::wstring name;
    const Type* type = nullptr;
    std::optional<long long> standard; ///< The value that a form does not store.
    int place = 0;                     ///< Where C++Builder writes it, relative to the others.
    bool readOnly = false;
    const Class* owner = nullptr;      ///< Which publishes it, the class itself or one of its base classes.
};

struct Class {
    std::wstring name;
    const Class* base = nullptr;
    std::vector<Property> properties; ///< Those of the base classes as well, by place.
    const Class* item = nullptr;      ///< Of a collection.

    /// Names are not case-sensitive.
    const Property* Find(std::wstring_view property) const;
    bool Is(std::wstring_view ancestor) const;
};

/// nullptr if it is none of the VCL.
const Class* FindClass(std::wstring_view name);
/// The class of the VCL that a class of someone else most likely derives from, by its name: TMyDBEdit is
/// a TDBEdit. nullptr if there is no such.
///
/// @param control  Whether it has to be a control or must not be one.
const Class* GuessClass(std::wstring_view name, bool control);

/// The place of a property such as "Font.Color" in the order in which C++Builder writes them; nothing for
/// one that is not published. Those come last.
std::optional<int> PlaceOf(const Class& type, std::wstring_view path);
/// Likewise the property itself.
const Property* FindPath(const Class& type, std::wstring_view path);

/// The enumeration, color or cursor type that has a value of this name; nullptr if there is none.
const Type* TypeWithValue(std::wstring_view name);

/// The value as in a form: "True", "[akLeft, akTop]", "clBtnFace", "crDefault" or a number.
std::wstring ToText(const Type& type, long long value);

/// The names of the colors, with their value in the VCL, where the highest byte marks those of the system.
const std::vector<std::pair<std::wstring, unsigned>>& ColorNames();
/// For a name or a number, as in a form.
std::optional<COLORREF> ParseColor(std::wstring_view text);
/// The names of the cursors with their value.
const std::vector<std::pair<std::wstring, int>>& CursorNames();
/// Of the character sets for fonts.
const std::vector<std::pair<std::wstring, int>>& CharsetNames();

} // namespace vcl
