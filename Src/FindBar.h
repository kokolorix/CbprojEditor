#pragma once

#include <windows.h>

#include <string>

/// The bar above the file with the text to search for and the options, as in ClipWatch. It only
/// asks; the owner searches and tells the result with SetStatus().
///
/// Keys in the field: Enter or F3 for the next match, with Shift for the previous one, and Alt+C,
/// Alt+W, Alt+R and Alt+L for the options.
class FindBar {
public:
    class Owner {
    public:
        /// The text or an option changed.
        virtual void OnQueryChanged() = 0;
        virtual void OnFindNext(bool forward) = 0;
        virtual void OnCloseFind() = 0;

    protected:
        ~Owner() = default;
    };

    static bool Register(HINSTANCE instance);

    /// @param filterTip  The tooltip of the option for FilterLines(); nullptr for that of a file.
    bool Create(HWND parent, int id, Owner& owner, const wchar_t* filterTip = nullptr);
    HWND Handle() const { return hwnd_; }

    std::wstring Text() const;
    /// Counts as a change by the user.
    void SetText(const std::wstring& text) { SetWindowTextW(edit_, text.c_str()); }
    bool MatchCase() const { return Checked(kMatchCase); }
    bool WholeWord() const { return Checked(kWholeWord); }
    bool Regex() const { return Checked(kRegex); }
    /// Only the lines with matches are to be shown.
    bool FilterLines() const { return Checked(kFilterLines); }

    /// Such as "2 of 7"; a problem is shown in another color.
    void SetStatus(const std::wstring& text, bool problem);
    /// Moves the focus to the field and selects its text.
    void Focus() const;

    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();
    /// For the current font, in pixels.
    int Height() const;

private:
    enum Id { kEdit = 100, kMatchCase, kWholeWord, kRegex, kFilterLines, kPrevious, kNext, kStatus, kClose };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool CreateControls();
    int StatusWidth() const; ///< Of its text.
    void Layout();
    void OnCommand(int id, int code);
    /// Returns false if Alt and this key are no option.
    bool ToggleOption(WPARAM key);
    bool Checked(int id) const { return IsDlgButtonChecked(hwnd_, id) == BST_CHECKED; }
    int RowHeight() const;
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND hwnd_ = nullptr;
    HWND edit_ = nullptr;
    HWND status_ = nullptr;
    HWND tips_ = nullptr;
    Owner* owner_ = nullptr;
    const wchar_t* filterTip_ = nullptr;
    HFONT font_ = nullptr; ///< Belongs to the main window.
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    bool problem_ = false;
};
