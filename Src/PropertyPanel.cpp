#include "PropertyPanel.h"

#include <algorithm>

#include "Clipboard.h"
#include "Json.h"
#include "Theme.h"

namespace {

constexpr int kNameWidth   = 160; // at 96 DPI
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
    cell_ = CreateWindowExW(0, WC_EDITW, nullptr, WS_CHILD | WS_BORDER | ES_AUTOHSCROLL | ES_READONLY, 0, 0, 0, 0,
                            list_, nullptr, instance, nullptr);
    if (!cell_) {
        return false;
    }
    const auto self = reinterpret_cast<DWORD_PTR>(this);
    SetWindowSubclass(list_, ListProc, 0, self);
    SetWindowSubclass(value_, EditProc, 0, self);
    SetWindowSubclass(cell_, EditProc, 0, self);
    SendMessageW(cell_, EM_SETLIMITTEXT, 0, 0);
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
    CloseCell();
    sections_ = sections;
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
    SendMessageW(cell_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    ListView_SetColumnWidth(list_, 0, width);
}

void PropertyPanel::ApplyTheme()
{
    Theme::ApplyToControl(list_);
    Theme::ApplyToControl(value_);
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

void PropertyPanel::SetVisible(bool visible)
{
    if (!visible) {
        CloseCell();
        if (const HWND focus = GetFocus(); focus == list_ || focus == value_) {
            SetFocus(GetParent(list_));
        }
    }
    ShowWindow(list_, visible ? SW_SHOWNA : SW_HIDE);
    ShowWindow(value_, visible ? SW_SHOWNA : SW_HIDE);
}

void PropertyPanel::OnNotify(const NMHDR& header)
{
    switch (header.code) {
    case LVN_ITEMCHANGED: {
        const auto& change = reinterpret_cast<const NMLISTVIEW&>(header);
        const std::wstring* value = Value(change.iItem);
        if ((change.uChanged & LVIF_STATE) && (change.uNewState & LVIS_SELECTED) && value) {
            SetWindowTextW(value_, value->c_str());
        }
        break;
    }
    case NM_CLICK: {
        const auto& click = reinterpret_cast<const NMITEMACTIVATE&>(header);
        if (click.iSubItem == 1) {
            OpenCell(click.iItem);
        }
        break;
    }
    case LVN_KEYDOWN: {
        const WORD key = reinterpret_cast<const NMLVKEYDOWN&>(header).wVKey;
        if (key == VK_F2) {
            OpenCell(SelectedItem());
        } else if (key == 'C' && GetKeyState(VK_CONTROL) < 0) {
            CopyValue();
        }
        break;
    }
    default:
        break;
    }
}

const std::wstring* PropertyPanel::Value(int item) const
{
    LVITEMW data{};
    data.mask  = LVIF_PARAM;
    data.iItem = item;
    if (item < 0 || !ListView_GetItem(list_, &data)) {
        return nullptr;
    }
    const auto index = static_cast<size_t>(data.lParam);
    return index < values_.size() ? &values_[index] : nullptr;
}

int PropertyPanel::SelectedItem() const
{
    return ListView_GetNextItem(list_, -1, LVNI_SELECTED);
}

void PropertyPanel::CopyValue() const
{
    if (const std::wstring* value = Value(SelectedItem())) {
        CopyToClipboard(GetParent(list_), *value);
    }
}

void PropertyPanel::CopyAllAsJson() const
{
    json::ObjectWriter json;
    for (const PropertySection& section : sections_) {
        json.Begin(section.title);
        for (const Property& property : section.properties) {
            json.Add(property.name, property.value);
        }
        json.End();
    }
    CopyToClipboard(GetParent(list_), json.Finish());
}

void PropertyPanel::OpenCell(int item)
{
    const std::wstring* value = Value(item);
    if (!value) {
        return;
    }
    ListView_EnsureVisible(list_, item, FALSE);
    RECT cell{};
    ListView_GetSubItemRect(list_, item, 1, LVIR_LABEL, &cell);
    SetWindowTextW(cell_, value->c_str());
    SetWindowPos(cell_, HWND_TOP, cell.left, cell.top, cell.right - cell.left, cell.bottom - cell.top,
                 SWP_SHOWWINDOW);
    SetFocus(cell_);
    SendMessageW(cell_, EM_SETSEL, 0, -1);
}

void PropertyPanel::CloseCell()
{
    if (!IsWindowVisible(cell_)) {
        return;
    }
    if (GetFocus() == cell_) {
        SetFocus(list_); // hides it through WM_KILLFOCUS
    } else {
        ShowWindow(cell_, SW_HIDE);
    }
}

/// Closes the cell's edit control when the list moves away below it.
LRESULT CALLBACK PropertyPanel::ListProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                         DWORD_PTR self)
{
    auto* panel = reinterpret_cast<PropertyPanel*>(self);
    switch (msg) {
    case WM_SIZE:
    case WM_VSCROLL:
    case WM_HSCROLL:
    case WM_MOUSEWHEEL:
        panel->CloseCell();
        break;
    case WM_NOTIFY: {
        const UINT code = reinterpret_cast<const NMHDR*>(lParam)->code;
        if (code == HDN_ITEMCHANGINGW || code == HDN_ITEMCHANGINGA) { // a column is resized
            panel->CloseCell();
        }
        break;
    }
    case WM_CTLCOLORSTATIC: // a read-only edit control; gray would look disabled
        return Theme::ColorText(wParam);
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, ListProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

/// Ctrl+A in both edit controls, and the keys that leave the one over the cell.
LRESULT CALLBACK PropertyPanel::EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                         DWORD_PTR self)
{
    auto* panel = reinterpret_cast<PropertyPanel*>(self);
    const bool isCell = hwnd == panel->cell_;
    switch (msg) {
    case WM_GETDLGCODE:
        if (isCell) {
            return DLGC_WANTALLKEYS; // IsDialogMessageW would take Tab, Enter and Escape
        }
        break;
    case WM_KEYDOWN:
        if (wParam == 'A' && GetKeyState(VK_CONTROL) < 0) {
            SendMessageW(hwnd, EM_SETSEL, 0, -1);
            return 0;
        }
        if (isCell && (wParam == VK_ESCAPE || wParam == VK_RETURN || wParam == VK_TAB)) {
            panel->CloseCell();
            return 0;
        }
        break;
    case WM_CHAR: // of the keys above, which would only beep
        if (wParam == 1 || (isCell && (wParam == VK_ESCAPE || wParam == VK_RETURN || wParam == VK_TAB))) {
            return 0;
        }
        break;
    case WM_NCPAINT:
        if (!isCell && Theme::IsDark()) { // the sunken edge would be white
            const LRESULT result = DefSubclassProc(hwnd, msg, wParam, lParam);
            RECT edge{};
            GetWindowRect(hwnd, &edge);
            OffsetRect(&edge, -edge.left, -edge.top);
            if (HDC dc = GetWindowDC(hwnd)) {
                FrameRect(dc, &edge, Theme::Brush(Theme::Colors().shadow));
                InflateRect(&edge, -1, -1);
                FrameRect(dc, &edge, Theme::Brush(Theme::Colors().window));
                ReleaseDC(hwnd, dc);
            }
            return result;
        }
        break;
    case WM_KILLFOCUS:
        if (isCell) {
            ShowWindow(hwnd, SW_HIDE);
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, EditProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}
