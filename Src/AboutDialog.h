#pragma once

#include <windows.h>

/// Shows the version, the commit it was built from and the keyboard shortcuts, as in ClipWatch.
/// Returns true if the user wants the update dialog.
bool ShowAbout(HWND owner);
