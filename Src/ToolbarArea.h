#pragma once

#include <windows.h>

#include <optional>
#include <vector>

/// The toolbars from left to right and from top to bottom, each one once, also those that are hidden. A row of the user can
/// need several lines of a narrow window.
using BarRows = std::vector<std::vector<size_t>>;

/// What a toolbar needs, in pixels with its grip.
struct BarSize {
    bool shown = false;
    int wanted = 0; ///< If there is less, it goes to the next line.
    int full   = 0; ///< More is of no use.
};

struct BarPlace {
    bool shown  = false;
    size_t line = 0;
    int left    = 0;
    int width   = 0; ///< Less than wanted only for one that is alone in its line.
};

/// Where the user has dropped a toolbar.
struct BarDrop {
    size_t bar    = 0;
    size_t beside = 0;     ///< Another one, or itself.
    bool after    = false; ///< On the right of that one or below it, otherwise on the left or above.
    bool alone    = false; ///< In a row of its own.

    bool operator==(const BarDrop&) const = default;
};

/// The place of each toolbar.
///
/// @param reserved  At the right end of the first line.
std::vector<BarPlace> ArrangeBars(const BarRows& rows, const std::vector<BarSize>& sizes, int width, int reserved);

/// The rows after a drop.
BarRows MoveBar(BarRows rows, const BarDrop& drop);

/// Several toolbars below the menu bar, which the user drags by their grips, and one without a grip at the right end of the
/// first line. Their messages go to the parent of the area.
class ToolbarArea {
public:
    /// Code of WM_COMMAND: the user has dropped a toolbar, see Dropped().
    static constexpr int kDropped = 1;

    static bool Register(HINSTANCE instance);
    /// @param count  With the one that has no grip, which is the last one.
    bool Create(HWND parent, int id, size_t count);
    HWND Handle() const { return hwnd_; }
    HWND Bar(size_t index) const { return bars_[index]; }
    const std::vector<HWND>& Bars() const { return bars_; }
    bool Has(HWND window) const;
    const BarDrop& Dropped() const { return dropped_; }

    void SetDpi(UINT dpi) { dpi_ = dpi; }
    void ApplyTheme();
    int GripWidth() const { return Scale(9); }
    int Height() const { return height_; }

    /// At the top of the parent, over its whole width.
    ///
    /// @param places  Of the toolbars with a grip.
    /// @param last    Width of the other one.
    void Place(const std::vector<BarPlace>& places, int last);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void Paint(HDC dc) const;
    RECT GripRect(size_t bar) const;
    std::optional<size_t> GripAt(POINT point) const;
    BarDrop DropAt(POINT point) const;
    void ShowMarker(const BarDrop& drop);
    void Cancel();
    void WaitForDrop();
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND hwnd_   = nullptr;
    HWND marker_ = nullptr; ///< A line where the toolbar would be dropped.
    std::vector<HWND> bars_;
    std::vector<BarPlace> places_;
    UINT dpi_       = USER_DEFAULT_SCREEN_DPI;
    int lineHeight_ = 1;
    int height_     = 0;
    std::optional<size_t> pressed_; ///< The toolbar whose grip the mouse holds.
    POINT start_{};
    std::optional<BarDrop> drop_;   ///< While it is dragged.
    BarDrop dropped_;
};
