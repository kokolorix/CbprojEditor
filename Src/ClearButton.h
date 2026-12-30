#pragma once

#include <windows.h>

/// Puts a gray cross at the right end of a single-line field for a search or a filter, which clears it.
///
/// It is there while the field has a text. A click empties the field, which tells its parent with EN_CHANGE as
/// if the user had deleted the text, and leaves the focus in the field. It follows the size, the font and the theme
/// of the field and goes with it. The field needs WS_EX_CLIENTEDGE, since it draws a border of WS_BORDER where the
/// button is.
void AddClearButton(HWND edit);
