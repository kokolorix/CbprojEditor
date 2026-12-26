#pragma once

#include <windows.h>

#include <optional>

#include "ProjectOptions.h"
#include "StartCode.h"

struct ProjectOptions {
    options::Editor editor;
    startcode::Start start; ///< Of the main source.
};

/// The project options as C++Builder shows them, for one configuration and platform at a time or for all of them.
///
/// @param project     Its file, which paths are relative to.
/// @param mainSource  Empty if the project has none.
/// @param level       The level that is shown first.
/// @return The options with the changes; nothing if the dialog was canceled.
std::optional<ProjectOptions> EditOptions(HWND owner, const std::filesystem::path& project,
                                          const std::filesystem::path& mainSource, ProjectOptions options,
                                          const options::Editor::Level& level);
