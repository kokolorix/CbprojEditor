#pragma once

#include <windows.h>

/// Asks for the API key for Claude, tests it if the user wants that, and stores it, see ClaudeKey.h. Returns whether there is
/// a key afterwards.
bool AskForClaudeKey(HWND owner);
