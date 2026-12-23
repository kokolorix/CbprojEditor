#pragma once

#include <windows.h>

#include <string>

/// Replaces the clipboard's content with the text. Returns false if another program holds it.
bool CopyToClipboard(HWND owner, const std::wstring& text);
