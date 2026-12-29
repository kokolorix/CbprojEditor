#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

#include "BuildMessage.h"
#include "BuildTimeline.h"
#include "CodeStyles.h"
#include "FindBar.h"
#include "OutputColors.h"
#include "TextSearch.h"

/// The pane with what a build writes. OutputColors tells the colors of its lines.
///
/// Above it is the same search bar as for a file. It can show the lines of a single project, and then the search is only in
/// these. The parent gets the commands below in HIWORD(wParam) of WM_COMMAND, with the ID of the control.
class BuildOutput : private FindBar::Owner {
public:
    static constexpr int kGo          = 1; ///< Enter or a double click on a line.
    static constexpr int kShowAll     = 2; ///< The user wants to see all projects again.
    static constexpr int kFindToggled = 3; ///< The search bar was opened or closed.

    static bool Register(HINSTANCE instance);
    bool Create(HWND parent, int id);
    HWND Handle() const { return hwnd_; }
    bool HasFocus() const { return IsChild(hwnd_, GetFocus()) != FALSE; }
    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();
    /// Also for the lines that are there already.
    void SetColors(OutputColors colors);
    const OutputColors& Colors() const { return colors_; }
    void Move(const RECT& area);

    void Clear();
    /// Shows the end, unless the user has gone up to read something or sees only a part of the lines.
    void Append(const std::wstring& text);

    /// Shows only its lines and goes to the first error if it has failed, otherwise to the last line.
    void ShowProject(const BuildTimeline::Project& project);
    /// The line with the caret stays in view.
    void ShowAll();

    /// Opens or closes the search bar, without the focus.
    void SetFindVisible(bool visible);
    bool FindVisible() const { return findVisible_; }
    /// With the focus; a selection within one line becomes the text to search for.
    void ShowFind();
    void FindNext(bool forward);
    /// Escape goes back by one step. Returns false if there is none.
    bool OnEscape();

    /// What the line with the caret is about.
    std::optional<BuildMessage> MessageAtCaret() const;

private:
    struct LineInfo {
        std::wstring project; ///< Its number; empty for a line of the whole build.
        OutputKind kind = OutputKind::Text;
        bool error = false;   ///< Names an error, whatever the rules for the colors say.
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK EditorProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void OnQueryChanged() override;
    void OnFindNext(bool forward) override { FindNext(forward); }
    void OnCloseFind() override { CloseFind(); }

    bool CreateControls();
    void Layout();
    void Notify(int code) const;
    void ShowMenu(POINT point);
    void CloseFind();
    std::wstring Line(sptr_t line) const;
    void ApplyColors();
    void ReadLines(sptr_t first);
    std::optional<sptr_t> LastLine() const;
    bool InProject(sptr_t line) const;
    bool LinesFiltered() const;
    void Search();
    void UpdateFilter();
    void UpdateStatus();
    void GoToLine(sptr_t line, bool atEnd);

    HWND hwnd_ = nullptr;
    HWND editor_ = nullptr;
    Sci sci_;
    FindBar find_;
    TextSearch search_;
    int pointSize_ = 9;
    OutputColors colors_;
    OutputMatcher matcher_;
    std::vector<LineInfo> lines_; ///< Of the whole text.
    std::wstring project_;        ///< The number of the only project shown; empty for all.
    std::wstring projectName_;
    bool findVisible_ = false;
    bool filtered_ = false;       ///< Some lines are hidden.
    sptr_t shownLines_ = 0;       ///< Then so many are not.
};
