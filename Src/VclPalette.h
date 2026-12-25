#pragma once

#include <string>
#include <string_view>
#include <vector>

/// What the designer needs to add components and event handlers, from the resource VclPalette.txt; see
/// Tools/VclPalette.cpp.
namespace vcl {

/// In the order in which the components of a parent stand in a form file.
enum class Role {
    Graphic,   ///< A control without a window, such as a label.
    Window,    ///< A control with a window; Container() tells whether it takes others.
    Component, ///< Not visible, such as a timer.
};

struct Creation {
    std::wstring className;
    std::string unit; ///< Such as "Vcl.StdCtrls".
    Role role = Role::Component;
    bool container = false;
    std::vector<std::string> stored; ///< The lines of a new one, with "@" for its name.
};

/// nullptr if the class is not one of the VCL.
const Creation* FindCreation(std::wstring_view className);

/// What a new item of a collection stores.
struct ItemCreation {
    std::wstring className;
    std::vector<std::string> stored; ///< Its lines, see the item lines in Tools/VclPalette.cpp.
};

/// By the class of the collection; nullptr if it is unknown.
const ItemCreation* FindItemCreation(std::wstring_view collectionClass);
/// Whether a form has the collection under the name of the property. Some are stored in another way.
bool IsStoredByName(std::wstring_view className, std::wstring_view property);

struct StandardAction {
    const Creation* creation = nullptr;
    std::wstring name; ///< What the name of a new one begins with.
};
struct ActionCategory {
    std::wstring name; ///< May be empty.
    std::vector<StandardAction> actions;
};
/// Those of the VCL, in the order of C++Builder.
const std::vector<ActionCategory>& StandardActions();

struct PalettePage {
    std::wstring name;
    std::vector<const Creation*> classes;
};

/// In the order of C++Builder.
const std::vector<PalettePage>& PalettePages();

/// How a method for an event is declared.
struct Signature {
    std::string unit;
    std::string result;
    std::string parameters;
};

/// nullptr if the type of the event is unknown.
const Signature* FindSignature(std::wstring_view eventType);
/// Those of all types of events.
std::vector<const Signature*> Signatures();

} // namespace vcl
