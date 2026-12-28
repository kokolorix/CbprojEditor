#pragma once

#include <windows.h>

#include <optional>
#include <string>

#include "BuildMessage.h"
#include "CodeStyles.h"

/// The pane with what a build writes. Lines with errors are red.
///
/// The parent gets its notifications of Scintilla in WM_NOTIFY. Escape is for the parent, and Enter posts the command kGo.
class BuildOutput {
public:
    static constexpr int kGo = 1; ///< In HIWORD(wParam) of WM_COMMAND, with the ID of the control.

    bool Create(HWND parent, int id);
    HWND Handle() const { return hwnd_; }
    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();
    void Move(const RECT& area);

    void Clear();
    /// Shows the end, unless the user has gone up to read something.
    void Append(const std::wstring& text);

    /// What the line with the caret is about.
    struct Place {
        BuildMessage message;
        std::wstring project; ///< Its name; empty if the output does not tell.
    };
    std::optional<Place> PlaceAtCaret() const;

private:
    static LRESULT CALLBACK SubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data);
    std::wstring Line(sptr_t line) const;
    void MarkErrors(sptr_t first);

    HWND hwnd_ = nullptr;
    Sci sci_;
    int pointSize_ = 9;
};
