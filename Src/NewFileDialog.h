#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <string>

#include "Unit.h"

struct NewFile {
    unit::Kind kind = unit::Kind::Unit;
    std::wstring name;     ///< Without extension; it may have a folder, relative to that of the project.
    std::string className; ///< Empty if the kind has none.
};

/// Asks what to create and for the names. What the user has not typed yet follows the kind.
///
/// @param kind     What to create; without it the dialog lists all kinds.
/// @param where    The project, for the title.
/// @param suggest  Returns names that are free.
/// @param check    Returns why the names cannot be used, otherwise an empty string.
/// @return Nothing if the dialog was canceled.
std::optional<NewFile> AskForNewFile(HWND owner, std::optional<unit::Kind> kind, const std::wstring& where,
                                     const std::function<NewFile(unit::Kind)>& suggest,
                                     const std::function<std::wstring(const NewFile&)>& check);
