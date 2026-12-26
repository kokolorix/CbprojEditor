#include "PairList.h"

#include <commctrl.h>
#include <windowsx.h>

#include <algorithm>
#include <utility>

#include "DialogText.h"
#include "Theme.h"

void PairList::Attach(HWND list, HWND remove, const Texts& columns, std::function<void()> changed)
{
    list_    = list;
    remove_  = remove;
    changed_ = std::move(changed);
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    const UINT dpi = GetDpiForWindow(list);
    RECT client{};
    GetClientRect(list, &client);
    LVCOLUMNW column{};
    column.mask    = LVCF_TEXT | LVCF_WIDTH;
    column.pszText = const_cast<wchar_t*>(columns.name);
    column.cx      = MulDiv(150, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
    ListView_InsertColumn(list, 0, &column);
    column.pszText = const_cast<wchar_t*>(columns.value);
    column.cx      = client.right - column.cx - GetSystemMetricsForDpi(SM_CXVSCROLL, dpi);
    ListView_InsertColumn(list, 1, &column);
    cell_ = CreateWindowExW(0, WC_EDITW, nullptr, WS_CHILD | WS_BORDER | ES_AUTOHSCROLL, 0, 0, 0, 0, list, nullptr,
                            GetModuleHandleW(nullptr), nullptr);
    SetWindowSubclass(list, ListProc, 0, reinterpret_cast<DWORD_PTR>(this));
    SetWindowSubclass(cell_, CellProc, 0, reinterpret_cast<DWORD_PTR>(this));
}

int PairList::Selected() const
{
    return ListView_GetNextItem(list_, -1, LVNI_SELECTED);
}

void PairList::Show(std::vector<options::Pair> pairs)
{
    pairs_ = std::move(pairs);
    Fill();
}

void PairList::Fill()
{
    const int selected = Selected();
    SetWindowRedraw(list_, FALSE);
    ListView_DeleteAllItems(list_);
    for (size_t i = 0; i < pairs_.size(); ++i) {
        LVITEMW item{};
        item.mask    = LVIF_TEXT;
        item.iItem   = static_cast<int>(i);
        item.pszText = const_cast<wchar_t*>(pairs_[i].name.c_str());
        ListView_InsertItem(list_, &item);
        ListView_SetItemText(list_, item.iItem, 1, const_cast<wchar_t*>(pairs_[i].value.c_str()));
    }
    if (selected >= 0) {
        const int row = std::min(selected, static_cast<int>(pairs_.size()) - 1);
        ListView_SetItemState(list_, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list_, row, FALSE);
    }
    SetWindowRedraw(list_, TRUE);
    InvalidateRect(list_, nullptr, TRUE);
    EnableWindow(remove_, Selected() >= 0);
}

void PairList::Changed()
{
    Fill();
    changed_();
}

/// Applies what is typed into the list.
void PairList::Close(bool apply)
{
    if (row_ < 0) {
        return;
    }
    const auto row = static_cast<size_t>(std::exchange(row_, -1)); // hiding it takes the focus away
    std::wstring text = TrimmedText(cell_);
    if (GetFocus() == cell_) {
        SetFocus(list_);
    }
    ShowWindow(cell_, SW_HIDE);
    if (row >= pairs_.size()) {
        return;
    }
    options::Pair& pair = pairs_[row];
    // Nothing in the file could tell these characters from those between the entries.
    std::erase(text, L';');
    if (column_ == 0) {
        std::erase(text, L'=');
        if (pair.name.empty() && (!apply || text.empty())) { // a new one that did not get a name
            pairs_.erase(pairs_.begin() + static_cast<std::ptrdiff_t>(row));
            Changed();
            return;
        }
        if (!apply || text.empty() || text == pair.name) {
            return;
        }
        pair.name = std::move(text);
    } else {
        if (!apply || text == pair.value) {
            return;
        }
        pair.value = std::move(text);
        pair.plain = false;
    }
    Changed();
}

void PairList::Open(int row, int column)
{
    Close(true);
    if (row < 0 || static_cast<size_t>(row) >= pairs_.size()) {
        return;
    }
    ListView_EnsureVisible(list_, row, FALSE);
    RECT cell{};
    ListView_GetSubItemRect(list_, row, column, LVIR_LABEL, &cell);
    if (column == 0) {
        cell.right = cell.left + ListView_GetColumnWidth(list_, 0);
    }
    const options::Pair& pair = pairs_[static_cast<size_t>(row)];
    row_    = row;
    column_ = column;
    SetWindowFont(cell_, GetWindowFont(list_), FALSE);
    SetWindowTextW(cell_, (column == 0 ? pair.name : pair.value).c_str());
    SetWindowPos(cell_, HWND_TOP, cell.left, cell.top, cell.right - cell.left, cell.bottom - cell.top, SWP_SHOWWINDOW);
    SetFocus(cell_);
    Edit_SetSel(cell_, 0, -1);
}

void PairList::Add()
{
    Close(true);
    pairs_.push_back({});
    Fill(); // without telling it, as it has no name yet
    const int row = static_cast<int>(pairs_.size()) - 1;
    ListView_SetItemState(list_, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    Open(row, 0);
}

void PairList::Delete()
{
    Close(false);
    const int row = Selected();
    if (row >= 0 && static_cast<size_t>(row) < pairs_.size()) {
        pairs_.erase(pairs_.begin() + row);
        Changed();
        SetFocus(list_);
    }
}

void PairList::Move(int step)
{
    Close(true);
    const int row   = Selected();
    const int other = row + step;
    if (row < 0 || other < 0 || static_cast<size_t>(other) >= pairs_.size()) {
        return;
    }
    std::swap(pairs_[static_cast<size_t>(row)], pairs_[static_cast<size_t>(other)]);
    ListView_SetItemState(list_, other, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    Changed();
}

bool PairList::OnNotify(const NMHDR& header)
{
    switch (header.code) {
    case NM_CLICK:
        if (const auto& click = reinterpret_cast<const NMITEMACTIVATE&>(header); click.iSubItem == 1) {
            Open(click.iItem, 1);
        }
        return true;
    case NM_DBLCLK: {
        const auto& click = reinterpret_cast<const NMITEMACTIVATE&>(header);
        Open(click.iItem, click.iSubItem);
        return true;
    }
    case LVN_ITEMCHANGED:
        EnableWindow(remove_, Selected() >= 0);
        return true;
    case LVN_KEYDOWN:
        switch (reinterpret_cast<const NMLVKEYDOWN&>(header).wVKey) {
        case VK_F2:
            Open(Selected(), 1);
            break;
        case VK_DELETE:
            Delete();
            break;
        case VK_INSERT:
            Add();
            break;
        default:
            break;
        }
        return true;
    default:
        return false;
    }
}

LRESULT CALLBACK PairList::CellProc(HWND cell, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<PairList*>(data);
    switch (msg) {
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS;
    case WM_KEYDOWN:
        if (wParam == VK_RETURN || wParam == VK_ESCAPE) {
            const auto row  = static_cast<size_t>(self.row_);
            const bool name = self.column_ == 0;
            self.Close(wParam == VK_RETURN);
            if (wParam == VK_RETURN && name && row < self.pairs_.size() && self.pairs_[row].value.empty() &&
                !self.pairs_[row].plain) {
                self.Open(static_cast<int>(row), 1); // a new one needs a value as well
            }
            return 0;
        }
        if (wParam == VK_TAB) { // from the name to the value, then to the next one
            const bool back = GetKeyState(VK_SHIFT) < 0;
            const int place = self.row_ * 2 + self.column_ + (back ? -1 : 1);
            self.Close(true);
            self.Open(place < 0 ? -1 : place / 2, place & 1);
            return 0;
        }
        break;
    case WM_CHAR:
        if (wParam == VK_RETURN || wParam == VK_ESCAPE || wParam == VK_TAB) {
            return 0; // would only beep
        }
        if (wParam == L';' || (wParam == L'=' && self.column_ == 0)) {
            EDITBALLOONTIP tip{sizeof(tip), L"Not possible here", L"C++Builder separates the entries with it.", TTI_NONE};
            Edit_ShowBalloonTip(cell, &tip);
            MessageBeep(MB_OK);
            return 0;
        }
        break;
    case WM_KILLFOCUS:
        self.Close(true);
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(cell, CellProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(cell, msg, wParam, lParam);
}

LRESULT CALLBACK PairList::ListProc(HWND list, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    switch (msg) {
    case WM_VSCROLL:
    case WM_HSCROLL:
    case WM_MOUSEWHEEL:
        reinterpret_cast<PairList*>(data)->Close(true);
        break;
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case WM_NCDESTROY:
        RemoveWindowSubclass(list, ListProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(list, msg, wParam, lParam);
}
