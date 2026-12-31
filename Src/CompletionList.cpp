#include "CompletionList.h"

#include <windowsx.h>

#include <algorithm>
#include <utility>

#include "Icons.h"
#include "SymbolList.h"
#include "TextFile.h"
#include "Theme.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorCompletionList";
constexpr int kListId = 100;
constexpr UINT_PTR kDescribeTimer = 1;
constexpr UINT kDescribeDelay = 80; // ms; not while an arrow key is held down
constexpr int kMaxRows = 12;
constexpr size_t kMaxMeasured = 200; // rows

// Sizes at 96 DPI
constexpr int kIconSize = 16;
constexpr int kMinWidth = 220;
constexpr int kMaxWidth = 520;

std::wstring NameOf(const symbols::Completion& item)
{
    return FromUtf8(item.name);
}

/// With the number of the other functions of this name.
std::wstring TypeOf(const symbols::Completion& item)
{
    std::wstring type = item.kind ? FromUtf8(item.type) : L"keyword";
    if (item.overloads > 0) {
        type += (type.empty() ? L"+" : L"  +") + std::to_wstring(item.overloads);
    }
    return type;
}

} // namespace

CompletionList::~CompletionList()
{
    if (icons_) {
        ImageList_Destroy(icons_);
    }
}

bool CompletionList::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_DROPSHADOW;
    wc.lpfnWndProc   = PopupProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0 && TextTip::Register(instance);
}

bool CompletionList::Create(HWND parent, Owner& owner)
{
    owner_ = &owner;
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    popup_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kClassName, L"Suggestions", WS_POPUP | WS_CLIPCHILDREN, 0, 0,
                             0, 0, GetAncestor(parent, GA_ROOT), nullptr, instance, this);
    if (!popup_ || !tip_.Create(parent)) {
        return false;
    }
    list_ = CreateWindowExW(0, WC_LISTBOXW, L"Suggestions",
                            WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_OWNERDRAWFIXED | LBS_NODATA | LBS_NOINTEGRALHEIGHT, 0, 0,
                            0, 0, popup_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kListId)), instance, nullptr);
    return list_ && SetWindowSubclass(list_, ListProc, 0, reinterpret_cast<DWORD_PTR>(this));
}

void CompletionList::Destroy()
{
    tip_.Destroy();
    if (popup_) {
        DestroyWindow(popup_);
        popup_ = list_ = nullptr;
    }
}

LRESULT CALLBACK CompletionList::PopupProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams));
    }
    auto* self = reinterpret_cast<CompletionList*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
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
    case WM_TIMER:
        if (self && wParam == kDescribeTimer) {
            self->Describe();
        }
        return 0;
    case WM_ERASEBKGND: // seen only as the border
        if (RECT client{}; GetClientRect(hwnd, &client)) {
            FillRect(reinterpret_cast<HDC>(wParam), &client, Theme::Brush(Theme::Colors().shadow));
        }
        return TRUE;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

void CompletionList::Show(std::vector<symbols::Completion> items, const RECT& word, bool guess, bool below)
{
    if (items.empty()) {
        Close();
        return;
    }
    items_ = std::move(items);
    guess_ = guess;
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromRect(&word, MONITOR_DEFAULTTONEAREST), &monitor);
    if (!Open()) {
        GetCursorPos(&mouse_); // the list may open below it
        width_ = 0;
        // Decided for the longest list, as it does not change sides while the user types.
        const int most = kMaxRows * RowHeight() + 2;
        above_ = !below && monitor.rcWork.bottom - word.bottom < most &&
                 word.top - monitor.rcWork.top > monitor.rcWork.bottom - word.bottom;
    }
    width_ = std::max(width_, WidthOf());
    SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list_, LB_SETCOUNT, items_.size(), 0);
    Place(word);
    SendMessageW(list_, LB_SETTOPINDEX, 0, 0);
    SendMessageW(list_, LB_SETCURSEL, 0, 0);
    SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list_, nullptr, TRUE);
    ShowWindow(popup_, SW_SHOWNOACTIVATE);
    SetTimer(popup_, kDescribeTimer, kDescribeDelay, nullptr);
}

/// The names are below the word itself.
void CompletionList::Place(const RECT& word)
{
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromRect(&word, MONITOR_DEFAULTTONEAREST), &monitor);
    const RECT& work = monitor.rcWork;
    const int row    = RowHeight();
    const int rows   = std::min(static_cast<int>(items_.size()), kMaxRows);
    const int room   = above_ ? word.top - work.top : work.bottom - word.bottom;
    const int height = std::clamp(rows * row + 2, row + 2, std::max(row + 2, room));
    const int left   = word.left - Scale(4 + kIconSize + 4) - 1;
    const RECT list{std::max(work.left, std::min<LONG>(left, work.right - width_)),
                    above_ ? word.top - height : word.bottom, width_, height};
    RECT present{};
    GetWindowRect(popup_, &present);
    if (present.left != list.left || present.top != list.top) {
        tip_.Close(); // it follows with the timer
    }
    SetWindowPos(popup_, HWND_TOP, list.left, list.top, width_, height, SWP_NOACTIVATE);
    MoveWindow(list_, 1, 1, width_ - 2, height - 2, TRUE);
}

void CompletionList::Close()
{
    if (popup_ && Open()) {
        pressed_ = false;
        if (GetCapture() == list_) {
            ReleaseCapture();
        }
        KillTimer(popup_, kDescribeTimer);
        tip_.Close();
        ShowWindow(popup_, SW_HIDE);
    }
}

const symbols::Completion* CompletionList::Selected() const
{
    const int row = Open() ? Row() : -1;
    return row >= 0 && static_cast<size_t>(row) < items_.size() ? &items_[static_cast<size_t>(row)] : nullptr;
}

void CompletionList::Select(int row)
{
    guess_ = false;
    SendMessageW(list_, LB_SETCURSEL, static_cast<WPARAM>(std::clamp(row, 0, static_cast<int>(items_.size()) - 1)), 0);
    InvalidateRect(list_, nullptr, FALSE); // a guess looks different
    SetTimer(popup_, kDescribeTimer, kDescribeDelay, nullptr);
}

bool CompletionList::OnKey(WPARAM key)
{
    RECT client{};
    GetClientRect(list_, &client);
    const int page = std::max(1, static_cast<int>(client.bottom) / RowHeight() - 1);
    const int last = static_cast<int>(items_.size()) - 1;
    const int row  = Row();
    switch (key) {
    case VK_UP:
        Select(row > 0 ? row - 1 : last);
        return true;
    case VK_DOWN:
        Select(row < last ? row + 1 : 0);
        return true;
    case VK_PRIOR:
        Select(row - page);
        return true;
    case VK_NEXT:
        Select(row + page);
        return true;
    default:
        return false;
    }
}

void CompletionList::OnWheel(WPARAM wParam, LPARAM lParam)
{
    SendMessageW(list_, WM_MOUSEWHEEL, wParam, lParam);
}

/// Shows the declaration of the selected row beside the list.
void CompletionList::Describe()
{
    KillTimer(popup_, kDescribeTimer);
    if (const symbols::Completion* item = Selected()) {
        RECT list{};
        GetWindowRect(popup_, &list);
        tip_.Show(owner_->OnDescribe(*item), list, TextTip::Side::Beside);
    }
}

/// A click chooses the row under the mouse. The list itself would take the focus.
bool CompletionList::OnMouse(UINT msg, LPARAM lParam)
{
    if (msg != WM_LBUTTONDOWN && msg != WM_LBUTTONDBLCLK && msg != WM_LBUTTONUP) {
        return false;
    }
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    RECT client{};
    GetClientRect(list_, &client);
    const int row = static_cast<int>(SendMessageW(list_, LB_GETTOPINDEX, 0, 0)) + point.y / RowHeight();
    const bool on = PtInRect(&client, point) && row < static_cast<int>(items_.size());
    if (msg != WM_LBUTTONUP) {
        pressed_ = on;
        if (on) {
            Select(row);
        }
    } else if (std::exchange(pressed_, false) && on) {
        Select(row);
        owner_->OnCompletionChosen();
    }
    return true;
}

LRESULT CALLBACK CompletionList::ListProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<CompletionList*>(data);
    if (self.OnMouse(msg, lParam)) {
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, ListProc, id);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

/// The icon, the name, and on the right in gray the type.
void CompletionList::DrawRow(const DRAWITEMSTRUCT& draw) const
{
    if (draw.itemID >= items_.size()) {
        return;
    }
    const symbols::Completion& item = items_[draw.itemID];
    const Palette& colors  = Theme::Colors();
    const bool selected    = (draw.itemState & ODS_SELECTED) && !guess_;
    const bool highlighted = selected && !Theme::IsDark();
    FillRect(draw.hDC, &draw.rcItem, Theme::Brush(selected ? colors.selection : colors.window));
    if ((draw.itemState & ODS_SELECTED) && guess_) {
        FrameRect(draw.hDC, &draw.rcItem, Theme::Brush(colors.grayText));
    }
    RECT rect = draw.rcItem;
    InflateRect(&rect, -Scale(4), 0);
    const int icon = Scale(kIconSize);
    if (item.kind) {
        ImageList_Draw(icons_, static_cast<int>(symbols::IconOf(*item.kind)), draw.hDC, rect.left,
                       (rect.top + rect.bottom - icon) / 2, ILD_NORMAL);
    }
    rect.left += icon + Scale(4);

    constexpr UINT kFormat = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
    const HGDIOBJ previous = SelectObject(draw.hDC, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(draw.hDC, TRANSPARENT);
    SetTextColor(draw.hDC, highlighted ? GetSysColor(COLOR_HIGHLIGHTTEXT) : colors.text);
    const std::wstring name = NameOf(item);
    SIZE size{};
    GetTextExtentPoint32W(draw.hDC, name.c_str(), static_cast<int>(name.size()), &size);
    DrawTextW(draw.hDC, name.c_str(), -1, &rect, kFormat);
    rect.left += size.cx + Scale(16);
    if (rect.left < rect.right) {
        SetTextColor(draw.hDC, highlighted ? GetSysColor(COLOR_HIGHLIGHTTEXT) : colors.grayText);
        DrawTextW(draw.hDC, TypeOf(item).c_str(), -1, &rect, kFormat | DT_RIGHT);
    }
    SelectObject(draw.hDC, previous);
}

int CompletionList::WidthOf() const
{
    HDC dc = GetDC(popup_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    LONG widest = 0;
    for (size_t i = 0; i < std::min(items_.size(), kMaxMeasured); ++i) {
        const std::wstring text = NameOf(items_[i]) + TypeOf(items_[i]);
        SIZE size{};
        GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
        widest = std::max(widest, size.cx);
    }
    SelectObject(dc, previous);
    ReleaseDC(popup_, dc);
    const int around = Scale(4 + kIconSize + 4 + 16 + 4) + 2 + GetSystemMetrics(SM_CXVSCROLL);
    return std::clamp(static_cast<int>(widest) + around, Scale(kMinWidth), Scale(kMaxWidth));
}

int CompletionList::RowHeight() const
{
    return std::max(1, static_cast<int>(SendMessageW(list_, LB_GETITEMHEIGHT, 0, 0)));
}

void CompletionList::SetFont(HFONT font, UINT dpi)
{
    Close();
    font_ = font;
    dpi_  = dpi;
    HDC dc = GetDC(popup_);
    const HGDIOBJ previous = SelectObject(dc, font);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    ReleaseDC(popup_, dc);
    SendMessageW(list_, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
    SendMessageW(list_, LB_SETITEMHEIGHT, 0, metrics.tmHeight + Scale(5));
    tip_.SetFont(font, dpi);
    ApplyTheme();
}

void CompletionList::ApplyTheme()
{
    if (icons_) {
        ImageList_Destroy(icons_);
    }
    icons_ = CreateIcons(Scale(kIconSize), Theme::IsDark());
    Theme::ApplyToControl(list_);
    InvalidateRect(popup_, nullptr, TRUE);
    tip_.ApplyTheme();
}
