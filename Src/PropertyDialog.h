#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

#include "Project.h"

struct NewProperty {
    std::wstring level; ///< See PropertySection::level.
    std::wstring name;
    std::wstring value;
};

/// Asks for a property to set and for the level on which it applies.
///
/// @param where   What the sections belong to, such as "Release", for the title.
/// @param levels  Sections with a level; at least one.
/// @param names   Suggestions for the name.
/// @return Nothing if the dialog was canceled.
std::optional<NewProperty> AskForProperty(HWND owner, const std::wstring& where,
                                          const std::vector<PropertySection>& levels,
                                          const std::vector<std::wstring>& names);
