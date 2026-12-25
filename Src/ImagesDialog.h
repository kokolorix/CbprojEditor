#pragma once

#include <windows.h>

#include <functional>
#include <string>

#include "ImageStrip.h"

/// Lets the user add, replace, delete, move and export the images of an image list, as the editor of C++Builder.
///
/// @param apply  Takes the changed images over, for OK and Apply. Returns false if that failed.
void EditImages(HWND owner, const std::wstring& title, images::Strip strip, const std::function<bool(const images::Strip&)>& apply);
