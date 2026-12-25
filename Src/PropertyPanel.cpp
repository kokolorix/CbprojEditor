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

/// An edit control needs both characters for a line break.
std::wstring ToControl(const std::wstring& value)
{
    std::wstring result;
    for (const wchar_t c : value) {
        result += c == L'\n' ? L"\r\n" : std::wstring(1, c);
    }
    return result;
}

void SetValueText(HWND list, int item, const std::wstring& value)
{
    ListView_SetItemText(list, item, 1, const_cast<wchar_t*>(value.c_str()));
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

void PropertyPanel::Show(const std::vector<PropertySection>& sections, const std::filesystem::path& file)
{
    CloseCell();
    if (SameRows(sections)) { // most often after a value was changed
        sections_ = sections;
        file_     = file;
        for (int item = 0; item < ListView_GetItemCount(list_); ++item) {
            if (const Property* property = PropertyOf(item)) {
                SetValueText(list_, item, property->value);
            }
        }
        ShowValue(SelectedItem());
        return;
    }
    sections_ = sections;
    file_     = file;
    SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list_);
    ListView_RemoveAllGroups(list_);
    rows_.clear();

    for (size_t s = 0; s < sections.size(); ++s) {
        LVGROUP group{};
        group.cbSize    = sizeof(group);
        group.mask      = LVGF_HEADER | LVGF_GROUPID | LVGF_STATE;
        group.pszHeader = const_cast<wchar_t*>(sections[s].title.c_str());
        group.iGroupId  = static_cast<int>(s);
        group.state     = LVGS_COLLAPSIBLE;
        group.stateMask = LVGS_COLLAPSIBLE;
        ListView_InsertGroup(list_, -1, &group); // hidden while it is empty

        for (size_t p = 0; p < sections[s].properties.size(); ++p) {
            const Property& property = sections[s].properties[p];
            LVITEMW item{};
            item.mask     = LVIF_TEXT | LVIF_PARAM | LVIF_GROUPID;
            item.iItem    = static_cast<int>(rows_.size());
            item.pszText  = const_cast<wchar_t*>(property.name.c_str());
            item.lParam   = static_cast<LPARAM>(rows_.size());
            item.iGroupId = static_cast<int>(s);
            SetValueText(list_, ListView_InsertItem(list_, &item), property.value);
            rows_.push_back({s, p});
        }
    }
    ShowValue(-1);
    SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list_, nullptr, TRUE);
}

bool PropertyPanel::SameRows(const std::vector<PropertySection>& sections) const
{
    return std::ranges::equal(sections, sections_, [](const PropertySection& a, const PropertySection& b) {
        return a.title == b.title && std::ranges::equal(a.properties, b.properties, {}, &Property::name, &Property::name);
    });
}

void PropertyPanel::Select(const std::wstring& level, const std::wstring& name)
{
    for (int item = 0; item < ListView_GetItemCount(list_); ++item) {
        const Row* row = RowOf(item);
        if (row && sections_[row->section].level == level && EqualNoCase(PropertyOf(item)->name, name)) {
            ListView_SetItemState(list_, item, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(list_, item, FALSE);
            SetFocus(list_);
            return;
        }
    }
}

const Property* PropertyPanel::Removable() const
{
    const Row* row = RowOf(SelectedItem());
    const Property* property = PropertyOf(SelectedItem());
    return row && sections_[row->section].level && Editable(*property) ? property : nullptr;
}

std::wstring PropertyPanel::SelectedName() const
{
    const Property* property = PropertyOf(SelectedItem());
    return property ? property->name : std::wstring();
}

bool PropertyPanel::HasFocus() const
{
    const HWND focus = GetFocus();
    return focus && (focus == list_ || focus == value_ || focus == cell_);
}

/// In the edit control below the list; nothing for an item that does not exist.
void PropertyPanel::ShowValue(int item)
{
    const Property* property = PropertyOf(item);
    valueProperty_ = property ? std::optional(*property) : std::nullopt;
    SetWindowTextW(value_, property ? ToControl(property->value).c_str() : L"");
    SendMessageW(value_, EM_SETREADONLY, !property || !Editable(*property), 0);
}

bool PropertyPanel::Editable(const Property& property) const
{
    return !file_.empty() && property.position != Property::kReadOnly;
}

void PropertyPanel::FinishEdit()
{
    CloseCell();
    Commit(value_, valueProperty_);
}

/// Passes on what is in the edit control if that is not the value of the property.
void PropertyPanel::Commit(HWND edit, const std::optional<Property>& property)
{
    if (!property || !Editable(*property)) {
        return;
    }
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(edit)), L'\0');
    GetWindowTextW(edit, text.data(), static_cast<int>(text.size()) + 1);
    std::erase(text, L'\r');
    if (text == property->value) {
        return;
    }
    // Once for each input, also if the text is looked at again before the panel shows the new value.
    if (std::ranges::any_of(edits_, [&](const Edit& other) {
            return other.position == property->position && other.value == text;
        })) {
        return;
    }
    edits_.push_back({file_, property->position, std::move(text)});
    // Not at once: a click elsewhere, which has taken the focus, is still being handled.
    PostMessageW(GetParent(list_), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(list_), kEdited),
                 reinterpret_cast<LPARAM>(list_));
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
        if ((change.uChanged & LVIF_STATE) && (change.uNewState & LVIS_SELECTED)) {
            ShowValue(change.iItem);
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

const PropertyPanel::Row* PropertyPanel::RowOf(int item) const
{
    LVITEMW data{};
    data.mask  = LVIF_PARAM;
    data.iItem = item;
    if (item < 0 || !ListView_GetItem(list_, &data)) {
        return nullptr;
    }
    const auto index = static_cast<size_t>(data.lParam);
    return index < rows_.size() ? &rows_[index] : nullptr;
}

const Property* PropertyPanel::PropertyOf(int item) const
{
    const Row* row = RowOf(item);
    return row ? &sections_[row->section].properties[row->property] : nullptr;
}

int PropertyPanel::SelectedItem() const
{
    return ListView_GetNextItem(list_, -1, LVNI_SELECTED);
}

void PropertyPanel::CopyValue() const
{
    if (const Property* property = PropertyOf(SelectedItem())) {
        CopyToClipboard(GetParent(list_), property->value);
    }
}

void PropertyPanel::CopyAllAsJson() const
{
    json::ObjectWriter json;
    for (const PropertySection& section : sections_) {
        if (section.level && section.properties.empty()) {
            continue; // only there to add something
        }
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
    const Property* property = PropertyOf(item);
    if (!property) {
        return;
    }
    const bool editable = Editable(*property);
    if (editable && property->value.find(L'\n') != std::wstring::npos) { // has no place in one line
        SetFocus(value_);
        return;
    }
    ListView_EnsureVisible(list_, item, FALSE);
    RECT cell{};
    ListView_GetSubItemRect(list_, item, 1, LVIR_LABEL, &cell);
    cellProperty_ = *property;
    SetWindowTextW(cell_, property->value.c_str());
    SendMessageW(cell_, EM_SETREADONLY, !editable, 0);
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
    case WM_CTLCOLOREDIT:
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

/// Ctrl+A in both edit controls, and the keys that end the input. Enter and the loss of the focus
/// apply it, Escape does not. In the one below the list, Ctrl+Enter makes a new line.
LRESULT CALLBACK PropertyPanel::EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                         DWORD_PTR self)
{
    auto* panel = reinterpret_cast<PropertyPanel*>(self);
    const bool isCell = hwnd == panel->cell_;
    const bool readOnly = (GetWindowLongPtrW(hwnd, GWL_STYLE) & ES_READONLY) != 0;
    switch (msg) {
    case WM_GETDLGCODE:
        if (isCell) {
            return DLGC_WANTALLKEYS; // IsDialogMessageW would take Tab, Enter and Escape
        }
        if (const auto* key = reinterpret_cast<const MSG*>(lParam);
            key && !readOnly && (key->wParam == VK_RETURN || key->wParam == VK_ESCAPE)) {
            return DLGC_WANTMESSAGE | DefSubclassProc(hwnd, msg, wParam, lParam);
        }
        break;
    case WM_KEYDOWN:
        if (wParam == 'A' && GetKeyState(VK_CONTROL) < 0) {
            SendMessageW(hwnd, EM_SETSEL, 0, -1);
            return 0;
        }
        if (isCell && (wParam == VK_ESCAPE || wParam == VK_RETURN || wParam == VK_TAB)) {
            if (wParam == VK_ESCAPE) {
                panel->cellProperty_.reset(); // nothing to change any more
            }
            panel->CloseCell();
            return 0;
        }
        if (!isCell && !readOnly && wParam == VK_ESCAPE) {
            panel->ShowValue(panel->SelectedItem());
            SetFocus(panel->list_);
            return 0;
        }
        if (!isCell && !readOnly && wParam == VK_RETURN) {
            if (GetKeyState(VK_CONTROL) < 0) {
                SendMessageW(hwnd, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L"\r\n"));
            } else {
                panel->Commit(hwnd, panel->valueProperty_);
            }
            return 0;
        }
        break;
    case WM_CHAR: // of the keys above, which would only beep
        if (!isCell && !readOnly && (wParam == VK_RETURN || wParam == VK_ESCAPE || wParam == L'\n')) {
            return 0;
        }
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
            panel->Commit(hwnd, std::exchange(panel->cellProperty_, std::nullopt));
            ShowWindow(hwnd, SW_HIDE);
        } else {
            panel->Commit(hwnd, panel->valueProperty_);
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
