#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "ClaudeTasks.h"
#include "ReferenceSearch.h"
#include "Refactoring.h"

/// One command that asks Claude for changes to the code.
struct ClaudeCommand {
    std::wstring title;
    std::wstring label;   ///< What the input field is for.
    std::string input;    ///< What it has at first, in UTF-8.
    bool code = false;    ///< The input is C++.
    bool atOnce = false;  ///< Asks without waiting for an input.
    std::wstring state;   ///< Shown until Claude is asked.
    const claude::Task* task = nullptr;
    /// What to find before Claude can be asked, and who gets it. Returns the new state.
    std::optional<ReferenceSearch::Job> search;
    std::function<std::wstring(const std::vector<ReferenceSearch::File>&)> onFound;
};

/// Asks Claude, shows the changes and lets the user ask again. Returns them if they are to be applied.
std::optional<std::vector<refactoring::FileChange>> AskClaude(HWND owner, ClaudeCommand command);
