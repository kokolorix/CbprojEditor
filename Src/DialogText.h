#pragma once

#include <windows.h>

#include <string>

/// The names that the dialogs ask for.

/// The text of a control without the spaces around it.
std::wstring TrimmedText(HWND control);

/// Whether it can be the name of a class.
bool IsIdentifier(const std::wstring& text);

/// Whether it can be the name of a source file, without extension or folder.
bool IsFileName(const std::wstring& name);

/// Whether it can be the class of a form: a "T" and the name of the form.
bool IsFormClass(const std::wstring& name);
