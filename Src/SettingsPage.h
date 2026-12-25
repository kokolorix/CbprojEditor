#pragma once

#include <windows.h>

#include <string>
#include <vector>

/// The settings as a page of cards in the style of Windows 11, taken over from ClipWatch. It covers
/// the client area of its owner; the back button, Escape, Backspace, Alt+Left and the back button of
/// the mouse close it.
///
/// The page has no state of its own: every card stands for commands of the owner's menu. It shows
/// what the menu shows (checked, grayed, the text of the chosen item) and sends the commands to the
/// owner, which updates the menu, saves the settings and calls Refresh().
class SettingsPage {
public:
    SettingsPage() = default;
    ~SettingsPage();
    SettingsPage(const SettingsPage&) = delete;
    SettingsPage& operator=(const SettingsPage&) = delete;

    /// Opens the page, or brings it to the front.
    void Show(HWND owner);
    /// If it is open.
    void Close();
    /// Follows the owner after it was moved, resized or got another DPI.
    void Place();
    /// Shows the menu's state and the colors of the theme again.
    void Refresh();

private:
    enum class Part { Back, Card, Option };
    /// Something that reacts to a click. A card's rectangle is in the scrolled content.
    struct Hit {
        Part part = Part::Card;
        int card = -1;
        int option = -1; ///< Index into the card's commands.
        RECT rect{};
    };
    struct Heading {
        const wchar_t* text;
        RECT rect;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    bool OnKey(WPARAM key);

    void CreateFonts();
    void DeleteFonts();
    void Layout();
    void Paint(HDC dc);
    void PaintCard(HDC dc, int card);
    void PaintOption(HDC dc, const Hit& hit);
    void DrawLine(HDC dc, const std::wstring& text, RECT area, HFONT font, COLORREF color, UINT format) const;

    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }
    RECT ScrollArea() const;
    RECT HitRect(int hit) const; ///< In client coordinates.
    int HitAt(POINT point) const;
    int Find(Part part, int card, int option = -1) const;
    bool Enabled(const Hit& hit) const;
    bool IsEnabled(UINT command) const;
    bool IsChecked(UINT command) const;
    std::wstring Label(UINT command) const;
    int MaxScroll() const;
    void SetScroll(int scroll);
    void ScrollIntoView(int hit);
    void MoveFocus(int step);
    void Activate(int hit);
    void Invalidate() const { InvalidateRect(hwnd_, nullptr, FALSE); }

    HWND owner_ = nullptr;
    HWND hwnd_ = nullptr; ///< Null while the page is closed.
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    std::vector<bool> expanded_; ///< For each card.
    std::vector<Heading> headings_;
    std::vector<Hit> hits_; ///< The back button is the first.
    int contentHeight_ = 0;
    int scroll_ = 0;
    int hot_ = -1; ///< This and the next two are indexes into hits_.
    int pressed_ = -1;
    int focus_ = -1;

    HFONT titleFont_ = nullptr;
    HFONT groupFont_ = nullptr;
    HFONT font_ = nullptr;
    HFONT smallFont_ = nullptr;
    HFONT iconFont_ = nullptr;
    HFONT smallIconFont_ = nullptr;
};
