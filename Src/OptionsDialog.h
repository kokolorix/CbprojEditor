#pragma once

#include <windows.h>

#include <functional>
#include <optional>

#include "ProjectOptions.h"
#include "ToolCommand.h"

/// What the macros of the build events stand for in a configuration, by name, and a platform. Those that are active count
/// for an empty one.
using EventValues = std::function<tools::Values(const std::wstring& configuration, const std::wstring& platform)>;

/// The project options as C++Builder shows them, on the pages Build Events, Icons and Version Info, for one
/// configuration and platform at a time or for all of them.
///
/// @param project  Its file, which paths are relative to.
/// @param level    The level that is shown first.
/// @param values   To try out the build events.
/// @return The options with the changes; nothing if the dialog was canceled.
std::optional<options::Editor> EditOptions(HWND owner, const std::filesystem::path& project, options::Editor editor,
                                           const options::Editor::Level& level, const EventValues& values);
