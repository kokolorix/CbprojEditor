#pragma once

#include <windows.h>

#include <optional>
#include <vector>

#include "ToolCommand.h"

/// Lets the user change the list of tools.
///
/// @param values  What the placeholders stand for at the moment, as examples.
/// @return Nothing if the dialog was canceled.
std::optional<std::vector<Tool>> EditTools(HWND owner, const std::vector<Tool>& present, const tools::Values& values);
