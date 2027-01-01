#pragma once

#include <windows.h>
#include <commctrl.h>

#include <array>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "Debugger.h"
#include "ParallelStacks.h"
#include "TabStrip.h"

/// The pane of the debugger: on the left the calls that led to where the program is stopped, those of all threads in one
/// picture or the breakpoints, on the right the variables there and the expressions that the user watches.
///
/// The parent gets the commands below in HIWORD(wParam) of WM_COMMAND, with the ID of the control.
class DebugView {
public:
    static constexpr int kSelect  = 1; ///< The user has chosen SelectedThread() and SelectedFrame().
    static constexpr int kGo      = 2; ///< Likewise with a double click, to go to its source.
    static constexpr int kExpand  = 3; ///< The content of Expanding() is wanted.
    static constexpr int kWatches = 4; ///< The user has changed Watches().
    static constexpr int kClose   = 5;
    static constexpr int kExternal = 6;         ///< The user wants the other value of ShowExternalCode().
    static constexpr int kStacks   = 7;         ///< ShowStacks() is wanted.
    static constexpr int kGoBreakpoint = 8;     ///< To SelectedBreakpoint(), and likewise the next one.
    static constexpr int kRemoveBreakpoint = 9;
    static constexpr int kRemoveBreakpoints = 10;

    /// In the list of them.
    struct BreakpointRow {
        debug::Breakpoint place;
        std::wstring state;
        bool operator==(const BreakpointRow&) const = default;
    };

    static bool Register(HINSTANCE instance);
    /// Hidden at first.
    bool Create(HWND parent, int id, std::vector<std::wstring> watches);
    HWND Handle() const { return hwnd_; }
    bool HasFocus() const { return IsChild(hwnd_, GetFocus()) != FALSE; }
    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();
    void Move(const RECT& area);

    void ShowPaused(const debug::Paused& paused);
    void ShowChildren(const debug::Children& children);
    void ShowStacks(debug::Stacks stacks);
    /// Whether the stacks of all threads are to be seen.
    bool WantsStacks() const;
    void ShowBreakpoints(std::vector<BreakpointRow> breakpoints);
    /// Otherwise there is one line for all calls without source that follow each other.
    void ShowExternalCode(bool show);
    /// While the program runs, what was there last stays in gray.
    void ShowRunning();
    /// Without a program.
    void ShowEnded(const std::wstring& text, bool problem);

    size_t SelectedThread() const { return thread_; }
    /// Nothing for a thread of which the user has chosen no call.
    std::optional<size_t> SelectedFrame() const { return anyFrame_ ? std::nullopt : std::optional(frame_); }
    std::optional<debug::Breakpoint> SelectedBreakpoint() const;
    size_t Expanding() const { return expanding_; }
    unsigned Generation() const { return generation_; }
    const std::vector<std::wstring>& Watches() const { return watches_; }
    void AddWatch(const std::wstring& expression);
    /// Clears the filter or the field for a watch. Returns false if both are empty.
    bool OnEscape();

private:
    enum Id { kThreads = 100, kExternalButton, kStatus, kFilter, kWatch, kCloseButton, kFrames, kBreakpoints, kVariables,
              kPages, kPicture };
    enum Page { kCallPage, kStackPage, kBreakpointPage, kPageCount };

    /// In the tree.
    struct Node {
        debug::Variable variable;
        std::wstring path;       ///< The names from the top, so that it is found again after a step.
        std::wstring expression; ///< For a watch; empty if there is none.
        bool changed = false;    ///< Since the program was stopped the last time.
        bool filled = false;     ///< Its children are there, or were asked for.
        bool open = false;       ///< By the user.
        std::vector<size_t> children;
        HTREEITEM item = nullptr; ///< If it is to be seen.
        bool shown = true;       ///< As the filter says.
        bool found = false;      ///< The filter has found something inside.
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    static LRESULT CALLBACK TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    bool CreateControls();
    void Layout();
    void OnCommand(int id, int code);
    LRESULT OnNotify(NMHDR& header);
    LRESULT OnDrawTree(const NMTVCUSTOMDRAW& draw) const;
    LRESULT OnDrawFrame(NMLVCUSTOMDRAW& draw) const;
    LRESULT OnFrames(NMHDR& header);
    LRESULT OnBreakpoints(NMHDR& header);
    void ShowMenu(POINT point);
    void ShowBreakpointMenu(POINT point);
    void Notify(int code) const;

    void FillFrames();
    void SelectFrameRow();
    void ShowPage();
    /// Returns their indexes in nodes_.
    std::vector<size_t> AddNodes(size_t above, std::vector<debug::Variable> variables);
    /// What is to be seen of them and of what is inside.
    void InsertItems(HTREEITEM parent, const std::vector<size_t>& nodes);
    void SetVariables(std::vector<debug::Variable> variables);
    /// All items anew, such as after a change of the filter.
    void FillVariables(bool keepPlace);
    void ApplyFilter();
    bool FilterNode(size_t index, bool above);
    void ClearVariables();
    void RemoveWatch(const std::wstring& expression);
    size_t IndexOf(HTREEITEM item) const;
    std::wstring CopyText(HTREEITEM item, int depth) const;
    void SetStatus(const std::wstring& text, bool problem);
    int RowHeight() const;
    RECT SplitterRect() const;
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND hwnd_ = nullptr;
    HWND threads_ = nullptr;
    HWND status_ = nullptr;
    HWND watch_ = nullptr;
    HWND filter_ = nullptr;
    HWND external_ = nullptr;
    HWND frames_ = nullptr;
    HWND breakpoints_ = nullptr;
    TabStrip pages_;
    ParallelStacks picture_;
    HWND variables_ = nullptr;
    HWND tips_ = nullptr;
    HFONT font_ = nullptr; ///< Belongs to the main window.
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    std::vector<std::wstring> watches_;
    std::vector<debug::Thread> threadData_;
    std::vector<debug::Frame> stack_;
    std::vector<std::pair<size_t, size_t>> rows_; ///< The first and the last call in each line.
    bool showExternal_ = true;
    std::vector<BreakpointRow> breakpointRows_;
    size_t thread_ = 0;
    size_t frame_ = 0;
    bool anyFrame_ = false;
    std::vector<Node> nodes_;           ///< lParam of an item is the index.
    std::vector<size_t> roots_;         ///< Those at the top.
    std::map<size_t, size_t> waiting_;  ///< The nodes by the ID of their variable, as long as they have no children yet.
    std::wstring filterText_;           ///< In lower case.
    std::set<std::wstring> open_;       ///< The paths of the nodes that the user has expanded.
    std::map<std::wstring, std::wstring> before_; ///< What the variables were, by their path.
    std::map<std::wstring, std::wstring> values_; ///< What they are.
    std::wstring function_;             ///< For which they are that.
    std::wstring top_;                  ///< The path of the variable that is to be the first visible one again.
    HTREEITEM topItem_ = nullptr;       ///< As soon as it is there.
    std::wstring added_;                ///< The path of a new watch.
    unsigned generation_ = 0;
    size_t expanding_ = 0;
    bool running_ = false;
    bool filling_ = false;              ///< The controls are changed here, not by the user.
    bool problem_ = false;
    std::array<int, kPageCount> shares_{40, 65, 40}; ///< Of the left side, in percent of the width.
    bool dragging_ = false;
};
