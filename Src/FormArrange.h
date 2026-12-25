#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

#include "FormEdit.h"
#include "FormLayout.h"
#include "FormModel.h"
#include "FormPlacing.h"
#include "FormProperties.h"

/// What the lower half of the Edit menu of C++Builder does with the components of a form.
namespace form {

// --- Places ---

/// Where a component is, and what of that can be changed.
struct Placed {
    const Component* component = nullptr;
    RECT bounds{}; ///< In the parent.
    bool moves = false;
    bool sizesX = false;
    bool sizesY = false;
};

enum class Along { NoChange, Low, Centers, High, SpaceEqually, CenterInWindow }; ///< Low is left or top.
enum class Resize { NoChange, Smallest, Largest, Value };

struct Sizing {
    Resize how = Resize::NoChange;
    int value = 0;
};

/// The place of each one that changes. The others follow the first one.
std::vector<Place> AlignToGrid(const std::vector<Placed>& components, int grid);
std::vector<Place> Align(const std::vector<Placed>& components, Along horizontal, Along vertical, SIZE window);
std::vector<Place> Resized(const std::vector<Placed>& components, const Sizing& width, const Sizing& height,
                           const std::function<Limits(const Component&)>& limits);

// --- Order ---

/// Puts controls before or behind the others in their parent. As in the VCL, one without a window stays behind all
/// that have one.
///
/// @param components  Those in the parent of the first one count.
/// @return            The new text, or the present one if nothing changes. Throws xml::Error.
std::string Restack(const Model& model, const Components& components, bool front);
/// Likewise only the order of all in the parent.
Components Restacked(const Components& components, bool front);

/// The components without a place on the form, in the order in which they are created.
Components NonVisual(const Model& model);
/// @param order  All of NonVisual().
std::string WithCreationOrder(const Model& model, const Components& order);

/// Whose tab order the dialog shows for a selection: the form for several components, the container itself or
/// otherwise the parent of a single one.
///
/// @param active  The page of a page control that is shown.
const Component& TabHost(const Model& model, const Components& selected,
                         const std::function<const Component*(const Component&)>& active);
/// The controls in it that have a place in the tab order.
Components TabOrder(const Component& host);
std::vector<Change> WithTabOrder(const Components& order);

// --- The whole ---

/// Mirrors what is in the hosts from left to right.
///
/// @param all     On all levels, and also what is not visual.
/// @param layout  Of the present form, with all pages.
std::vector<Change> Flip(const Components& hosts, bool all, const Layout& layout);

/// Makes the form and all in it larger or smaller, together with the fonts.
///
/// @param reload  Reads a changed text as the same form.
/// @return        The new text.
std::string Scaled(const Model& model, int percent, const Layout& layout, const Layout::Measure& measure,
                   const std::function<Model(const std::string& text)>& reload);

} // namespace form
