#pragma once

#include <windows.h>

#include <optional>

#include "NavigationHistory.h"

/// Shows the list of all places where the user was, with a filter, and lets the user remove some of them.
///
/// @return The place to go to; nothing if the dialog was just closed.
std::optional<Place> ShowHistory(HWND owner, NavigationHistory& history);
