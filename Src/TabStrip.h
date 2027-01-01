#pragma once

#include <windows.h>

#include <string>
#include <vector>

/// Tabs below or above a pane, drawn as in Visual Studio and ClipWatch. The parent gets WM_COMMAND with the
/// code kChanged after a click on another tab; it then shows the page.
class TabStrip {
public:
    static constexpr int kChanged = 1;
    /// After a right click on a tab, see Pressed(). GetMessagePos() tells where.
    static constexpr int kMenu = 2;
    /// The mouse has dragged a tab out of the strip and dropped it, see Pressed(). GetMessagePos() tells where.
    static constexpr int kDropped = 3;
    /// After a double click on a tab, see AllowDoubleClicks() and Pressed(), and after one with Ctrl.
    static constexpr int kMaximize = 4;
    static constexpr int kFloat = 5;

    static bool Register(HINSTANCE instance);
    bool Create(HWND parent, int id, std::vector<std::wstring> captions);
    HWND Handle() const { return hwnd_; }

    /// Keeps the active one, if it is still there, by its index.
    void SetCaptions(std::vector<std::wstring> captions);
    /// The strip is above its page, not below it.
    void PlaceAbove() { above_ = true; }
    /// Lets the user drag a tab out of the strip.
    void AllowDragging() { draggable_ = true; }
    void AllowDoubleClicks() { doubleClicks_ = true; }

    int Active() const { return active_; }
    /// The one that the last notification but kChanged is about.
    int Pressed() const { return pressed_; }
    /// Sends nothing to the parent.
    void SetActive(int index);

    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme() { InvalidateRect(hwnd_, nullptr, TRUE); }
    /// For the current font, in pixels.
    int Height() const;
    /// What all captions need, in pixels.
    int Width() const;

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void Paint(HDC dc) const;
    std::vector<int> TabWidths(HDC dc) const;
    std::vector<RECT> TabRects(HDC dc) const;
    int TabAt(POINT point) const;
    void SetHot(int index);
    void Notify(int code) const;
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    std::vector<std::wstring> captions_;
    int active_ = 0;
    int hot_ = -1; ///< Under the mouse, or -1.
    int pressed_ = -1;
    bool above_ = false;
    bool draggable_ = false;
    bool doubleClicks_ = false;
    bool dragging_ = false; ///< The mouse has left the strip with a tab.
};
