#pragma once

#include <windows.h>

#include <optional>

#include "Places.h"
#include "Project.h"

/// Asks for a file of the projects by a part of its name, like "Search for units" of C++Builder. A header or a form of a
/// unit is listed only if the text matches it and not the unit itself.
///
/// @param project     Whose files are listed; nullptr for those of the whole group.
/// @param wholeGroup  Whether the user wants to see all of them anyway; keeps the last choice.
/// @return Where to go; nothing if the dialog was cancelled.
std::optional<Place> ShowUnitSearch(HWND owner, const ProjectGroup& group, const Project* project, bool& wholeGroup);
