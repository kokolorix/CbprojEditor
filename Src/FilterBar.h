#pragma once

#include <windows.h>

#include <string>

/// The box above the project tree that filters it, as in the Solution Explorer of Visual Studio. It
/// only asks; the owner filters and tells the result with SetStatus().
///
/// Enter applies the filter at once instead of a moment after the last key, Down goes to the tree.
class FilterBar {
public:
    class Owner {
    public:
        /// The text or an option changed.
        virtual void OnFilterChanged() = 0;
        /// The focus is to go to the tree.
        virtual void OnLeaveFilter() = 0;
        /// The field has got the focus.
        virtual void OnFilterFocus() = 0;
        /// The user wants to keep the filter.
        virtual void OnSaveSearch() = 0;

    protected:
        ~Owner() = default;
    };

    static bool Register(HINSTANCE instance);

    bool Create(HWND parent, int id, Owner& owner);
    HWND Handle() const { return hwnd_; }

    /// Without spaces at the ends.
    std::wstring Text() const;
    /// Removes the text and applies that at once. Returns false if there was none.
    bool Clear();
    bool Contents() const { return contents_; }
    bool References() const { return references_; }
    void SetOptions(bool contents, bool references);
    /// Sets the text and the options and applies them at once.
    void Set(const std::wstring& text, bool contents, bool references);

    /// A line below the box; it is there while the text is not empty.
    void SetStatus(const std::wstring& text, bool problem);
    /// Moves the focus to the field and selects its text.
    void Focus() const;

    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();
    /// For the current font and status, in pixels.
    int Height() const;

private:
    enum Id { kEdit = 100, kOptions, kStatus };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    bool CreateControls();
    void OnCommand(int id, int code);
    void Apply();
    void ShowOptions();
    void Layout();
    int TextHeight() const;
    int RowHeight() const { return TextHeight() + Scale(8); }
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    Owner* owner_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND edit_ = nullptr;
    HWND status_ = nullptr;
    HWND tips_ = nullptr;
    HFONT font_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    bool contents_ = false;   ///< Search in the files as well.
    bool references_ = true;  ///< Search the nodes "Requires" as well.
    bool hasStatus_ = false;
    bool problem_ = false;
};
