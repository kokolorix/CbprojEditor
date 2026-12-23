#include "PropertyPanel.h"

#include <uxtheme.h>

#include <algorithm>

#pragma comment(lib, "uxtheme.lib")

namespace {

constexpr int kNameWidth   = 240; // at 96 DPI
constexpr int kValueHeight = 84;  // at 96 DPI

HMENU ControlId(int id)
{
    return reinterpret_cast<HMENU>(static_cast<INT_PTR>(id));
}

} // namespace

bool PropertyPanel::Create(HWND parent, int listId, int valueId)
{
    HINSTANCE instance = GetModuleHandleW(nullptr);
    list_ = CreateWindowExW(0, WC_LISTVIEWW, L"Properties",
                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
                                LVS_NOSORTHEADER,
                            0, 0, 0, 0, parent, ControlId(listId), instance, nullptr);
    value_ = CreateWindowExW(WS_EX_CLIENTEDGE, WC_EDITW, nullptr,
                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE |
                                 ES_READONLY,
                             0, 0, 0, 0, parent, ControlId(valueId), instance, nullptr);
    if (!list_ || !value_) {
        return false;
    }
    SetWindowTheme(list_, L"Explorer", nullptr);
    ListView_SetExtendedListViewStyle(list_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    SendMessageW(value_, EM_SETLIMITTEXT, 0, 0); // the default cuts off at 32 K

    LVCOLUMNW column{};
    column.mask    = LVCF_TEXT;
    column.pszText = const_cast<wchar_t*>(L"Property");
    ListView_InsertColumn(list_, 0, &column);
    column.pszText = const_cast<wchar_t*>(L"Value");
    ListView_InsertColumn(list_, 1, &column);
    ListView_EnableGroupView(list_, TRUE);
    return true;
}

void PropertyPanel::Show(const std::vector<PropertySection>& sections)
{
    SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list_);
    ListView_RemoveAllGroups(list_);
    values_.clear();
    SetWindowTextW(value_, L"");

    int groupId = 0;
    for (const PropertySection& section : sections) {
        LVGROUP group{};
        group.cbSize    = sizeof(group);
        group.mask      = LVGF_HEADER | LVGF_GROUPID | LVGF_STATE;
        group.pszHeader = const_cast<wchar_t*>(section.title.c_str());
        group.iGroupId  = groupId;
        group.state     = LVGS_COLLAPSIBLE;
        group.stateMask = LVGS_COLLAPSIBLE;
        ListView_InsertGroup(list_, -1, &group);

        for (const Property& property : section.properties) {
            LVITEMW item{};
            item.mask     = LVIF_TEXT | LVIF_PARAM | LVIF_GROUPID;
            item.iItem    = static_cast<int>(values_.size());
            item.pszText  = const_cast<wchar_t*>(property.name.c_str());
            item.lParam   = static_cast<LPARAM>(values_.size());
            item.iGroupId = groupId;
            const int index = ListView_InsertItem(list_, &item);
            ListView_SetItemText(list_, index, 1, const_cast<wchar_t*>(property.value.c_str()));
            values_.push_back(property.value);
        }
        ++groupId;
    }
    SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list_, nullptr, TRUE);
}

void PropertyPanel::SetFont(HFONT font, UINT dpi)
{
    // The first call sets the name column's width, later ones keep what the user made of it.
    const int width = dpi_ == 0 ? MulDiv(kNameWidth, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI)
                                : MulDiv(ListView_GetColumnWidth(list_, 0), static_cast<int>(dpi),
                                         static_cast<int>(dpi_));
    dpi_ = dpi;
    SendMessageW(list_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    SendMessageW(value_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    ListView_SetColumnWidth(list_, 0, width);
}

void PropertyPanel::Move(const RECT& area)
{
    const int width       = std::max(0L, area.right - area.left);
    const int height      = std::max(0L, area.bottom - area.top);
    const int valueHeight = std::min(Scale(kValueHeight), height / 2);
    MoveWindow(list_, area.left, area.top, width, height - valueHeight, TRUE);
    MoveWindow(value_, area.left, area.bottom - valueHeight, width, valueHeight, TRUE);

    // The value column takes the rest. The scroll bar's width is always kept free, so that the
    // column fits with and without it.
    const int rest = width - ListView_GetColumnWidth(list_, 0) -
                     GetSystemMetricsForDpi(SM_CXVSCROLL, dpi_ ? dpi_ : USER_DEFAULT_SCREEN_DPI);
    ListView_SetColumnWidth(list_, 1, std::max(rest, Scale(kNameWidth)));
}

void PropertyPanel::OnItemChanged(const NMLISTVIEW& change)
{
    const auto index = static_cast<size_t>(change.lParam);
    if ((change.uChanged & LVIF_STATE) && (change.uNewState & LVIS_SELECTED) && index < values_.size()) {
        SetWindowTextW(value_, values_[index].c_str());
    }
}
