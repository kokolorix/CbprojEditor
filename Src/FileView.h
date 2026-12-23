#pragma once

#include <windows.h>

#include <string>

#include "CodeStyles.h"
#include "TextFile.h"

/// Shows the content of a file with Scintilla, or the reason why it cannot be shown. Read-only for
/// now; the encoding and the line ends of the file are kept for writing it back later.
class FileView {
public:
    /// Registers the window class of Scintilla; once, before the first Create().
    static bool Register(HINSTANCE instance);
    /// After the last window is gone.
    static void Unregister();

    bool Create(HWND parent, int id);
    HWND Handle() const { return editor_; }

    /// Reads the file and shows it, unless it is the one that is shown already.
    void Show(const std::wstring& path);
    /// Hides the view.
    void Clear();
    bool Visible() const { return !path_.empty(); }
    /// Language, encoding and line ends for the status bar; empty if there is no text.
    std::wstring Description() const;

    void SetFont(HFONT font, UINT dpi);
    void SetOptions(const TextOptions& options) { ApplyOptions(sci_, options); }
    /// Takes over the colors of the theme.
    void ApplyTheme();
    /// In points, added to the size of the font.
    int Zoom() const { return static_cast<int>(sci_(SCI_GETZOOM)); }
    void SetZoom(int points) { sci_(SCI_SETZOOM, static_cast<uptr_t>(points)); }
    void Move(const RECT& area);

    /// Handles a notification of the control.
    void OnNotify(const NMHDR& header);

private:
    static LRESULT CALLBACK EditorProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                       DWORD_PTR self);

    void SetText();
    void UpdateMargins();
    void HighlightBraces();
    void HighlightSelectedWord();

    HWND editor_ = nullptr;
    HWND message_ = nullptr; ///< In place of the editor if there is no text.
    Sci sci_;
    int pointSize_ = 9;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    std::wstring path_; ///< Empty if nothing is shown.
    TextFile file_;     ///< Its text is only in the control.
    Language language_ = Language::None;
};
