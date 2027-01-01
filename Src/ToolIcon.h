#pragma once

#include <windows.h>

#include <string>
#include <vector>

/// A file, for one with several icons with the position of the one that is meant, such as "C:\Tools\some.exe,2". A negative
/// one is the ID of the resource, as Windows has it.
struct IconPlace {
    std::wstring file;
    int index = 0;

    static IconPlace FromText(const std::wstring& text);
    std::wstring Text() const;
};

/// The first icon that is there, otherwise that of a program without one. A file without icons has that of its type.
///
/// @param places  See tools::IconPlaces().
/// @param size    In pixels.
/// The caller destroys it.
HICON LoadToolIcon(const std::vector<std::wstring>& places, int size);

/// The dialog of Windows with the icons of a file. Returns false if the user cancels it.
///
/// @param place  The icon that is selected at first, and then the chosen one.
bool ChooseIcon(HWND owner, IconPlace& place);
