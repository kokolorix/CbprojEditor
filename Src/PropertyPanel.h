#pragma once

#include <windows.h>
#include <commctrl.h>

#include <string>
#include <vector>

#include "Project.h"

/// The read-only properties on the right: a list in sections and, below it, the selected value in
/// full, since a list cell cuts off long ones such as library lists. A click on a value lays a
/// read-only edit control over the cell, so that parts of it can be selected and copied.
class PropertyPanel {
public:
    bool Create(HWND parent, int listId, int valueId);
    HWND ListHandle() const { return list_; }

    void Show(const std::vector<PropertySection>& sections);
    void SetFont(HFONT font, UINT dpi);
    /// Takes over the colors of the theme.
    void ApplyTheme();
    void Move(const RECT& area);
    void SetVisible(bool visible);

    /// Handles a notification of the list.
    void OnNotify(const NMHDR& header);

    /// Copies the value of the selected row. Does nothing without a selection.
    void CopyValue() const;
    /// Copies all properties as a JSON object with one object for each section.
    void CopyAllAsJson() const;

private:
    static LRESULT CALLBACK ListProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                     DWORD_PTR self);
    static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                     DWORD_PTR self);

    const std::wstring* Value(int item) const;
    int SelectedItem() const;
    void OpenCell(int item);
    void CloseCell();
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND list_ = nullptr;
    HWND value_ = nullptr;
    HWND cell_ = nullptr; ///< The edit control over a value, hidden while not in use.
    UINT dpi_ = 0;
    std::vector<PropertySection> sections_;
    std::vector<std::wstring> values_; ///< An item's lParam is the index.
};
