#pragma once

#include <windows.h>

#include <functional>
#include <optional>

#include "ProjectOptions.h"
#include "StartCode.h"
#include "ToolCommand.h"

/// What the macros of the build events stand for in a configuration, by name, and a platform. Those that are active count
/// for an empty one.
using EventValues = std::function<tools::Values(const std::wstring& configuration, const std::wstring& platform)>;

struct ProjectOptions {
    options::Editor editor;
    startcode::Start start; ///< Of the main source.
};

/// The page that is shown first.
enum class OptionsPage { First, RuntimePackages };

/// The project options as C++Builder shows them, for one configuration and platform at a time or for all of them.
///
/// @param project     Its file, which paths are relative to.
/// @param mainSource  Empty if the project has none.
/// @param level       The level that is shown first.
/// @param values      To try out the build events.
/// @return The options with the changes; nothing if the dialog was canceled.
std::optional<ProjectOptions> EditOptions(HWND owner, const std::filesystem::path& project,
                                          const std::filesystem::path& mainSource, ProjectOptions options,
                                          const options::Editor::Level& level, const EventValues& values,
                                          OptionsPage page = OptionsPage::First);
