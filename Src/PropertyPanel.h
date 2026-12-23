#pragma once

#include <windows.h>
#include <commctrl.h>

#include <string>
#include <vector>

#include "Project.h"

/// The read-only properties on the right: a list in sections and, below it, the selected value in
/// full, since a list cell cuts off long ones such as library lists.
class PropertyPanel {
public:
    bool Create(HWND parent, int listId, int valueId);
    HWND ListHandle() const { return list_; }

    void Show(const std::vector<PropertySection>& sections);
    void SetFont(HFONT font, UINT dpi);
    void Move(const RECT& area);

    /// For LVN_ITEMCHANGED: shows the selected value in full.
    void OnItemChanged(const NMLISTVIEW& change);

private:
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND list_ = nullptr;
    HWND value_ = nullptr;
    UINT dpi_ = 0;
    std::vector<std::wstring> values_; ///< An item's lParam is the index.
};
