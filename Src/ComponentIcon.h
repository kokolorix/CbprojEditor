#pragma once

#include <windows.h>
#include <commctrl.h>

#include <vector>

#include "Vcl.h"

namespace Gdiplus {
class Graphics;
}

/// Signs for the components of the VCL, drawn here and by kind: all lists have the same one.
namespace form {

/// In a square of 28 units; the caller scales it.
///
/// @param type  May be nullptr.
void DrawComponentIcon(Gdiplus::Graphics& graphics, const vcl::Class* type, bool dark);

/// One picture for each class, in this order. The caller destroys the list. GDI+ must be running.
HIMAGELIST CreateComponentIcons(const std::vector<const vcl::Class*>& types, int size, bool dark);

} // namespace form
