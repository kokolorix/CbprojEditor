#pragma once

#include <windows.h>

#include <cstddef>
#include <string>
#include <vector>

#include "Debugger.h"

/// The calls of all threads in one picture, as in Visual Studio: a box for the calls that several threads have in common, and
/// above it one for each way in which they go on. What was called last is at the top.
///
/// The parent gets WM_COMMAND with the codes below in HIWORD(wParam) and the ID of the control.
class ParallelStacks {
public:
    static constexpr int kSelect = 1; ///< The user has chosen SelectedThread() and SelectedFrame().
    static constexpr int kGo     = 2; ///< Likewise with a double click, to go to its source.

    static bool Register(HINSTANCE instance);
    bool Create(HWND parent, int id);
    HWND Handle() const { return hwnd_; }
    bool HasFocus() const { return GetFocus() == hwnd_; }
    void Move(const RECT& area);
    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();

    void Show(std::vector<debug::Thread> threads, std::vector<std::vector<debug::Frame>> stacks);
    void Clear();
    /// What the pane of the debugger shows, which is marked here.
    void SetCurrent(size_t thread, size_t frame);
    /// While the program runs, all is gray and cannot be chosen.
    void SetRunning(bool running);
    void ShowExternalCode(bool show);

    size_t SelectedThread() const { return thread_; }
    size_t SelectedFrame() const { return frame_; }

private:
    /// A line of a thread: one call, or several ones without source if those are not shown.
    struct Call {
        std::wstring text;
        size_t first = 0; ///< In the stack of the thread, the innermost one.
        size_t last  = 0;
        bool external = false;
    };
    struct Box {
        std::vector<size_t> threads;
        size_t level = 0; ///< Of its outermost call in each of the threads.
        size_t count = 0; ///< Of the calls.
        std::vector<size_t> above;
        RECT area{};      ///< In the picture.
    };
    struct Place {
        size_t box = 0;
        size_t row = 0; ///< 0 is the title, 1 the innermost call.
        bool operator==(const Place&) const = default;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void Build();
    /// Returns the boxes that lie on the ones below.
    std::vector<size_t> AddBoxes(const std::vector<size_t>& threads, size_t level);
    void Arrange();
    int Width(size_t box) const;
    int Put(size_t box, int left, int bottom);
    void Paint(HDC dc) const;
    void PaintBox(HDC dc, const Box& box) const;
    std::wstring Title(const Box& box) const;
    std::wstring ThreadText(size_t thread) const;
    std::wstring TipText(const Place& place) const;
    const Call& CallAt(const Box& box, size_t row) const;
    bool IsCurrent(const Box& box) const;
    /// Returns false if there is nothing.
    bool Find(POINT point, Place& place) const;
    void Choose(const Place& place, size_t thread, int code);
    void ShowMenu(POINT point);
    void UpdateScrollBars();
    void Scroll(int x, int y);
    void OnScroll(int bar, int code);
    void Zoom(int percent, POINT point);
    void ShowCurrent();
    void MakeFont();
    void Notify(int code) const;
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_) * zoom_, USER_DEFAULT_SCREEN_DPI * 100); }

    HWND hwnd_ = nullptr;
    HWND tips_ = nullptr;
    HFONT font_ = nullptr;   ///< Belongs to the main window.
    HFONT zoomed_ = nullptr; ///< Belongs to this.
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    int zoom_ = 100;
    int row_ = 20;
    SIZE size_{};
    POINT offset_{};
    std::vector<debug::Thread> threads_;
    std::vector<std::vector<debug::Frame>> stacks_;
    std::vector<std::vector<Call>> calls_; ///< Of each thread, the outermost first.
    std::vector<Box> boxes_;
    std::vector<size_t> lowest_;
    size_t thread_ = 0;
    size_t frame_ = 0;
    bool external_ = true;
    bool running_ = false;
    bool panning_ = false;
    bool updating_ = false; ///< The scroll bars, which changes the size.
    POINT grabbed_{};
    bool hasHot_ = false;
    Place hot_;
    std::wstring tip_;
};
