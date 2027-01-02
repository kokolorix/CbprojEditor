#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

/// The settings as a page of cards in the style of Windows 11, taken over from ClipWatch. It covers
/// the client area of its owner; the back button, Escape, Backspace, Alt+Left and the back button of
/// the mouse close it.
///
/// The list on the left has the sections, if the window is wide enough for it, and marks the one that the page shows. A
/// click scrolls to it.
///
/// The field at the top shows only the cards that contain all of its words, in their texts, in the heading or in
/// the texts of their options. Typing on the page goes there as well. Escape clears it first.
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

    /// The text of a card below its title for the first command of it, if it is not always the same; otherwise empty.
    using Describe = std::function<std::wstring(UINT command)>;

    /// Opens the page, or brings it to the front.
    void Show(HWND owner, Describe describe);
    /// If it is open.
    void Close();
    /// Follows the owner after it was moved, resized or got another DPI.
    void Place();
    /// Shows the menu's state and the colors of the theme again.
    void Refresh();
    /// Ctrl+F on the page goes to its filter. Before the accelerators, where it is for the file. Returns true if the
    /// message is done.
    bool HandleFindKey(const MSG& message);

private:
    enum class Part { Back, Section, Card, Option };
    /// Something that reacts to a click. A card's rectangle is in the scrolled content.
    struct Hit {
        Part part = Part::Card;
        int card = -1;
        int option = -1; ///< Index into the card's commands, or that of the section in headings_.
        RECT rect{};
    };
    struct Heading {
        const wchar_t* text;
        wchar_t glyph; ///< In the list on the left.
        RECT rect;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK FilterProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    bool OnKey(WPARAM key);
    bool OnFilterKey(WPARAM key);
    bool CreateFilter();
    void FocusFilter();
    void ApplyFilter();

    void CreateFonts();
    void DeleteFonts();
    void Layout();
    void Paint(HDC dc);
    void PaintSection(HDC dc, int index);
    void PaintCard(HDC dc, int card);
    void PaintOption(HDC dc, const Hit& hit);
    void DrawLine(HDC dc, const std::wstring& text, RECT area, HFONT font, COLORREF color, UINT format) const;
    /// Likewise, from the left on, with the words of the filter marked.
    void DrawMarked(HDC dc, const std::wstring& text, const RECT& area, HFONT font, COLORREF color, UINT format) const;

    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }
    RECT ScrollArea() const;
    RECT HitRect(int hit) const; ///< In client coordinates.
    int HitAt(POINT point) const;
    /// Whether it moves with the cards.
    static bool Scrolls(const Hit& hit) { return hit.part == Part::Card || hit.part == Part::Option; }
    int FirstCard() const;
    int Find(Part part, int card, int option = -1) const;
    bool Enabled(const Hit& hit) const;
    bool IsEnabled(UINT command) const;
    bool IsChecked(UINT command) const;
    std::wstring Label(UINT command) const;
    std::wstring Description(int card) const;
    int MaxScroll() const;
    void SetScroll(int scroll);
    void ScrollIntoView(int hit);
    void MoveFocus(int step);
    void FocusNext(int from, int step);
    void Activate(int hit);
    void Invalidate() const { InvalidateRect(hwnd_, nullptr, FALSE); }

    HWND owner_ = nullptr;
    Describe describe_;
    HWND hwnd_ = nullptr; ///< Null while the page is closed.
    HWND filter_ = nullptr; ///< The field.
    bool filterHadFocus_ = false; ///< When the page was left for another window.
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    std::vector<std::wstring> words_; ///< Of the filter, in lower case.
    std::vector<bool> visible_;       ///< For each card.
    std::vector<bool> expanded_;      ///< For each card.
    std::vector<bool> unfiltered_;    ///< What was expanded before the filter.
    std::vector<Heading> headings_;
    std::vector<Hit> hits_; ///< The back button is the first.
    int contentHeight_ = 0;
    int scroll_ = 0;
    int section_ = 0; ///< The one that the list on the left marks, as an index into headings_.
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
