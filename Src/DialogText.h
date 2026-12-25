#pragma once

#include <windows.h>

#include <string>

/// The texts of the dialogs, among them the names that they ask for.

/// The text of a control without the spaces around it.
std::wstring TrimmedText(HWND control);

/// Whether it can be the name of a class.
bool IsIdentifier(const std::wstring& text);

/// Whether it can be the name of a source file, without extension or folder.
bool IsFileName(const std::wstring& name);

/// Whether it can be the class of a form: a "T" and the name of the form.
bool IsFormClass(const std::wstring& name);

/// Draws a line of an owner-drawn list box or combo box with strings. The control itself would show the selected one white on
/// white in dark mode.
void DrawListLine(const DRAWITEMSTRUCT& draw);
