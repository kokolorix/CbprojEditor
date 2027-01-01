#pragma once

#include <windows.h>
#include <uxtheme.h>

#include <string>
#include <vector>

#include "FormProperties.h"

/// The rows of the Object Inspector: names on the left, values on the right. What the form itself sets is
/// bold. The grid changes nothing itself, it tells its owner.
class PropertyGrid {
public:
    class Owner {
    public:
        /// The user has entered a value. Returns why the property cannot have it, or an empty string. After that
        /// the rows can be other ones.
        virtual std::wstring OnGridValue(const form::Row& row, const std::wstring& value) = 0;
        virtual void OnGridExpand(const form::Row& row, bool expand) = 0;
        /// Del.
        virtual void OnGridReset(const form::Row& row) = 0;
        /// A double click on an event.
        virtual void OnGridOpen(const form::Row& row) = 0;
        /// Of a list of strings.
        virtual void OnGridDialog(const form::Row& row) = 0;
        virtual void OnGridMenu(POINT point) = 0;
        /// Escape in the list: back to the form.
        virtual void OnGridLeave() = 0;
        /// Why something was refused, without a message box.
        virtual void OnGridMessage(const std::wstring& text) = 0;

    protected:
        ~Owner() = default;
    };

    static bool Register(HINSTANCE instance);
    bool Create(HWND parent, int id, Owner& owner);
    HWND Handle() const { return hwnd_; }
    ~PropertyGrid();
    PropertyGrid() = default;
    PropertyGrid(const PropertyGrid&) = delete;
    PropertyGrid& operator=(const PropertyGrid&) = delete;

    /// @param title  What the properties belong to; empty for nothing.
    void Show(const std::wstring& title, std::vector<form::Row> rows, bool editable);
    /// The selected row, or nullptr.
    const form::Row* Selected() const;
    void Select(const std::wstring& path);
    bool Has(const std::wstring& path) const;
    /// Selects a row and begins to change its value.
    void Edit(const std::wstring& path);
    /// Applies what is typed into a value.
    void FinishEdit();

    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();
    /// The width of the names, in percent.
    int Division() const { return division_; }
    void SetDivision(int percent) { division_ = percent; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    bool OnKey(WPARAM key);
    void OnButtonDown(POINT point, bool twice);
    void Paint(HDC dc);
    void PaintRow(HDC dc, const form::Row& row, const RECT& rect, bool selected);

    int RowHeight() const { return rowHeight_; }
    int ValueLeft() const;
    int RowAt(int y) const;      ///< -1 for none.
    RECT RowRect(int index) const;
    int Indent(const form::Row& row) const;
    void SelectRow(int index);
    void UpdateScrollBar();
    void ScrollTo(int place);

    void Toggle(const form::Row& row);
    void PickColor(const form::Row& row);
    void OpenEditor(int index, const wchar_t* typed = nullptr);
    void PlaceEditor();
    /// Returns false if the value was refused and the editor stays.
    bool CloseEditor(bool apply, bool leaving);
    HWND Input() const { return combo_ ? combo_ : edit_; }
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND hwnd_ = nullptr;
    Owner* owner_ = nullptr;
    HFONT font_ = nullptr;
    HFONT bold_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    HTHEME checks_ = nullptr;
    int rowHeight_ = 20;
    int division_ = 45;
    bool dividing_ = false; ///< The mouse drags the line between names and values.

    std::wstring title_;
    std::vector<form::Row> rows_;
    bool editable_ = false;
    int selected_ = -1;
    std::wstring wanted_; ///< The path of the row that was selected last, for the next component.
    int scroll_ = 0;

    HWND combo_ = nullptr; ///< The editor of a row, either of them, made when it opens.
    HWND edit_ = nullptr;
    form::Row editing_;
    bool closing_ = false;
    bool chosen_ = false; ///< In the list that is dropped down.
};
