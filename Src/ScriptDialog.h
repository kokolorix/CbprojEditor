#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "CodeStyles.h"
#include "ToolCommand.h"

/// A script to edit and to try out. Lines end with "\n".
struct Script {
    std::wstring title;
    Language language = Language::Batch;
    std::wstring text;
    const std::vector<tools::Placeholder>& placeholders;
    tools::Values values; ///< What the placeholders stand for at the moment.

    /// Both throw a std::wstring with the reason if that is not possible.
    std::function<std::wstring(const std::wstring& text)> resolve; ///< The text with the values in it.
    std::function<tools::Call(const std::wstring& text)> prepare;  ///< For a trial run.
};

/// Lets the user edit a script in a window of any size, with its text resolved or the output of a trial run below.
///
/// @return The new text without empty lines at its end; nothing if the dialog was canceled.
std::optional<std::wstring> EditScript(HWND owner, const Script& script);

/// Shows the placeholders with their present values in a menu below a button.
///
/// @return The chosen one, such as "$(File)", or an empty string.
std::wstring ChoosePlaceholder(HWND owner, HWND button, const std::vector<tools::Placeholder>& placeholders,
                               const tools::Values& values);
