#pragma once

#include <windows.h>

#include <string>
#include <vector>

/// The tabs above the file, one for each open document, as in Visual Studio. If there is no room for all of them, the
/// mouse wheel scrolls them, and the arrow at the end has a list of all. The preview is apart from them on the right.
class DocumentTabs {
public:
    class Owner {
    public:
        virtual void OnTabSelected(size_t index) = 0;
        virtual void OnTabClosed(size_t index) = 0;
        /// With the arrow on the preview, or by dragging it to the others.
        virtual void OnTabKept(size_t index) = 0;
        /// After a double click, and after one with Ctrl.
        virtual void OnTabMaximized(size_t index) = 0;
        virtual void OnTabFloated(size_t index) = 0;
        /// The mouse has dragged it to the place of another one.
        virtual void OnTabMoved(size_t from, size_t to) = 0;
        /// @param point  In screen coordinates.
        virtual void OnTabMenu(size_t index, POINT point) = 0;

    protected:
        ~Owner() = default;
    };

    struct Tab {
        std::wstring name;
        std::wstring tip;
        bool preview = false; ///< In italics on the right; only the last one can be it.

        bool operator==(const Tab&) const = default;
    };

    static bool Register(HINSTANCE instance);
    /// Hidden at first.
    bool Create(HWND parent, int id, Owner& owner);
    ~DocumentTabs();
    HWND Handle() const { return hwnd_; }

    /// @param active  Is scrolled into view if it is another one than before; beyond the last one for none.
    void Set(std::vector<Tab> tabs, size_t active);

    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();
    /// For the current font, in pixels.
    int Height() const;

private:
    static constexpr size_t kNone = static_cast<size_t>(-1);
    static constexpr size_t kMore = static_cast<size_t>(-2); ///< The arrow.
    enum class Part { Name, Keep, Cross };
    struct Hit {
        size_t tab = kNone;
        Part part = Part::Name;

        bool operator==(const Hit&) const = default;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void Measure();
    /// Whether the last tab is one.
    bool HasPreview() const { return !tabs_.empty() && tabs_.back().preview; }
    bool HasMore() const;
    int PreviewWidth() const;
    int RoomForTabs() const;
    void ScrollTo(int scroll);
    void ScrollIntoView(size_t index);
    RECT TabRect(size_t index) const;
    RECT CrossRect(const RECT& tab) const;
    RECT KeepRect(const RECT& tab) const;
    RECT MoreRect() const;
    Hit HitAt(POINT point) const;
    void SetHot(Hit hit);
    void Drag(POINT point);
    void ShowList();
    void Paint(HDC dc) const;
    void PaintTab(HDC dc, size_t index) const;
    void PaintCross(HDC dc, const RECT& cross, COLORREF color) const;
    void PaintKeep(HDC dc, const RECT& keep, COLORREF color) const;
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    Owner* owner_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND tips_ = nullptr;
    HFONT font_ = nullptr;
    HFONT italic_ = nullptr; ///< Made from it.
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    std::vector<Tab> tabs_;
    size_t active_ = kNone;
    std::vector<int> ends_; ///< Of the tabs from the left without scrolling and without the preview, in pixels.
    int previewWidth_ = 0;  ///< If there is room for it.
    int scroll_ = 0;
    Hit hot_;
    Hit pressed_;           ///< With the left button.
    Part clicked_ = Part::Name; ///< Of the last press, for a double click.
    size_t middle_ = kNone; ///< Pressed with the middle button.
    int pressedX_ = 0;
    bool dragging_ = false;
};
