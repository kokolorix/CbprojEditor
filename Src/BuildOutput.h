#pragma once

#include <windows.h>

#include <optional>
#include <string>

#include "BuildMessage.h"
#include "CodeStyles.h"
#include "OutputColors.h"

/// The pane with what a build writes. OutputColors tells the colors of its lines.
///
/// The parent gets its notifications of Scintilla in WM_NOTIFY. Escape is for the parent, and Enter posts the command kGo.
class BuildOutput {
public:
    static constexpr int kGo = 1; ///< In HIWORD(wParam) of WM_COMMAND, with the ID of the control.

    bool Create(HWND parent, int id);
    HWND Handle() const { return hwnd_; }
    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();
    /// Also for the lines that are there already.
    void SetColors(OutputColors colors);
    const OutputColors& Colors() const { return colors_; }
    void Move(const RECT& area);

    void Clear();
    /// Shows the end, unless the user has gone up to read something.
    void Append(const std::wstring& text);

    /// Moves the caret to the first line of a project, which begins with its number as in "3>".
    void ShowProject(const std::wstring& number);

    /// What the line with the caret is about.
    std::optional<BuildMessage> MessageAtCaret() const;

private:
    static LRESULT CALLBACK SubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data);
    std::wstring Line(sptr_t line) const;
    void ApplyColors();
    void ColorLines(sptr_t first);

    HWND hwnd_ = nullptr;
    Sci sci_;
    int pointSize_ = 9;
    OutputColors colors_;
    OutputMatcher matcher_;
};
