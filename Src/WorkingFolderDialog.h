#pragma once

#include <windows.h>

#include <filesystem>
#include <optional>

/// Asks for the folder in which the state of version control matters.
///
/// @param base    What a relative path begins at.
/// @param folder  The present one, relative or not; empty if it is found automatically.
/// @return Likewise, or nothing if the dialog was canceled.
std::optional<std::filesystem::path> AskForWorkingFolder(HWND owner, const std::filesystem::path& base,
                                                         const std::filesystem::path& folder);
