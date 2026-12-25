#pragma once

#include <windows.h>

#include <optional>

#include "ProjectOptions.h"

/// The project options as C++Builder shows them, on the pages Build Events, Icons and Version Info, for one
/// configuration and platform at a time or for all of them.
///
/// @param project  Its file, which paths are relative to.
/// @param level    The level that is shown first.
/// @return The options with the changes; nothing if the dialog was canceled.
std::optional<options::Editor> EditOptions(HWND owner, const std::filesystem::path& project, options::Editor editor,
                                           const options::Editor::Level& level);
