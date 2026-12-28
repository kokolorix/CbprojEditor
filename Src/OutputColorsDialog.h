#pragma once

#include <windows.h>

#include <optional>

#include "OutputColors.h"

/// Lets the user change the rules and the colors for the output of a build.
///
/// @return Nothing if the dialog was canceled.
std::optional<OutputColors> EditOutputColors(HWND owner, const OutputColors& present);
