#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "CodeStyles.h"
#include "FindBar.h"
#include "MiniMap.h"
#include "TextFile.h"

/// Shows the content of a file with Scintilla, or the reason why it cannot be shown. Read-only for
/// now; the encoding and the line ends of the file are kept for writing it back later.
///
/// As in ClipWatch there is a search bar above the text, and a minimap on the right. Dragging the left
/// edge of the minimap changes its width.
class FileView : private FindBar::Owner {
public:
    /// The parent gets WM_COMMAND with this code when the search bar was opened or closed.
    static constexpr int kFindToggled = 1;
    /// And with this one when the selection or the zoom has changed.
    static constexpr int kStatusChanged = 2;

    static constexpr int kMinMiniMapWidth = 30; ///< At 96 DPI, as all widths of the minimap.
    static constexpr int kMaxMiniMapWidth = 300; ///< There the text is about as large as in the editor.

    static constexpr int kMinZoom = -10; ///< In points, as Scintilla limits it.
    static constexpr int kMaxZoom = 60;

    /// Registers the window classes, also those of Scintilla; once, before the first Create().
    static bool Register(HINSTANCE instance);
    /// After the last window is gone.
    static void Unregister();

    bool Create(HWND parent, int id);
    HWND Handle() const { return hwnd_; }

    /// Reads the file and shows it, unless it is the one that is shown already. An open search goes
    /// on in the new file.
    void Show(const std::wstring& path);
    /// Shows a text of the file that is not saved yet. If the file is shown already, the place in it
    /// stays.
    void Show(const std::wstring& path, const std::string& bytes);
    /// Shows the reason why there is no file, under a title that stands for its path.
    void ShowProblem(const std::wstring& title, const std::wstring& problem);
    /// Selects the place and scrolls to it.
    void Reveal(const TextPosition& position);
    /// Hides the view.
    void Clear();
    bool Visible() const { return !path_.empty(); }
    /// False as well if the file cannot be shown.
    bool HasText() const { return Visible() && file_.error.empty(); }
    /// Language, encoding and line ends for the status bar; empty if there is no text.
    std::wstring Description() const;
    /// Line and column of the caret or of the selection, and how much is selected; empty if there is
    /// no text.
    std::wstring SelectionText() const;

    void SetFont(HFONT font, UINT dpi);
    void SetOptions(const TextOptions& options);
    /// Takes over the colors of the theme.
    void ApplyTheme();
    /// In points, added to the size of the font.
    int Zoom() const { return static_cast<int>(sci_(SCI_GETZOOM)); }
    void SetZoom(int points) { sci_(SCI_SETZOOM, static_cast<uptr_t>(points)); }
    /// Relative to the size without zoom.
    int ZoomPercent() const;
    /// Opens a menu above the point, in screen coordinates.
    void ShowZoomMenu(POINT point);
    void Move(const RECT& area);

    /// Shown instead of the vertical scroll bar.
    void SetMiniMap(bool show);
    void SetMiniMapWidth(int width);
    int MiniMapWidth() const { return miniMapWidth_; }

    /// Opens the search bar; a selection within one line becomes the text to search for.
    void ShowFind();
    void HideFind();
    bool FindVisible() const { return findVisible_; }
    /// Selects the next or the previous match; opens the search bar if there is nothing to search for.
    void FindNext(bool forward);

private:
    using Range = std::pair<sptr_t, sptr_t>; ///< Positions of the start and the end.

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK EditorProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                       DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void OnNotify(const NMHDR& header);

    void OnQueryChanged() override;
    void OnFindNext(bool forward) override { FindNext(forward); }
    void OnCloseFind() override { HideFind(); }

    bool CreateControls();
    void Layout();
    void SetFile(const std::wstring& path, TextFile file);
    void SetText();
    void UpdateMargins();
    void NotifyStatus() const;
    sptr_t CharactersBefore(sptr_t position) const;
    void HighlightBraces();
    void HighlightSelectedWord();

    void Search();
    void ClearSearch();
    void SelectMatch(size_t index);
    void UpdateFindStatus();
    void UpdateLineFilter();
    void ToggleFilter(sptr_t line);
    void HideUnmatchedLines();
    std::string TextOf(sptr_t start, sptr_t end) const;
    void CopyVisibleLines() const;

    bool OnMiniMapEdge(POINT point) const;
    void DragMiniMapEdge(int x);
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND hwnd_ = nullptr;
    HWND editor_ = nullptr;
    HWND message_ = nullptr; ///< In place of the editor if there is no text.
    Sci sci_;
    FindBar find_;
    MiniMap miniMap_;
    int pointSize_ = 9;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    std::wstring path_; ///< Empty if nothing is shown.
    TextFile file_;     ///< Its text is only in the control.
    std::optional<size_t> unsaved_; ///< Hash of the text if it does not come from the disk.
    Language language_ = Language::None;

    bool findVisible_ = false;
    bool invalidRegex_ = false;
    bool linesFiltered_ = false; ///< Lines without a match are hidden.
    bool filterPaused_ = false;  ///< All lines are shown after a double click, although the filter is on.
    std::vector<Range> matches_; ///< In the order of the text.
    size_t current_ = 0;         ///< The selected match, or one that does not exist.
    sptr_t shownLines_ = 0;      ///< Left by the filter.

    bool miniMapVisible_ = true;
    int miniMapWidth_ = 60;
    RECT miniMapEdge_{};         ///< Where the mouse changes the width.
    bool resizing_ = false;      ///< The mouse drags it.
    int resizeOffset_ = 0;       ///< Cursor to edge, in pixels.
};
