#pragma once

#include <windows.h>
#include <commctrl.h>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "Debugger.h"

/// The pane of the debugger: on the left the threads and the calls that led to where the program is stopped, on the right the
/// variables there and the expressions that the user watches.
///
/// The parent gets the commands below in HIWORD(wParam) of WM_COMMAND, with the ID of the control.
class DebugView {
public:
    static constexpr int kSelect  = 1; ///< The user has chosen SelectedThread() and SelectedFrame().
    static constexpr int kGo      = 2; ///< Likewise with a double click, to go to its source.
    static constexpr int kExpand  = 3; ///< The content of Expanding() is wanted.
    static constexpr int kWatches = 4; ///< The user has changed Watches().
    static constexpr int kClose   = 5;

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
    /// While the program runs, what was there last stays in gray.
    void ShowRunning();
    /// Without a program.
    void ShowEnded(const std::wstring& text, bool problem);

    size_t SelectedThread() const { return thread_; }
    size_t SelectedFrame() const { return frame_; }
    size_t Expanding() const { return expanding_; }
    unsigned Generation() const { return generation_; }
    const std::vector<std::wstring>& Watches() const { return watches_; }
    void AddWatch(const std::wstring& expression);
    /// Clears the field for a watch. Returns false if it is empty.
    bool OnEscape();

private:
    enum Id { kThreads = 100, kStatus, kWatch, kCloseButton, kFrames, kVariables };

    /// In the tree.
    struct Node {
        debug::Variable variable;
        std::wstring path;       ///< The names from the top, so that it is found again after a step.
        std::wstring expression; ///< For a watch; empty if there is none.
        bool changed = false;    ///< Since the program was stopped the last time.
        bool filled = false;     ///< Its children are there, or were asked for.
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
    void ShowMenu(POINT point);
    void Notify(int code) const;

    void Insert(HTREEITEM parent, std::vector<debug::Variable> variables);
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
    HWND frames_ = nullptr;
    HWND variables_ = nullptr;
    HWND tips_ = nullptr;
    HFONT font_ = nullptr; ///< Belongs to the main window.
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    std::vector<std::wstring> watches_;
    std::vector<debug::Frame> stack_;
    size_t thread_ = 0;
    size_t frame_ = 0;
    std::vector<Node> nodes_;           ///< lParam of an item is the index.
    std::map<size_t, HTREEITEM> items_; ///< By the ID of the variable, as long as it has no children yet.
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
    int share_ = 40;                    ///< Of the calls, in percent of the width.
    bool dragging_ = false;
};
