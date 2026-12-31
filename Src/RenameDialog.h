#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "ReferenceSearch.h"
#include "Refactoring.h"

struct RenameCommand {
    ReferenceSearch::Job search; ///< For what gets a new name.
    refactoring::ReadText read;
    bool complete = true;        ///< Otherwise not all files have been read, so that some places may be missing.
    /// Asks for the API key if there is none; returns whether there is one.
    std::function<bool(HWND)> needKey;
};

/// Asks for a new name and for the places that get it. Those that surely mean the symbol are checked at first. Returns the
/// changes, or nothing if the user has canceled.
std::optional<std::vector<refactoring::FileChange>> AskForName(HWND owner, RenameCommand command);
