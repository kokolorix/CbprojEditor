#pragma once

#include <windows.h>

#include <string>

/// A window of its own for a panel or a file, above the main window. What is in it stays controlled by the main window: that one
/// moves its controls into the window, and gets their messages from here.
class FloatingPanel {
public:
    class Owner {
    public:
        /// The size or the DPI has changed.
        virtual void OnFloatLayout(FloatingPanel& window) = 0;
        /// The user begins to move it.
        virtual void OnFloatMoving(FloatingPanel& window) = 0;
        /// It was moved, or got another size, and the user has released the mouse.
        virtual void OnFloatMoved(FloatingPanel& window) = 0;
        /// The user has closed it. The window is still there.
        virtual void OnFloatClosed(FloatingPanel& window) = 0;
        /// The user has double-clicked the title with Ctrl. The window may be destroyed in here.
        virtual void OnFloatDocked(FloatingPanel& window) = 0;
        /// It has become active, and no control in it had the focus before.
        virtual void OnFloatFocus(FloatingPanel& window) = 0;
        /// The splitter is dragged there, in pixels from the left edge.
        virtual void OnFloatSplitter(FloatingPanel& window, int left) = 0;

    protected:
        ~Owner() = default;
    };

    FloatingPanel() = default;
    ~FloatingPanel() { Destroy(); }
    FloatingPanel(const FloatingPanel&) = delete;
    FloatingPanel& operator=(const FloatingPanel&) = delete;

    static bool Register(HINSTANCE instance);
    /// Not visible yet.
    ///
    /// @param bounds  Of the window on the screen, in pixels.
    bool Create(HWND main, const wchar_t* title, const RECT& bounds, Owner& owner);
    /// The controls that the main window still needs have to be back there before.
    void Destroy();
    HWND Handle() const { return hwnd_; }
    void SetTitle(const std::wstring& title);

    /// Of the monitor that it is on.
    UINT Dpi() const { return dpi_; }
    HFONT Font() const { return font_; }
    /// Of the window when it is not maximized, on the screen.
    RECT Bounds() const;
    /// Between two of its controls; empty for none.
    void SetSplitter(const RECT& splitter);
    void ApplyTheme();

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void UpdateFont();

    HWND hwnd_ = nullptr;
    HWND main_ = nullptr;
    Owner* owner_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    HFONT font_ = nullptr;
    HWND focus_ = nullptr; ///< What had the focus when another window became active.
    RECT splitter_{};
    int dragOffset_ = 0; ///< Cursor to splitter edge while dragging.
};
