#pragma once

#include <windows.h>

#include <string>

/// The title above a maximized panel, with a button that docks it again. The parent gets WM_COMMAND with these codes.
class PanelTitle {
public:
    /// After a double click, or a click on the button.
    static constexpr int kDock = 1;
    /// After a double click with Ctrl.
    static constexpr int kFloat = 2;

    static bool Register(HINSTANCE instance);
    /// Not visible yet.
    bool Create(HWND parent, int id);
    HWND Handle() const { return hwnd_; }

    void SetText(const std::wstring& text);
    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme() { InvalidateRect(hwnd_, nullptr, TRUE); }
    /// For the current font, in pixels.
    int Height() const;

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void Paint(HDC dc) const;
    RECT ButtonRect() const;
    void Notify(int code) const;
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    std::wstring text_;
    bool hot_ = false;     ///< The mouse is over the button.
    bool pressed_ = false; ///< It was pressed there.
};
