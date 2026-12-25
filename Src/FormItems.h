#pragma once

#include <set>
#include <string>
#include <vector>

#include "FormEdit.h"
#include "FormModel.h"
#include "FormProperties.h"

/// Adds, removes and moves the items of collections, such as the panels of a status bar or the actions of a web
/// module, in the way C++Builder writes them. Everything throws xml::Error with the reason if it is not possible.
namespace form {

struct Collection {
    Selection owner; ///< A component, or an item of another collection.
    std::wstring name;

    bool operator==(const Collection&) const = default;
};

/// The one that a selected item is in.
Collection CollectionOf(const Selection& item);
/// Those of a component or an item that can get new items, also the ones that the form does not have yet.
std::vector<Collection> CollectionsOf(const Model& model, const Selection& owner);
size_t CountOf(const Model& model, const Collection& collection);

/// Behind the others.
Changed AddItem(const Model& model, const Collection& collection);
/// One of the neighbors gets selected.
Changed DeleteItems(const Model& model, const Collection& collection, const std::set<size_t>& items);
/// The order after some of several have moved by one place. They end up next to each other, as in C++Builder.
///
/// @return  The former places.
std::vector<size_t> Moved(size_t count, const std::set<size_t>& moving, bool up);
Changed MoveItems(const Model& model, const Collection& collection, const std::set<size_t>& items, bool up);

} // namespace form
