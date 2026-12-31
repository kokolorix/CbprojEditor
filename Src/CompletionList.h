#pragma once

#include <windows.h>
#include <commctrl.h>

#include <vector>

#include "Completion.h"
#include "TextTip.h"

/// The list below the caret with what can be typed there, and beside it the declaration of the selected row. The focus stays
/// in the text, which passes the keys on.
class CompletionList {
public:
    class Owner {
    public:
        /// The user has clicked the selected row.
        virtual void OnCompletionChosen() = 0;
        virtual TextTip::Content OnDescribe(const symbols::Completion& item) = 0;

    protected:
        ~Owner() = default;
    };

    CompletionList() = default;
    ~CompletionList();
    CompletionList(const CompletionList&) = delete;
    CompletionList& operator=(const CompletionList&) = delete;

    static bool Register(HINSTANCE instance);

    /// @param parent  The list stays in front of its top-level window.
    bool Create(HWND parent, Owner& owner);
    void Destroy();

    /// Opens the list, or shows something else in the open one. The first row is selected.
    ///
    /// @param word   Where the word begins, on the screen and as high as the line. The list does not cover it.
    /// @param guess  Nothing fits well, so that Enter still belongs to the text until the user has selected a row.
    /// @param below  Even if there is more room above, where something else is.
    void Show(std::vector<symbols::Completion> items, const RECT& word, bool guess, bool below);
    /// Only moves it.
    void Place(const RECT& word);
    void Close();
    bool Open() const { return IsWindowVisible(popup_) != FALSE; }
    /// nullptr if the list is closed.
    const symbols::Completion* Selected() const;
    bool Guess() const { return guess_; }
    /// Moves through the list with the arrows, Page Up and Page Down. Returns false for any other key.
    bool OnKey(WPARAM key);
    /// The wheel scrolls it.
    void OnWheel(WPARAM wParam, LPARAM lParam);

    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();

private:
    static LRESULT CALLBACK PopupProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK ListProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);

    void Select(int row);
    void Describe();
    bool OnMouse(UINT msg, LPARAM lParam);
    void DrawRow(const DRAWITEMSTRUCT& draw) const;
    int WidthOf() const;
    int RowHeight() const;
    int Row() const { return static_cast<int>(SendMessageW(list_, LB_GETCURSEL, 0, 0)); }
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    Owner* owner_ = nullptr;
    HWND popup_ = nullptr; ///< Around the list.
    HWND list_ = nullptr;
    TextTip tip_;
    HIMAGELIST icons_ = nullptr;
    HFONT font_ = nullptr; ///< Belongs to the main window.
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    std::vector<symbols::Completion> items_; ///< The rows.
    bool guess_ = false;
    bool above_ = false;   ///< On which side of the line it is, as long as it is open.
    int width_ = 0;        ///< It only grows while it is open.
    POINT mouse_{};        ///< Where it was last over the list, on the screen.
    bool pressed_ = false; ///< The mouse button, on a row.
};
