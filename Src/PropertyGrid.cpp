#include "PropertyGrid.h"

#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <vssym32.h>

#include <algorithm>
#include <iterator>
#include <utility>

#include "DialogText.h"
#include "Project.h"
#include "Theme.h"
#include "Vcl.h"

#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "uxtheme.lib")

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorPropertyGrid";
constexpr int kEditorId        = 1;
constexpr UINT kChosenMessage  = WM_APP + 1; // the list has closed after a click on an entry
constexpr int kMaxDropped      = 16;         // entries of a list without scrolling
constexpr int kMinDivision     = 20;         // percent
constexpr int kMaxDivision     = 80;

std::wstring WindowText(HWND hwnd)
{
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(hwnd)), L'\0');
    GetWindowTextW(hwnd, text.data(), static_cast<int>(text.size()) + 1);
    return text;
}

} // namespace

PropertyGrid::~PropertyGrid()
{
    if (bold_) {
        DeleteObject(bold_);
    }
    if (checks_) {
        CloseThemeData(checks_);
    }
}

bool PropertyGrid::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_DBLCLKS;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

bool PropertyGrid::Create(HWND parent, int id, Owner& owner)
{
    owner_ = &owner;
    return CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, nullptr,
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           this) != nullptr;
}

LRESULT CALLBACK PropertyGrid::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<PropertyGrid*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<PropertyGrid*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT PropertyGrid::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    switch (msg) {
    case WM_SIZE:
        UpdateScrollBar();
        PlaceEditor();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd_, &ps);
        RECT client{};
        GetClientRect(hwnd_, &client);
        HDC memory = nullptr;
        const HPAINTBUFFER buffer = BeginBufferedPaint(dc, &client, BPBF_COMPATIBLEBITMAP, nullptr, &memory);
        Paint(buffer ? memory : dc);
        if (buffer) {
            EndBufferedPaint(buffer, TRUE);
        }
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_GETDLGCODE: { // IsDialogMessageW would take Escape and Enter
        const auto* message = reinterpret_cast<const MSG*>(lParam);
        const bool wanted = message && (message->wParam == VK_ESCAPE || message->wParam == VK_RETURN);
        return DLGC_WANTARROWS | DLGC_WANTCHARS | (wanted ? DLGC_WANTMESSAGE : 0);
    }
    case WM_SETFOCUS:
        if (selected_ < 0 && !rows_.empty()) {
            SelectRow(0);
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_KILLFOCUS:
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_KEYDOWN:
        if (OnKey(wParam)) {
            return 0;
        }
        break;
    case WM_CHAR:
        if (wParam > L' ' && GetKeyState(VK_CONTROL) >= 0) { // typing starts a new value
            const wchar_t typed[]{static_cast<wchar_t>(wParam), L'\0'};
            OpenEditor(selected_, typed);
        }
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        OnButtonDown(point, msg == WM_LBUTTONDBLCLK);
        return 0;
    case WM_RBUTTONDOWN:
        SetFocus(hwnd_);
        if (const int row = RowAt(point.y); row >= 0) {
            SelectRow(row);
        }
        return 0;
    case WM_CONTEXTMENU: {
        POINT at = point;
        if (at.x == -1 && at.y == -1) { // opened with the keyboard
            const RECT row = selected_ >= 0 ? RowRect(selected_) : RECT{};
            at = {ValueLeft(), row.bottom};
            ClientToScreen(hwnd_, &at);
        }
        if (selected_ >= 0) {
            owner_->OnGridMenu(at);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (dividing_) {
            RECT client{};
            GetClientRect(hwnd_, &client);
            division_ = std::clamp(MulDiv(point.x, 100, std::max(1L, client.right)), kMinDivision, kMaxDivision);
            PlaceEditor();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (dividing_) {
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        dividing_ = false;
        return 0;
    case WM_SETCURSOR: {
        POINT cursor{};
        GetCursorPos(&cursor);
        ScreenToClient(hwnd_, &cursor);
        if (LOWORD(lParam) == HTCLIENT && reinterpret_cast<HWND>(wParam) == hwnd_ && !rows_.empty() &&
            cursor.y >= rowHeight_ && std::abs(cursor.x - ValueLeft()) <= Scale(3)) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return TRUE;
        }
        break;
    }
    case WM_VSCROLL: {
        SCROLLINFO info{sizeof(info), SIF_ALL};
        GetScrollInfo(hwnd_, SB_VERT, &info);
        const int page = static_cast<int>(info.nPage);
        switch (LOWORD(wParam)) {
        case SB_LINEUP: ScrollTo(scroll_ - 1); break;
        case SB_LINEDOWN: ScrollTo(scroll_ + 1); break;
        case SB_PAGEUP: ScrollTo(scroll_ - page); break;
        case SB_PAGEDOWN: ScrollTo(scroll_ + page); break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: ScrollTo(info.nTrackPos); break;
        case SB_TOP: ScrollTo(0); break;
        case SB_BOTTOM: ScrollTo(info.nMax); break;
        default: break;
        }
        return 0;
    }
    case WM_MOUSEWHEEL:
        ScrollTo(scroll_ - MulDiv(GET_WHEEL_DELTA_WPARAM(wParam), 3, WHEEL_DELTA));
        return 0;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORLISTBOX:
        return Theme::ColorText(wParam);
    case WM_COMMAND:
        if (LOWORD(wParam) == kEditorId && combo_) {
            if (HIWORD(wParam) == CBN_DROPDOWN) {
                chosen_ = false;
            } else if (HIWORD(wParam) == CBN_SELENDOK) {
                chosen_ = true;
            } else if (HIWORD(wParam) == CBN_CLOSEUP && std::exchange(chosen_, false)) {
                PostMessageW(hwnd_, kChosenMessage, 0, 0); // its text is still the old one
            }
        }
        return 0;
    case kChosenMessage:
        if (combo_ && CloseEditor(true, false)) {
            SetFocus(hwnd_);
        }
        return 0;
    case WM_DESTROY:
        CloseEditor(false, true);
        break;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

bool PropertyGrid::OnKey(WPARAM key)
{
    const form::Row* row = Selected();
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int page = std::max(1, static_cast<int>(client.bottom) / rowHeight_ - 2);
    const int last = static_cast<int>(rows_.size()) - 1;
    switch (key) {
    case VK_UP: SelectRow(std::max(0, selected_ - 1)); return true;
    case VK_DOWN: SelectRow(std::min(last, selected_ + 1)); return true;
    case VK_PRIOR: SelectRow(std::max(0, selected_ - page)); return true;
    case VK_NEXT: SelectRow(std::min(last, selected_ + page)); return true;
    case VK_HOME: SelectRow(0); return true;
    case VK_END: SelectRow(last); return true;
    case VK_RIGHT:
    case VK_ADD:
        if (row && row->expandable && !row->expanded) {
            owner_->OnGridExpand(form::Row(*row), true);
        }
        return true;
    case VK_LEFT:
    case VK_SUBTRACT:
        if (row && row->expanded) {
            owner_->OnGridExpand(form::Row(*row), false);
        } else if (row && row->level > 0) { // to the one it is below
            int above = selected_;
            while (above > 0 && rows_[static_cast<size_t>(above)].level >= row->level) {
                --above;
            }
            SelectRow(above);
        }
        return true;
    case VK_SPACE:
        if (row && row->editor == form::Row::Editor::Check) {
            Toggle(form::Row(*row));
        }
        return true;
    case VK_RETURN:
    case VK_F2:
        OpenEditor(selected_);
        return true;
    case VK_DELETE:
        if (row && editable_ && !row->readOnly) {
            owner_->OnGridReset(form::Row(*row));
        }
        return true;
    case VK_ESCAPE:
        owner_->OnGridLeave();
        return true;
    case 'C':
        if (row && GetKeyState(VK_CONTROL) < 0 && OpenClipboard(hwnd_)) {
            EmptyClipboard();
            const size_t bytes = (row->value.size() + 1) * sizeof(wchar_t);
            if (const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
                memcpy(GlobalLock(memory), row->value.c_str(), bytes);
                GlobalUnlock(memory);
                if (!SetClipboardData(CF_UNICODETEXT, memory)) {
                    GlobalFree(memory);
                }
            }
            CloseClipboard();
            return true;
        }
        return false;
    default:
        return false;
    }
}

void PropertyGrid::OnButtonDown(POINT point, bool twice)
{
    if (GetFocus() != hwnd_) {
        SetFocus(hwnd_); // ends the input of another value
    }
    if (Input() || rows_.empty()) {
        return; // its value was refused
    }
    if (point.y >= rowHeight_ && std::abs(point.x - ValueLeft()) <= Scale(3)) {
        SetCapture(hwnd_);
        dividing_ = true;
        return;
    }
    const int index = RowAt(point.y);
    if (index < 0) {
        return;
    }
    SelectRow(index);
    const form::Row row = rows_[static_cast<size_t>(index)];
    if (row.expandable && point.x < ValueLeft() && (twice || point.x < Indent(row))) {
        owner_->OnGridExpand(row, !row.expanded);
        return;
    }
    const bool event = row.type && row.type->kind == vcl::Type::Kind::Event;
    if (event && twice) {
        owner_->OnGridOpen(row);
        return;
    }
    if (point.x < ValueLeft() && !twice) {
        return;
    }
    if (row.editor == form::Row::Editor::Check) {
        if (twice || point.x < ValueLeft() + rowHeight_) {
            Toggle(row);
        }
    } else if (row.color && (twice || point.x < ValueLeft() + rowHeight_) && editable_) {
        PickColor(row);
    } else {
        OpenEditor(index);
    }
}

// --- Rows ---

void PropertyGrid::Show(const std::wstring& title, std::vector<form::Row> rows, bool editable)
{
    CloseEditor(false, true);
    const bool other = title != title_ || rows.size() != rows_.size();
    title_    = title;
    rows_     = std::move(rows);
    editable_ = editable;
    selected_ = -1;
    for (size_t i = 0; i < rows_.size(); ++i) {
        if (EqualNoCase(rows_[i].path + L"|" + rows_[i].element, wanted_)) {
            selected_ = static_cast<int>(i);
        }
    }
    UpdateScrollBar();
    if (selected_ >= 0 && other) {
        SelectRow(selected_);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

const form::Row* PropertyGrid::Selected() const
{
    return selected_ >= 0 && selected_ < static_cast<int>(rows_.size()) ? &rows_[static_cast<size_t>(selected_)] : nullptr;
}

bool PropertyGrid::Has(const std::wstring& path) const
{
    return std::ranges::any_of(rows_, [&path](const form::Row& row) { return EqualNoCase(row.path, path); });
}

void PropertyGrid::Select(const std::wstring& path)
{
    const auto it = std::ranges::find_if(rows_, [&path](const form::Row& row) { return EqualNoCase(row.path, path); });
    if (it != rows_.end()) {
        SelectRow(static_cast<int>(it - rows_.begin()));
    }
}

void PropertyGrid::Edit(const std::wstring& path)
{
    Select(path);
    if (Selected() && EqualNoCase(Selected()->path, path)) {
        OpenEditor(selected_);
    }
}

void PropertyGrid::SelectRow(int index)
{
    if (index < 0 || index >= static_cast<int>(rows_.size())) {
        return;
    }
    selected_ = index;
    const form::Row& row = rows_[static_cast<size_t>(index)];
    wanted_ = row.path + L"|" + row.element;
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int page = std::max(1, static_cast<int>(client.bottom) / rowHeight_ - 1);
    ScrollTo(std::clamp(scroll_, index - page + 1, index));
    InvalidateRect(hwnd_, nullptr, FALSE);
}

int PropertyGrid::ValueLeft() const
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    return MulDiv(client.right, division_, 100);
}

/// Where the name of a row begins, behind the arrow.
int PropertyGrid::Indent(const form::Row& row) const
{
    return Scale(18) + row.level * Scale(14);
}

RECT PropertyGrid::RowRect(int index) const
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int top = rowHeight_ * (index - scroll_ + 1); // the title is above
    return {0, top, client.right, top + rowHeight_};
}

int PropertyGrid::RowAt(int y) const
{
    const int index = y / std::max(1, rowHeight_) - 1 + scroll_;
    return y >= rowHeight_ && index < static_cast<int>(rows_.size()) ? index : -1;
}

void PropertyGrid::UpdateScrollBar()
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int page = std::max(1, static_cast<int>(client.bottom) / std::max(1, rowHeight_) - 1);
    const int size = static_cast<int>(rows_.size());
    scroll_ = std::clamp(scroll_, 0, std::max(0, size - page));
    SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL};
    info.nMax  = std::max(0, size - 1);
    info.nPage = static_cast<UINT>(page);
    info.nPos  = scroll_;
    SetScrollInfo(hwnd_, SB_VERT, &info, TRUE);
}

void PropertyGrid::ScrollTo(int place)
{
    const int before = scroll_;
    scroll_ = place;
    UpdateScrollBar(); // limits it
    if (scroll_ != before) {
        PlaceEditor();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void PropertyGrid::SetFont(HFONT font, UINT dpi)
{
    CloseEditor(false, true);
    font_ = font;
    dpi_  = dpi;
    LOGFONTW bold{};
    GetObjectW(font, sizeof(bold), &bold);
    bold.lfWeight = FW_BOLD;
    if (bold_) {
        DeleteObject(bold_);
    }
    bold_ = CreateFontIndirectW(&bold);
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    rowHeight_ = metrics.tmHeight + Scale(7);
    ApplyTheme();
    UpdateScrollBar();
}

void PropertyGrid::ApplyTheme()
{
    CloseEditor(false, true);
    Theme::ApplyToControl(hwnd_);
    if (checks_) {
        CloseThemeData(checks_);
    }
    checks_ = OpenThemeDataForDpi(hwnd_, L"Button", dpi_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// --- Drawing ---

void PropertyGrid::Paint(HDC dc)
{
    const Palette& colors = Theme::Colors();
    RECT client{};
    GetClientRect(hwnd_, &client);
    FillRect(dc, &client, Theme::Brush(colors.window));
    const int state = SaveDC(dc);
    SetBkMode(dc, TRANSPARENT);
    for (int i = scroll_; i < static_cast<int>(rows_.size()); ++i) {
        const RECT rect = RowRect(i);
        if (rect.top >= client.bottom) {
            break;
        }
        PaintRow(dc, rows_[static_cast<size_t>(i)], rect, i == selected_);
    }
    RECT head{0, 0, client.right, rowHeight_};
    FillRect(dc, &head, Theme::Brush(colors.face));
    SelectObject(dc, font_);
    SetTextColor(dc, colors.faceText);
    InflateRect(&head, -Scale(6), 0);
    DrawTextW(dc, title_.c_str(), static_cast<int>(title_.size()), &head,
              DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    RestoreDC(dc, state);
}

void PropertyGrid::PaintRow(HDC dc, const form::Row& row, const RECT& rect, bool selected)
{
    const Palette& colors = Theme::Colors();
    const int middle = ValueLeft();
    if (selected) {
        const RECT back{0, rect.top, middle, rect.bottom};
        FillRect(dc, &back, Theme::Brush(GetFocus() == hwnd_ || Input() ? colors.selection : colors.inactiveSelection));
    }
    const RECT below{0, rect.bottom - 1, rect.right, rect.bottom};
    FillRect(dc, &below, Theme::Brush(colors.face));
    const RECT line{middle, rect.top, middle + 1, rect.bottom};
    FillRect(dc, &line, Theme::Brush(colors.shadow));

    if (row.expandable) { // an arrow to the right or down
        const int x    = Indent(row) - Scale(9);
        const int y    = (rect.top + rect.bottom) / 2;
        const int size = Scale(3);
        const HPEN pen = CreatePen(PS_SOLID, std::max(1, Scale(1)), colors.text);
        const HGDIOBJ previous = SelectObject(dc, pen);
        if (row.expanded) {
            MoveToEx(dc, x - size, y - size / 2, nullptr);
            LineTo(dc, x, y - size / 2 + size);
            LineTo(dc, x + size + 1, y - size / 2 - 1);
        } else {
            MoveToEx(dc, x - size / 2, y - size, nullptr);
            LineTo(dc, x - size / 2 + size, y);
            LineTo(dc, x - size / 2 - 1, y + size + 1);
        }
        SelectObject(dc, previous);
        DeleteObject(pen);
    }
    SelectObject(dc, font_);
    SetTextColor(dc, row.readOnly ? colors.grayText : colors.text);
    RECT name{Indent(row), rect.top, middle - Scale(3), rect.bottom};
    DrawTextW(dc, row.name.c_str(), static_cast<int>(row.name.size()), &name,
              DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

    RECT value{middle + Scale(5), rect.top, rect.right - Scale(2), rect.bottom};
    if (row.editor == form::Row::Editor::Check && checks_) {
        SIZE size{};
        GetThemePartSize(checks_, dc, BP_CHECKBOX, CBS_UNCHECKEDNORMAL, nullptr, TS_DRAW, &size);
        const int top = (rect.top + rect.bottom - size.cy) / 2;
        const RECT box{value.left, top, value.left + size.cx, top + size.cy};
        const bool off = row.readOnly || !editable_;
        DrawThemeBackground(checks_, dc, BP_CHECKBOX,
                            row.checked ? (off ? CBS_CHECKEDDISABLED : CBS_CHECKEDNORMAL)
                                        : (off ? CBS_UNCHECKEDDISABLED : CBS_UNCHECKEDNORMAL),
                            &box, nullptr);
        value.left = box.right + Scale(5);
    } else if (row.color) {
        const int size = rowHeight_ - Scale(8);
        const int top  = (rect.top + rect.bottom - size) / 2;
        RECT box{value.left, top, value.left + size, top + size};
        const HBRUSH brush = CreateSolidBrush(*row.color);
        FillRect(dc, &box, brush);
        DeleteObject(brush);
        FrameRect(dc, &box, Theme::Brush(colors.grayText));
        value.left = box.right + Scale(5);
    }
    if (row.own && !row.readOnly && row.element.empty()) {
        SelectObject(dc, bold_);
    }
    // What an ancestor sets stands out as well, since resetting leads back to it.
    SetTextColor(dc, row.readOnly || row.editor == form::Row::Editor::None ? colors.grayText
                     : row.inherited                                      ? colors.accent
                                                                          : colors.text);
    DrawTextW(dc, row.value.c_str(), static_cast<int>(std::min<size_t>(row.value.size(), 500)), &value,
              DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
}

// --- Changing values ---

void PropertyGrid::Toggle(const form::Row& row)
{
    if (!editable_ || row.readOnly) {
        return;
    }
    if (const std::wstring problem = owner_->OnGridValue(row, row.checked ? L"False" : L"True"); !problem.empty()) {
        owner_->OnGridMessage(problem);
    }
}

void PropertyGrid::PickColor(const form::Row& row)
{
    static COLORREF custom[16]{};
    CHOOSECOLORW choose{};
    choose.lStructSize  = sizeof(choose);
    choose.hwndOwner    = GetAncestor(hwnd_, GA_ROOT);
    choose.rgbResult    = *row.color;
    choose.lpCustColors = custom;
    choose.Flags        = CC_RGBINIT | CC_FULLOPEN;
    if (!ChooseColorW(&choose)) {
        return;
    }
    std::wstring value = std::to_wstring(choose.rgbResult);
    for (const auto& [name, color] : vcl::ColorNames()) { // a plain color with a name, but none of the system
        if (color == choose.rgbResult) {
            value = name;
            break;
        }
    }
    if (const std::wstring problem = owner_->OnGridValue(row, value); !problem.empty()) {
        owner_->OnGridMessage(problem);
    }
}

void PropertyGrid::OpenEditor(int index, const wchar_t* typed)
{
    using Editor = form::Row::Editor;
    if (index < 0 || index >= static_cast<int>(rows_.size()) || Input()) {
        return;
    }
    const form::Row row = rows_[static_cast<size_t>(index)];
    if (!editable_ || row.readOnly || row.editor == Editor::None) {
        return;
    }
    if (row.editor == Editor::Check) {
        if (!typed) {
            Toggle(row);
        }
        return;
    }
    if (row.editor == Editor::Strings) {
        owner_->OnGridDialog(row);
        return;
    }
    editing_ = row;
    const auto id = reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEditorId));
    HWND input = nullptr;
    if (row.editor == Editor::List) {
        combo_ = CreateWindowExW(0, WC_COMBOBOXW, nullptr, WS_CHILD | WS_VSCROLL | CBS_DROPDOWN | CBS_AUTOHSCROLL, 0, 0,
                                 10, 10, hwnd_, id, GetModuleHandleW(nullptr), nullptr);
        if (!combo_) {
            return;
        }
        SendMessageW(combo_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
        for (const std::wstring& choice : row.choices) {
            SendMessageW(combo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(choice.c_str()));
        }
        SendMessageW(combo_, CB_SETMINVISIBLE, static_cast<WPARAM>(kMaxDropped), 0);
        SetWindowTheme(combo_, Theme::IsDark() ? L"DarkMode_CFD" : nullptr, nullptr);
        SetWindowTextW(combo_, row.value.c_str());
        COMBOBOXINFO info{sizeof(info)};
        GetComboBoxInfo(combo_, &info);
        Theme::ApplyToControl(info.hwndList);
        input = info.hwndItem;
    } else {
        edit_ = CreateWindowExW(0, WC_EDITW, row.value.c_str(), WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10, hwnd_, id,
                                GetModuleHandleW(nullptr), nullptr);
        if (!edit_) {
            return;
        }
        SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
        SendMessageW(edit_, EM_SETLIMITTEXT, 0, 0);
        input = edit_;
    }
    SetWindowSubclass(input, EditProc, 1, reinterpret_cast<DWORD_PTR>(this));
    PlaceEditor();
    ShowWindow(Input(), SW_SHOW);
    SetFocus(input);
    SendMessageW(input, EM_SETSEL, 0, -1);
    if (typed) {
        SendMessageW(input, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(typed));
    }
}

void PropertyGrid::PlaceEditor()
{
    if (!Input()) {
        return;
    }
    const RECT row = RowRect(selected_);
    const int left = ValueLeft() + 1;
    if (combo_) {
        SendMessageW(combo_, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), rowHeight_ - 1 - Scale(6));
        SetWindowPos(combo_, HWND_TOP, left, row.top, row.right - left, rowHeight_, SWP_NOACTIVATE);
        const int wide = std::max<int>(row.right - left, Scale(180));
        SendMessageW(combo_, CB_SETDROPPEDWIDTH, static_cast<WPARAM>(wide), 0);
    } else {
        SetWindowPos(edit_, HWND_TOP, left + Scale(3), row.top + Scale(3), row.right - left - Scale(3),
                     rowHeight_ - Scale(4), SWP_NOACTIVATE);
    }
}

bool PropertyGrid::CloseEditor(bool apply, bool leaving)
{
    const HWND input = Input();
    if (!input || closing_) {
        return true;
    }
    closing_ = true;
    std::wstring value = WindowText(input);
    if (combo_) {
        if (const LRESULT index = SendMessageW(combo_, CB_GETCURSEL, 0, 0); index != CB_ERR) {
            value.resize(static_cast<size_t>(SendMessageW(combo_, CB_GETLBTEXTLEN, static_cast<WPARAM>(index), 0)));
            SendMessageW(combo_, CB_GETLBTEXT, static_cast<WPARAM>(index), reinterpret_cast<LPARAM>(value.data()));
        }
    }
    const form::Row row = editing_;
    std::wstring problem;
    if (apply && value != row.value) {
        // The rows can change with the value, and this must not close the editor as it is refused then.
        problem = owner_->OnGridValue(row, value);
    }
    if (!problem.empty() && !leaving) { // another try
        MessageBoxW(GetAncestor(hwnd_, GA_ROOT), problem.c_str(), row.name.c_str(), MB_OK | MB_ICONERROR);
        closing_ = false;
        SetFocus(input);
        return false;
    }
    combo_ = nullptr;
    edit_  = nullptr;
    DestroyWindow(input);
    closing_ = false;
    if (!problem.empty()) {
        owner_->OnGridMessage(problem);
        MessageBeep(MB_ICONERROR);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
    return true;
}

void PropertyGrid::FinishEdit()
{
    CloseEditor(true, true);
}

LRESULT CALLBACK PropertyGrid::EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self)
{
    auto* grid = reinterpret_cast<PropertyGrid*>(self);
    switch (msg) {
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS; // IsDialogMessageW would take Tab, Enter and Escape
    case WM_KEYDOWN: {
        const bool dropped = grid->combo_ && SendMessageW(grid->combo_, CB_GETDROPPEDSTATE, 0, 0);
        if (wParam == 'A' && GetKeyState(VK_CONTROL) < 0) {
            SendMessageW(hwnd, EM_SETSEL, 0, -1);
            return 0;
        }
        if (wParam == VK_ESCAPE && !dropped) {
            grid->CloseEditor(false, false);
            SetFocus(grid->hwnd_);
            return 0;
        }
        if (wParam == VK_RETURN || wParam == VK_TAB) {
            if (dropped) {
                SendMessageW(grid->combo_, CB_SHOWDROPDOWN, FALSE, 0);
            }
            grid->chosen_ = false;
            if (grid->CloseEditor(true, false)) {
                SetFocus(grid->hwnd_);
            }
            return 0;
        }
        if (!grid->combo_ && (wParam == VK_UP || wParam == VK_DOWN)) { // on to the next row
            if (grid->CloseEditor(true, false)) {
                SetFocus(grid->hwnd_);
                grid->SelectRow(std::clamp(grid->selected_ + (wParam == VK_UP ? -1 : 1), 0,
                                           static_cast<int>(grid->rows_.size()) - 1));
            }
            return 0;
        }
        break;
    }
    case WM_LBUTTONDBLCLK: // the first click has opened the editor
        if (const form::Row row = grid->editing_; row.type && row.type->kind == vcl::Type::Kind::Event) {
            const HWND window = grid->hwnd_;
            grid->CloseEditor(false, true);
            SetFocus(window);
            grid->owner_->OnGridOpen(row);
            return 0;
        }
        break;
    case WM_CHAR: // of the keys above, which would only beep
        if (wParam == VK_RETURN || wParam == VK_ESCAPE || wParam == VK_TAB || wParam == 1) {
            return 0;
        }
        break;
    case WM_KILLFOCUS: {
        const LRESULT result = DefSubclassProc(hwnd, msg, wParam, lParam);
        const HWND next = reinterpret_cast<HWND>(wParam);
        if (!grid->combo_ || (next != grid->combo_ && !IsChild(grid->combo_, next))) {
            grid->CloseEditor(true, true);
        }
        return result;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, EditProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}
