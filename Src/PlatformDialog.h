#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

struct PlatformChoice {
    std::wstring platform; ///< MSBuild name, such as "Win64x".
    bool activate = true;
};

/// Asks for one of the platforms, at least one.
///
/// @return Nothing if the dialog was canceled.
std::optional<PlatformChoice> AskForPlatform(HWND owner, const std::vector<std::wstring>& platforms);
