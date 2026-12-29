#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

#include "Project.h"
#include "StartHistory.h"

struct StartEdit {
    StartValues values;
    std::vector<StartValues> removed; ///< From the history.
};

/// Lets the user change the variables of C++Builder with which a project is started. What the project does not take from
/// one is only shown.
///
/// @param history  The latest first, to choose from.
/// @param note     Below the values, such as which other projects are concerned.
/// @return Nothing if the dialog was canceled.
std::optional<StartEdit> EditStart(HWND owner, const std::wstring& project, const StartOptions& options,
                                   const StartValues& present, const std::vector<StartValues>& history,
                                   const std::wstring& note);

/// An entry of the history in one line: the parameters, and the program if it is not the same in all of them.
std::wstring StartText(const StartOptions& options, const StartValues& start, const std::vector<StartValues>& all);
