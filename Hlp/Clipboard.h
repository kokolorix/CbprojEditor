#pragma once

#include <windows.h>

#include <filesystem>
#include <string>
#include <vector>

/// Replaces the clipboard's content with the text. Returns false if another program holds it.
bool CopyToClipboard(HWND owner, const std::wstring& text);

/// Likewise with files and folders, as Ctrl+C in Explorer does.
bool CopyFilesToClipboard(HWND owner, const std::vector<std::filesystem::path>& files);
