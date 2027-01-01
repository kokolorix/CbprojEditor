#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "FormModel.h"
#include "UnitCode.h"
#include "VclPalette.h"

/// Adds, removes, copies, moves and renames components in the text of a form, in the way C++Builder writes it.
/// Everything throws xml::Error with the reason if it is not possible.
namespace form {

/// What a change to the components means for the form and for its class.
struct Changed {
    std::string text;                ///< Of the form.
    std::vector<Path> selection;     ///< The components concerned.
    std::vector<std::pair<std::wstring, size_t>> items; ///< The item below the first one, if it is one; see Selection.
    std::set<size_t> otherItems;     ///< In the same collection.
    std::vector<code::Field> added;  ///< Their declarations.
    std::vector<std::string> removed;
    std::vector<std::string> units;  ///< Whose headers the class needs.
};

/// Whether the file itself brings the component, not an ancestor or a frame.
bool Introduced(const Component& component);
/// Why C++Builder would not delete, rename or move the component; empty if it does.
std::wstring WhyFixed(const Component& component);
/// Without those that are in another one of them, in the order of the form.
Components Outermost(const Model& model, const Components& components);

/// Where the VCL stores a component among the others of its parent.
vcl::Role RoleOf(const Component& component);
/// Whether other controls can be in it.
bool TakesControls(const Component& component);
/// The text with the components of a parent in another order. In a form that is derived, C++Builder notes the place of
/// those that are not where the ancestor has them.
///
/// @param order  All that the parent has.
std::string Reorder(const Model& model, const Component& parent, const Components& order);

/// Which names the form or its class have already.
using Taken = std::function<bool(const std::wstring& name)>;
/// Whether the header of the form knows a class that is not one of the VCL.
using Known = std::function<bool(const std::wstring& className)>;
/// The size of a text in the font of the component.
using MeasureText = std::function<SIZE(const Component& component, const std::wstring& text)>;

/// Whether the name is one for C++ and Delphi.
bool IsIdentifier(std::wstring_view name);
/// The first free one of Button1, Button2 and so on.
std::wstring NewName(std::wstring_view className, const Taken& taken);

/// The component that a new one gets as its parent if the user puts it on another one.
///
/// @param control  Whether it is one if the class is unknown.
const Component& HostFor(const Model& model, const Component& wanted, std::wstring_view className,
                         std::optional<bool> control = std::nullopt);

/// Adds a component of the VCL.
///
/// @param host    See HostFor().
/// @param place   In the host. Without a size it gets the usual one.
/// @param client  The size of the client area of the host.
Changed Create(const Model& model, std::wstring_view className, const Component& host, const RECT& place, SIZE client,
               const Taken& taken, const MeasureText& measure);
/// An entry of a menu, or an action.
struct Entry {
    std::wstring className;
    std::wstring name;  ///< Has to be free.
    std::vector<std::pair<std::wstring, std::wstring>> strings; ///< Properties besides those that a new one always has.
};
/// Adds it to a menu, another entry or a list of actions, behind the others there.
Changed Create(const Model& model, const Entry& entry, const Component& host);
/// The name that C++Builder gives an entry of a menu by its caption.
std::wstring NameByCaption(const std::wstring& caption, const Taken& taken);

/// With what is in them, and without the references of others to them.
Changed Delete(const Model& model, const Components& components);
/// As text, as C++Builder does it.
std::wstring Copy(const Model& model, const Components& components);
/// Whether the text has components.
bool CanPaste(const std::wstring& text);
/// @param at  Where the left top one goes; without it they go where they were, or a little away from there.
Changed Paste(const Model& model, const std::wstring& text, const Component& wanted, const std::optional<POINT>& at,
              const Taken& taken, const Known& known);
/// Gives components another parent.
Changed Move(const Model& model, const Components& components, const Component& wanted);
/// Why the component cannot get another name; empty if it can. Unlike with WhyFixed() the form itself can.
std::wstring WhyNotRenamed(const Component& component);
/// The class that C++Builder gives a form of this name.
std::wstring ClassOfForm(const std::wstring& name);
/// Also in the properties of others, and in a caption that is still the name. The form itself gets another class as well.
Changed Rename(const Model& model, const Component& component, const std::wstring& name);
/// For all events that use the method. The selection stays.
Changed RenameMethod(const Model& model, const std::wstring& method, const std::wstring& name);

} // namespace form
