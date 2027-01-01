#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <string>

/// Asks for the name of a virtual folder, or of something else in a project.
///
/// @param title  Of the dialog.
/// @param name   The present name; empty for a new one.
/// @param check  Returns why the name cannot be used, otherwise an empty string.
/// @return Nothing if the dialog was canceled.
std::optional<std::wstring> AskForFolder(HWND owner, const std::wstring& title, const std::wstring& name,
                                         const std::function<std::wstring(const std::wstring&)>& check);
