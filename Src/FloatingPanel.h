#pragma once

#include <windows.h>

#include "SidePages.h"

/// A window of its own for a panel, above the main window. What is in it stays controlled by the main window: that one
/// moves its controls into the window, and gets their messages from here.
class FloatingPanel {
public:
    class Owner {
    public:
        /// The size or the DPI has changed.
        virtual void OnFloatLayout(Panel panel) = 0;
        /// It was moved, or got another size, and the user has released the mouse.
        virtual void OnFloatMoved(Panel panel) = 0;
        /// The user has closed it. The window is still there.
        virtual void OnFloatClosed(Panel panel) = 0;
        /// The user has double-clicked the title. The window may be destroyed in here.
        virtual void OnFloatDocked(Panel panel) = 0;
        /// It has become active, and no control in it had the focus before.
        virtual void OnFloatFocus(Panel panel) = 0;
        /// The splitter is dragged there, in pixels from the left edge.
        virtual void OnFloatSplitter(Panel panel, int left) = 0;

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
    bool Create(HWND main, Panel panel, const wchar_t* title, const RECT& bounds, Owner& owner);
    /// The controls of the main window have to be back there before.
    void Destroy();
    HWND Handle() const { return hwnd_; }

    /// Of the monitor that it is on.
    UINT Dpi() const { return dpi_; }
    HFONT Font() const { return font_; }
    /// Of the window when it is not maximized, on the screen.
    RECT Bounds() const;
    /// Between two controls of the panel; empty for none.
    void SetSplitter(const RECT& splitter);
    void ApplyTheme();

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void UpdateFont();

    HWND hwnd_ = nullptr;
    HWND main_ = nullptr;
    Owner* owner_ = nullptr;
    Panel panel_ = Panel::Projects;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    HFONT font_ = nullptr;
    HWND focus_ = nullptr; ///< What had the focus when another window became active.
    RECT splitter_{};
    int dragOffset_ = 0; ///< Cursor to splitter edge while dragging.
};
