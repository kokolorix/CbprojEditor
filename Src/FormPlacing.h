#pragma once

#include <windows.h>

#include <vector>

#include "FormLayout.h"
#include "FormModel.h"
#include "FormProperties.h"

/// What a new place or size of components means for the others, and what of it C++Builder writes to the file.
namespace form {

/// The bounds in the parent before and after; for the form itself those of the client area.
struct Place {
    const Component* component = nullptr;
    RECT from{};
    RECT to{};
};

struct Placing {
    std::vector<Place> direct;  ///< What was placed itself.
    std::vector<Place> others;  ///< What follows its anchors or its alignment.
    std::vector<Place> parents; ///< The client areas that have another size now, from their own corner.
    Anchorings anchorings;      ///< From where those now follow their anchors.
};

/// Applies places to a form.
///
/// @param anchorings  Those of earlier changes.
Placing Arrange(const Model& model, const Pages& pages, const Layout::Measure& measure, const Anchorings& anchorings,
                const std::vector<Place>& places);

/// All of it for the file: the places, the "Explicit" ones, which C++Builder keeps for a control that it places
/// itself, and DesignSize. A value that an ancestor sets already goes.
///
/// @param direct  Without the places of the components that were placed, if those are changed otherwise.
std::vector<Change> ChangesFor(const Placing& placing, bool direct = true);

} // namespace form
