#include "SymbolBar.h"

#include <windowsx.h>

#include <algorithm>
#include <utility>

#include "ClearButton.h"
#include "TextFile.h"
#include "Theme.h"

namespace {

constexpr wchar_t kClassName[]      = L"CbprojEditorSymbolBar";
constexpr wchar_t kPopupClassName[] = L"CbprojEditorSymbolList";
constexpr int kListId = 100;

// Sizes at 96 DPI
constexpr int kPadding      = 4;   // around the row
constexpr int kIconSize     = 16;
constexpr int kMinListWidth = 320; // in a narrow window the list is wider than the field
constexpr int kMaxRows      = 24;

} // namespace

SymbolBar::~SymbolBar()
{
    if (icons_) {
        ImageList_Destroy(icons_);
    }
}

bool SymbolBar::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc)) {
        return false;
    }
    wc.style         = CS_DROPSHADOW;
    wc.lpfnWndProc   = PopupProc;
    wc.lpszClassName = kPopupClassName;
    return RegisterClassExW(&wc) != 0;
}

bool SymbolBar::Create(HWND parent, int id, Owner& owner)
{
    owner_ = &owner;
    return CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, nullptr, WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           this) != nullptr;
}

LRESULT CALLBACK SymbolBar::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<SymbolBar*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<SymbolBar*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT SymbolBar::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_CREATE:
        return CreateControls() ? 0 : -1;
    case WM_DESTROY:
        DestroyWindow(popup_);
        return 0;
    case WM_SIZE:
        Layout();
        return 0;
    case WM_SETFOCUS:
        SetFocus(edit_);
        return 0;
    case WM_COMMAND:
        if (LOWORD(wParam) == kEdit && HIWORD(wParam) == EN_CHANGE) {
            if (HasFocus()) {
                OpenList();
            }
        } else if (LOWORD(wParam) == kDrop && HIWORD(wParam) == BN_CLICKED) {
            const bool open = Open();
            SetFocus(edit_);
            if (open) {
                Close();
            } else {
                OpenList();
            }
        }
        return 0;
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case WM_CTLCOLORBTN: {
        const Palette& colors = Theme::Colors();
        SetTextColor(reinterpret_cast<HDC>(wParam), colors.faceText);
        SetBkColor(reinterpret_cast<HDC>(wParam), colors.face);
        return reinterpret_cast<LRESULT>(Theme::Brush(colors.face));
    }
    case WM_ERASEBKGND: {
        RECT client{};
        GetClientRect(hwnd_, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client, Theme::Brush(Theme::Colors().face));
        return TRUE;
    }
    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

LRESULT CALLBACK SymbolBar::PopupProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams));
    }
    const auto* self = reinterpret_cast<const SymbolBar*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_CTLCOLORLISTBOX:
        return Theme::ColorText(wParam);
    case WM_DRAWITEM:
        if (self) {
            self->DrawRow(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        }
        return TRUE;
    case WM_ERASEBKGND: // seen only as the border
        if (RECT client{}; GetClientRect(hwnd, &client)) {
            FillRect(reinterpret_cast<HDC>(wParam), &client, Theme::Brush(Theme::Colors().shadow));
        }
        return TRUE;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

bool SymbolBar::CreateControls()
{
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    // Without WS_TABSTOP, as Tab and F6 go from pane to pane.
    edit_ = CreateWindowExW(WS_EX_CLIENTEDGE, WC_EDITW, L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0, hwnd_,
                            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEdit)), instance, nullptr);
    drop_ = CreateWindowExW(0, WC_BUTTONW, L"\u25BE", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd_,
                            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kDrop)), instance, nullptr);
    popup_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kPopupClassName, L"Symbols", WS_POPUP | WS_CLIPCHILDREN,
                             0, 0, 0, 0, GetAncestor(hwnd_, GA_ROOT), nullptr, instance, this);
    tips_ = CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT,
                            CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hwnd_, nullptr, instance, nullptr);
    if (!edit_ || !drop_ || !popup_ || !tips_) {
        return false;
    }
    list_ = CreateWindowExW(0, WC_LISTBOXW, L"Symbols",
                            WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_OWNERDRAWFIXED | LBS_NODATA | LBS_NOINTEGRALHEIGHT, 0, 0,
                            0, 0, popup_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kListId)), instance, nullptr);
    if (!list_) {
        return false;
    }
    SetWindowSubclass(edit_, EditProc, 0, reinterpret_cast<DWORD_PTR>(this));
    SetWindowSubclass(list_, ListProc, 0, reinterpret_cast<DWORD_PTR>(this));
    AddClearButton(edit_);
    TTTOOLINFOW info{};
    info.cbSize   = sizeof(info);
    info.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
    info.hwnd     = hwnd_;
    info.uId      = reinterpret_cast<UINT_PTR>(drop_);
    info.lpszText = const_cast<LPWSTR>(L"Symbols of this file (Alt+M)");
    SendMessageW(tips_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
    UpdateHint();
    return true;
}

// --- The symbols ---

void SymbolBar::SetSymbols(std::shared_ptr<const symbols::FileSymbols> file)
{
    symbols_.clear();
    shown_.clear();
    current_ = nullptr;
    if (file) {
        for (const symbols::Listed& listed : symbols::List({file})) {
            // A class that is only announced is defined elsewhere.
            if (listed.symbol->definition || listed.symbol->kind != symbols::Symbol::Kind::Class) {
                symbols_.push_back(listed.symbol);
            }
        }
    }
    file_ = std::move(file);
    SetCaret(position_, line_);
    if (!Open()) {
        return;
    }
    if (symbols_.empty()) {
        Close();
    } else {
        Fill();
    }
}

void SymbolBar::SetCaret(size_t position, size_t line)
{
    position_ = position;
    line_     = line;
    current_  = file_ ? symbols::SymbolAt(*file_, position, line) : nullptr;
    UpdateHint();
}

void SymbolBar::UpdateHint()
{
    std::wstring hint = current_ ? FromUtf8(current_->Label()) : L"Go to a symbol of this file";
    if (hint != hint_) {
        hint_ = std::move(hint);
        SendMessageW(edit_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(hint_.c_str()));
    }
}

std::string SymbolBar::Filter() const
{
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(edit_)) + 1, L'\0');
    text.resize(static_cast<size_t>(GetWindowTextW(edit_, text.data(), static_cast<int>(text.size()))));
    return ToUtf8(text);
}

/// Without a filter all but the values of enumerations, and the one at the caret is selected.
void SymbolBar::Fill()
{
    const symbols::Pattern pattern(Filter());
    shown_.clear();
    int selected = 0;
    auto best = symbols::Pattern::Rank::None;
    for (const symbols::Symbol* symbol : symbols_) {
        if (pattern.Empty()) {
            if (symbol->kind == symbols::Symbol::Kind::Enumerator) {
                continue;
            }
            if (symbol == current_) {
                selected = static_cast<int>(shown_.size());
            }
        } else {
            const auto rank = pattern.Match(*symbol);
            if (rank == symbols::Pattern::Rank::None) {
                continue;
            }
            if (rank < best) {
                best     = rank;
                selected = static_cast<int>(shown_.size());
            }
        }
        shown_.push_back(symbol);
    }
    SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list_, LB_SETCOUNT, std::max<size_t>(shown_.size(), 1), 0); // without any there is a note, see DrawRow()
    PlaceList();
    if (!shown_.empty()) {
        RECT client{};
        GetClientRect(list_, &client);
        const int rows = client.bottom / std::max(1, ListRowHeight());
        SendMessageW(list_, LB_SETTOPINDEX, static_cast<WPARAM>(std::max(0, selected - rows / 2)), 0);
        SendMessageW(list_, LB_SETCURSEL, static_cast<WPARAM>(selected), 0);
    }
    SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list_, nullptr, TRUE);
}

// --- The list ---

void SymbolBar::OpenList()
{
    if (!Open()) {
        owner_->OnListSymbols();
        if (symbols_.empty()) {
            return;
        }
        GetCursorPos(&mouse_); // the list may open below it
    }
    Fill();
    ShowWindow(popup_, SW_SHOWNOACTIVATE);
}

/// Below the field, or above it if there is more room.
void SymbolBar::PlaceList()
{
    RECT field{};
    GetWindowRect(edit_, &field);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromRect(&field, MONITOR_DEFAULTTONEAREST), &monitor);
    const RECT& work = monitor.rcWork;
    const int row    = ListRowHeight();
    const int rows   = std::clamp(static_cast<int>(shown_.size()), 1, kMaxRows);
    const int below  = work.bottom - field.bottom;
    const int above  = field.top - work.top;
    const bool under = below >= std::min(above, rows * row + 2);
    const int height = std::clamp(rows * row + 2, row + 2, std::max(row + 2, under ? below : above));
    const int width  = std::max<int>(field.right - field.left, Scale(kMinListWidth));
    const int left   = std::max(work.left, std::min(field.left, work.right - width));
    SetWindowPos(popup_, HWND_TOP, left, under ? field.bottom : field.top - height, width, height, SWP_NOACTIVATE);
    MoveWindow(list_, 1, 1, width - 2, height - 2, TRUE);
}

void SymbolBar::Close()
{
    if (Open()) {
        pressed_ = false;
        if (GetCapture() == list_) {
            ReleaseCapture();
        }
        ShowWindow(popup_, SW_HIDE);
    }
}

void SymbolBar::Select(int row)
{
    if (!shown_.empty()) {
        SendMessageW(list_, LB_SETCURSEL,
                     static_cast<WPARAM>(std::clamp(row, 0, static_cast<int>(shown_.size()) - 1)), 0);
    }
}

void SymbolBar::Choose()
{
    const LRESULT row = SendMessageW(list_, LB_GETCURSEL, 0, 0);
    if (!Open() || row < 0 || static_cast<size_t>(row) >= shown_.size()) {
        MessageBeep(MB_OK);
        return;
    }
    const TextPosition position = shown_[static_cast<size_t>(row)]->position;
    Leave();
    owner_->OnSymbolChosen(position);
}

void SymbolBar::Leave()
{
    Close();
    owner_->OnLeaveSymbols(); // which removes the text
}

void SymbolBar::Focus()
{
    SetFocus(edit_);
    SendMessageW(edit_, EM_SETSEL, 0, -1);
    OpenList();
}

/// Returns whether the key is one for the list.
bool SymbolBar::OnKey(WPARAM key)
{
    const int row = static_cast<int>(SendMessageW(list_, LB_GETCURSEL, 0, 0));
    RECT client{};
    GetClientRect(list_, &client);
    const int page = std::max(1, static_cast<int>(client.bottom) / std::max(1, ListRowHeight()) - 1);
    switch (key) {
    case VK_RETURN:
        if (Open()) {
            Choose();
        } else {
            OpenList();
        }
        return true;
    case VK_ESCAPE:
        Leave();
        return true;
    case VK_UP:
    case VK_DOWN:
    case VK_PRIOR:
    case VK_NEXT:
        if (Open()) {
            Select(row + (key == VK_UP ? -1 : key == VK_DOWN ? 1 : key == VK_PRIOR ? -page : page));
        } else {
            OpenList();
        }
        return true;
    default:
        return false;
    }
}

LRESULT CALLBACK SymbolBar::EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<SymbolBar*>(data);
    switch (msg) {
    case WM_GETDLGCODE:
        // Otherwise IsDialogMessageW makes commands of the main window from them.
        if (const auto* message = reinterpret_cast<const MSG*>(lParam);
            message && (message->wParam == VK_RETURN || message->wParam == VK_ESCAPE)) {
            return DLGC_WANTMESSAGE;
        }
        break;
    case WM_KEYDOWN:
        if (self.OnKey(wParam)) {
            return 0;
        }
        break;
    case WM_SYSKEYDOWN:
        if (wParam == VK_DOWN || wParam == VK_UP) { // as in a combo box
            if (self.Open()) {
                self.Close();
            } else {
                self.OpenList();
            }
            return 0;
        }
        break;
    case WM_SYSKEYUP:
        if (wParam == VK_MENU && self.Open()) { // of Alt+M, and not to open the menu
            return 0;
        }
        break;
    case WM_CHAR:
        if (wParam == L'\r' || wParam == VK_ESCAPE) { // done above; the control would beep
            return 0;
        }
        break;
    case WM_MOUSEWHEEL:
        if (self.Open()) {
            return SendMessageW(self.list_, msg, wParam, lParam);
        }
        break;
    case WM_LBUTTONUP: {
        const LRESULT result = DefSubclassProc(hwnd, msg, wParam, lParam);
        if (!self.Open()) {
            self.OpenList();
        }
        return result;
    }
    case WM_KILLFOCUS: {
        const auto next = reinterpret_cast<HWND>(wParam);
        if (next && IsChild(self.hwnd_, next)) { // the button, which returns the focus
            break;
        }
        self.Close();
        const LRESULT result = DefSubclassProc(hwnd, msg, wParam, lParam);
        if (next) { // not another program
            SetWindowTextW(hwnd, L"");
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

/// The row under the mouse is the selected one, and a click chooses it. The list itself would take the focus.
bool SymbolBar::OnListMouse(UINT msg, LPARAM lParam)
{
    // First of all, as the messages that are sent to the list below come through here, too.
    if (msg != WM_MOUSEMOVE && msg != WM_LBUTTONDOWN && msg != WM_LBUTTONDBLCLK && msg != WM_LBUTTONUP) {
        return false;
    }
    POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    RECT client{};
    GetClientRect(list_, &client);
    const LRESULT top = SendMessageW(list_, LB_GETTOPINDEX, 0, 0);
    const int row     = static_cast<int>(top) + point.y / std::max(1, ListRowHeight());
    const bool on     = PtInRect(&client, point) && row < static_cast<int>(shown_.size());
    switch (msg) {
    case WM_MOUSEMOVE:
        ClientToScreen(list_, &point);
        if (point.x != mouse_.x || point.y != mouse_.y) { // Windows also sends it when only the list has moved
            mouse_ = point;
            if (on && row != SendMessageW(list_, LB_GETCURSEL, 0, 0)) {
                Select(row);
            }
        }
        return true;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        if (on) {
            Select(row);
            pressed_ = true;
        }
        return true;
    case WM_LBUTTONUP:
        if (std::exchange(pressed_, false) && on) {
            Select(row);
            Choose();
        }
        return true;
    default:
        return false;
    }
}

LRESULT CALLBACK SymbolBar::ListProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<SymbolBar*>(data);
    if (self.OnListMouse(msg, lParam)) {
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, ListProc, id);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

/// The icon, the name with its scope, and on the right in gray the line.
void SymbolBar::DrawRow(const DRAWITEMSTRUCT& draw) const
{
    const Palette& colors = Theme::Colors();
    constexpr UINT kFormat = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX;
    if (draw.itemID >= shown_.size()) {
        RECT rect = draw.rcItem;
        FillRect(draw.hDC, &rect, Theme::Brush(colors.window));
        InflateRect(&rect, -Scale(4), 0);
        SetBkMode(draw.hDC, TRANSPARENT);
        SetTextColor(draw.hDC, colors.grayText);
        DrawTextW(draw.hDC, L"No matches", -1, &rect, kFormat | DT_END_ELLIPSIS);
        return;
    }
    const symbols::Symbol& symbol = *shown_[draw.itemID];
    const bool selected    = draw.itemState & ODS_SELECTED;
    const bool highlighted = selected && !Theme::IsDark();
    FillRect(draw.hDC, &draw.rcItem, Theme::Brush(selected ? colors.selection : colors.window));
    RECT rect = draw.rcItem;
    InflateRect(&rect, -Scale(4), 0);
    const int icon = Scale(kIconSize);
    ImageList_Draw(icons_, static_cast<int>(symbols::IconOf(symbol)), draw.hDC, rect.left,
                   (rect.top + rect.bottom - icon) / 2, ILD_NORMAL);
    rect.left += icon + Scale(4);

    const HGDIOBJ previous = SelectObject(draw.hDC, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(draw.hDC, TRANSPARENT);
    SetTextColor(draw.hDC, highlighted ? GetSysColor(COLOR_HIGHLIGHTTEXT) : colors.grayText);
    const std::wstring line = std::to_wstring(symbol.position.line + 1);
    SIZE size{};
    GetTextExtentPoint32W(draw.hDC, line.c_str(), static_cast<int>(line.size()), &size);
    DrawTextW(draw.hDC, line.c_str(), -1, &rect, kFormat | DT_RIGHT);
    rect.right -= size.cx + Scale(8);
    SetTextColor(draw.hDC, highlighted ? GetSysColor(COLOR_HIGHLIGHTTEXT) : colors.text);
    DrawTextW(draw.hDC, FromUtf8(symbol.Label()).c_str(), -1, &rect, kFormat | DT_END_ELLIPSIS);
    SelectObject(draw.hDC, previous);
}

// --- Appearance ---

int SymbolBar::TextHeight() const
{
    TEXTMETRICW metrics{};
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    return metrics.tmHeight;
}

void SymbolBar::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    Close();
    for (const HWND control : {edit_, drop_, list_}) {
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    SendMessageW(list_, LB_SETITEMHEIGHT, 0, ListRowHeight());
    ApplyTheme();
    Layout();
}

void SymbolBar::ApplyTheme()
{
    if (icons_) {
        ImageList_Destroy(icons_);
    }
    icons_ = CreateIcons(Scale(kIconSize), Theme::IsDark());
    for (const HWND control : {edit_, drop_, list_, tips_}) {
        Theme::ApplyToControl(control);
    }
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void SymbolBar::Layout()
{
    Close();
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int pad    = Scale(kPadding);
    const int height = RowHeight(); // the button is square
    const int width  = std::max(0, static_cast<int>(client.right) - 2 * pad - height);
    MoveWindow(edit_, pad, pad, width, height, TRUE);
    MoveWindow(drop_, pad + width, pad, height, height, TRUE);
}
