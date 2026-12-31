#pragma once

#include <windows.h>

#include <filesystem>
#include <optional>

/// Asks for the folder in which the state of version control matters.
///
/// @param base       What a relative path begins at.
/// @param folder     What is in the field at first, relative or not.
/// @param automatic  It is only a proposal; at first the folder is found automatically.
/// @return The folder, relative or not, empty if it is to be found automatically, or nothing if the dialog was canceled.
std::optional<std::filesystem::path> AskForWorkingFolder(HWND owner, const std::filesystem::path& base,
                                                         const std::filesystem::path& folder, bool automatic);
