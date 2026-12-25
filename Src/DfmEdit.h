#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Dfm.h"

/// Changes the text of a form at single places, in the way C++Builder writes it. All other bytes stay as
/// they are. The object or item has to come from the same text.
namespace dfm {

/// A string as C++Builder writes it: characters beyond ASCII as codes, and long ones on lines of their own.
///
/// @param indent  Of the line with the property.
std::string FormatString(std::wstring_view value, std::string_view indent, std::string_view lineEnd);
/// A list of strings, such as the lines of a memo.
std::string FormatStrings(const std::vector<std::wstring>& lines, std::string_view indent, std::string_view lineEnd);

/// What a value is made of depends on where it will stand.
using MakeValue = std::function<std::string(std::string_view indent, std::string_view lineEnd)>;
MakeValue Text(std::string value);
MakeValue Quoted(std::wstring value);
MakeValue Lines(std::vector<std::wstring> lines);

/// Where C++Builder writes a property, relative to the others; nothing if it is unknown.
using Order = std::function<std::optional<int>(std::wstring_view property)>;

/// Sets the value of a property. One that is not there yet is added at its place in the order.
std::string SetProperty(const std::string& text, const Owner& owner, std::wstring_view name, const MakeValue& value,
                        const Order& order);
/// Removes a property with its lines, and all below it if the name ends with a dot.
std::string RemoveProperty(const std::string& text, const Owner& owner, std::wstring_view name);

/// Removes all properties that name one of the methods, and then the "inherited" components that have nothing left.
///
/// @param root  Of the whole text.
std::string RemoveMethods(const std::string& text, const Object& root, const std::vector<std::string>& methods);

/// Adds "inherited" components, each one in the one before, so that they can have properties.
///
/// @param before      The child of the parent in front of which the first one goes; nullptr for the end.
/// @param components  Their names and classes.
std::string AddInherited(const std::string& text, const Object& parent, const Object* before,
                         const std::vector<std::pair<std::wstring, std::wstring>>& components);

} // namespace dfm
