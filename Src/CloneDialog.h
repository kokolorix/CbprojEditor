#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <string>

#include "Unit.h"

/// Asks for the names of a copy of the unit. While a file name is typed, the class follows it until the
/// user changes it.
///
/// @param check  Returns why the names cannot be used, otherwise an empty string.
/// @return Nothing if the dialog was canceled.
std::optional<unit::Names> AskForClone(HWND owner, const unit::Unit& unit,
                                       const std::function<std::wstring(const unit::Names&)>& check);
