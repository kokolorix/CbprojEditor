#pragma once

#include <windows.h>
#include <commctrl.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "ReferenceSearch.h"
#include "Settings.h"

/// The pane with the references to a symbol, as in Visual Assist: a tree of projects, files and lines, and above it a
/// filter and the choice of what to show.
///
/// The parent gets the commands below in HIWORD(wParam) of WM_COMMAND, with the ID of the control.
class ReferencesView {
public:
    static constexpr int kGo      = 1; ///< To Selected().
    static constexpr int kRefresh = 2; ///< The user wants to search again.
    static constexpr int kClose   = 3;
    static constexpr int kOptions = 4; ///< The user has changed Options().

    static bool Register(HINSTANCE instance);
    /// Hidden at first.
    bool Create(HWND parent, int id, const ReferenceOptions& options);
    HWND Handle() const { return hwnd_; }
    bool HasFocus() const { return IsChild(hwnd_, GetFocus()) != FALSE; }
    void SetFont(HFONT font, UINT dpi);
    void SetIcons(HIMAGELIST icons);
    void ApplyTheme();
    void Move(const RECT& area);
    const ReferenceOptions& Options() const { return options_; }

    /// While a search runs.
    ///
    /// @param keep  What was there before stays until the result comes.
    void ShowSearching(const symbols::Subject& subject, bool keep);
    /// @param complete  Otherwise the index has not read all files yet.
    void Show(std::vector<ReferenceSearch::File> files, bool complete);
    /// In place of a result.
    void ShowProblem(const std::wstring& text);
    const symbols::Subject& Subject() const { return subject_; }

    struct Selection {
        std::filesystem::path path;
        const symbols::Reference* reference = nullptr; ///< Without one it is only the file.
    };
    std::optional<Selection> Selected() const;
    /// Selects the next line, or the first one after the last, and tells kGo.
    void Next(bool forward);
    /// Clears the filter. Returns false if there is none.
    bool OnEscape();

private:
    enum Id { kPrevious = 100, kNext, kAgain, kFilter, kUncertain, kTexts, kStatus, kCloseButton, kTree };

    /// In the tree; a project has no file, and a file has no reference.
    struct Node {
        const ReferenceSearch::File* file = nullptr;
        const symbols::Reference* reference = nullptr;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    static LRESULT CALLBACK TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    bool CreateControls();
    void Layout();
    void OnCommand(int id, int code);
    LRESULT OnNotify(NMHDR& header);
    LRESULT OnCustomDraw(const NMTVCUSTOMDRAW& draw) const;
    void ShowMenu(POINT point);
    void Copy() const;
    void Notify(int code) const;

    void Fill();
    void ShowCount();
    void Clear();
    void SetStatus(const std::wstring& text, bool problem);
    std::wstring FilterText() const;
    int RowHeight() const;
    int TextWidth(int id) const;
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND hwnd_ = nullptr;
    HWND edit_ = nullptr;
    HWND status_ = nullptr;
    HWND tree_ = nullptr;
    HWND tips_ = nullptr;
    HFONT font_ = nullptr; ///< Belongs to the main window.
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    ReferenceOptions options_;
    symbols::Subject subject_;
    std::vector<ReferenceSearch::File> files_;
    std::vector<Node> nodes_;       ///< lParam of an item is the index.
    std::vector<HTREEITEM> lines_;  ///< The items with a reference, from top to bottom.
    size_t all_ = 0;
    size_t shown_ = 0;
    size_t shownFiles_ = 0;
    bool complete_ = true;
    bool searched_ = false; ///< There is a result.
    bool problem_ = false;
};
