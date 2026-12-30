#pragma once

#include <windows.h>
#include <commctrl.h>

#include <memory>
#include <string>
#include <vector>

#include "SymbolList.h"

/// The bar above a C++ file with its symbols, like the navigation bar of Visual Studio. The empty field names the symbol at
/// the caret. A click in it opens the list of all symbols, and typing filters them.
///
/// Keys in the field: the arrows, Page Up and Page Down move through the list, Enter goes to the symbol, and Escape
/// returns to the text.
class SymbolBar {
public:
    class Owner {
    public:
        /// The user has chosen one.
        virtual void OnSymbolChosen(const TextPosition& position) = 0;
        /// The focus is to go to the text.
        virtual void OnLeaveSymbols() = 0;
        /// The list opens; SetSymbols() is to be called if the present ones are not up to date.
        virtual void OnListSymbols() = 0;

    protected:
        ~Owner() = default;
    };

    SymbolBar() = default;
    ~SymbolBar();
    SymbolBar(const SymbolBar&) = delete;
    SymbolBar& operator=(const SymbolBar&) = delete;

    static bool Register(HINSTANCE instance);

    bool Create(HWND parent, int id, Owner& owner);
    HWND Handle() const { return hwnd_; }

    /// @param file  nullptr if there are none.
    void SetSymbols(std::shared_ptr<const symbols::FileSymbols> file);
    /// Whether there is nothing to list.
    bool Empty() const { return symbols_.empty(); }
    /// The place in the text, in bytes, and its line.
    void SetCaret(size_t position, size_t line);

    /// Moves the focus to the field and opens the list.
    void Focus();
    bool HasFocus() const { return GetFocus() == edit_; }
    /// Closes the list. What was typed stays.
    void Close();

    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();
    /// For the current font, in pixels.
    int Height() const { return RowHeight() + 2 * Scale(4); }

private:
    enum Id { kEdit = 100, kDrop };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK PopupProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    static LRESULT CALLBACK ListProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool CreateControls();
    void Layout();
    bool Open() const { return IsWindowVisible(popup_) != FALSE; }
    void OpenList();
    void Fill();
    void PlaceList();
    void Select(int row);
    void Choose();
    void Leave();
    bool OnKey(WPARAM key);
    bool OnListMouse(UINT msg, LPARAM lParam);
    void DrawRow(const DRAWITEMSTRUCT& draw) const;
    void UpdateHint();
    std::string Filter() const;
    int TextHeight() const;
    int RowHeight() const { return TextHeight() + Scale(8); }
    int ListRowHeight() const { return TextHeight() + Scale(5); }
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    Owner* owner_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND edit_ = nullptr;
    HWND drop_ = nullptr;
    HWND tips_ = nullptr;
    HWND popup_ = nullptr; ///< Around the list; it never gets the focus.
    HWND list_ = nullptr;
    HIMAGELIST icons_ = nullptr;
    HFONT font_ = nullptr; ///< Belongs to the main window.
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    std::shared_ptr<const symbols::FileSymbols> file_;
    std::vector<const symbols::Symbol*> symbols_; ///< Of the file, in the order of the text.
    std::vector<const symbols::Symbol*> shown_;   ///< The rows of the list.
    const symbols::Symbol* current_ = nullptr;    ///< At the caret.
    size_t position_ = 0;
    size_t line_ = 0;
    std::wstring hint_;    ///< What the empty field shows.
    POINT mouse_{};        ///< Where it was last over the list, on the screen.
    bool pressed_ = false; ///< The mouse button, on a row.
};
