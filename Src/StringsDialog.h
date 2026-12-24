#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

/// Lets the user change several lines of text, as the editor for string lists in C++Builder. Returns nothing
/// if that was canceled.
std::optional<std::vector<std::wstring>> EditStrings(HWND owner, const std::wstring& title,
                                                     const std::vector<std::wstring>& lines, bool readOnly);
