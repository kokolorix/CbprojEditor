#pragma once

#include <windows.h>

#include <filesystem>
#include <optional>
#include <vector>

#include "ToolCommand.h"

/// Lets the user change the list of tools.
///
/// @param project  The one that tools can be kept with; empty if there is none.
/// @param values   What the placeholders stand for at the moment, as examples.
/// @return Nothing if the dialog was canceled.
std::optional<std::vector<Tool>> EditTools(HWND owner, const std::vector<Tool>& present,
                                           const std::filesystem::path& project, const tools::Values& values);
