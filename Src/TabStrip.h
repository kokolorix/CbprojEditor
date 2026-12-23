#pragma once

#include <windows.h>

#include <string>
#include <vector>

/// Tabs below a pane, drawn as in Visual Studio and ClipWatch. The parent gets WM_COMMAND with the
/// code kChanged after a click on another tab; it then shows the page.
class TabStrip {
public:
    static constexpr int kChanged = 1;

    static bool Register(HINSTANCE instance);
    bool Create(HWND parent, int id, std::vector<std::wstring> captions);
    HWND Handle() const { return hwnd_; }

    int Active() const { return active_; }
    /// Sends nothing to the parent.
    void SetActive(int index);

    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme() { InvalidateRect(hwnd_, nullptr, TRUE); }
    /// For the current font, in pixels.
    int Height() const;

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void Paint(HDC dc) const;
    std::vector<RECT> TabRects(HDC dc) const;
    int TabAt(POINT point) const;
    void SetHot(int index);
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    std::vector<std::wstring> captions_;
    int active_ = 0;
    int hot_ = -1; ///< Under the mouse, or -1.
};
