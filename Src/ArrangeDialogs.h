#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "FormArrange.h"

// The dialogs of the Edit menu for the form designer, with the options of those in C++Builder. They return nothing if
// they were canceled.

/// Horizontal and vertical.
std::optional<std::pair<form::Along, form::Along>> AskAlignment(HWND owner);
/// Width and height.
std::optional<std::pair<form::Sizing, form::Sizing>> AskSize(HWND owner);
/// In percent.
std::optional<int> AskScale(HWND owner);
/// Lets the user move the lines with buttons or with the mouse.
///
/// @return  The former places of the lines in their new order.
std::optional<std::vector<size_t>> AskOrder(HWND owner, const std::wstring& title, const std::wstring& label,
                                            const std::vector<std::wstring>& lines);
