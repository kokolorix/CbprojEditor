#pragma once

#include <windows.h>

#include <optional>
#include <string>

#include "Settings.h"
#include "SymbolSearch.h"

/// Asks for a symbol in the files of the projects, or in all headers as well, by a part of its name. While the index is
/// still reading, the list grows.
///
/// @param unsaved  In place of what the index knows about these files.
/// @param text     What to look for at first.
/// @param options  Keeps what the user has chosen.
/// @param references  Set if the user wants to see the references to the symbol instead of going there.
/// @return The symbol; nothing if the dialog was cancelled.
std::optional<symbols::Target> ShowFindSymbol(HWND owner, const symbols::Index& index, const symbols::Unsaved& unsaved,
                                              const std::wstring& text, SymbolOptions& options,
                                              bool& references);
