#include "DocumentTabs.h"

#include <commctrl.h>
#include <windowsx.h>
#include <uxtheme.h>

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <utility>

#include "Theme.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorDocumentTabs";
constexpr int kPadding   = 10;  // at 96 DPI, left of a name
constexpr int kCross     = 16;  // at 96 DPI, the button for closing and the one for keeping
constexpr int kCrossGap  = 4;   // at 96 DPI, on both sides of it
constexpr int kMaxName   = 260; // at 96 DPI
constexpr int kAccent    = 2;   // at 96 DPI, the line above the active tab
constexpr int kMoreWidth = 22;  // at 96 DPI
constexpr int kWheelStep = 60;  // at 96 DPI

} // namespace

DocumentTabs::~DocumentTabs()
{
    if (italic_) {
        DeleteObject(italic_);
    }
}

bool DocumentTabs::Register(HINSTANCE instance)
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

bool DocumentTabs::Create(HWND parent, int id, Owner& owner)
{
    owner_ = &owner;
    if (!CreateWindowExW(0, kClassName, L"Documents", WS_CHILD, 0, 0, 0, 0, parent,
                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), this)) {
        return false;
    }
    tips_ = CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT,
                            CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hwnd_, nullptr, GetModuleHandleW(nullptr),
                            nullptr);
    if (!tips_) {
        return false;
    }
    TTTOOLINFOW info{};
    info.cbSize   = sizeof(info);
    info.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
    info.hwnd     = hwnd_;
    info.uId      = reinterpret_cast<UINT_PTR>(hwnd_);
    info.lpszText = LPSTR_TEXTCALLBACKW;
    SendMessageW(tips_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
    return true;
}

LRESULT CALLBACK DocumentTabs::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<DocumentTabs*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<DocumentTabs*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT DocumentTabs::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; // for the messages of the mouse
    switch (msg) {
    case WM_SIZE:
        ScrollTo(scroll_);
        ScrollIntoView(active_);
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
    case WM_NOTIFY:
        if (auto& tip = *reinterpret_cast<NMTTDISPINFOW*>(lParam); tip.hdr.hwndFrom == tips_ && tip.hdr.code == TTN_GETDISPINFOW) {
            tip.lpszText = hot_.tab == kMore         ? const_cast<LPWSTR>(L"All open files")
                           : hot_.tab >= tabs_.size() ? const_cast<LPWSTR>(L"")
                           : hot_.part == Part::Keep  ? const_cast<LPWSTR>(L"Keep Open (Ctrl+Alt+Home)")
                                                      : tabs_[hot_.tab].tip.data();
        }
        return 0;
    case WM_LBUTTONDOWN: {
        const Hit hit = HitAt(point);
        clicked_ = hit.part;
        if (hit.tab == kMore) {
            ShowList();
            return 0;
        }
        if (hit.tab == kNone) {
            return 0;
        }
        SetCapture(hwnd_);
        pressed_  = hit;
        pressedX_ = point.x;
        InvalidateRect(hwnd_, nullptr, FALSE);
        if (hit.part == Part::Name) {
            owner_->OnTabSelected(hit.tab);
        }
        return 0;
    }
    case WM_LBUTTONDBLCLK:
        // After a click on a button another part may have come under the mouse.
        if (clicked_ == Part::Keep) {
            return 0;
        }
        if (const Hit hit = HitAt(point); hit.tab < tabs_.size() && hit.part == Part::Name && clicked_ == Part::Name) {
            if (wParam & MK_CONTROL) {
                owner_->OnTabFloated(hit.tab);
            } else {
                owner_->OnTabMaximized(hit.tab);
            }
        } else { // the second one of two quick clicks
            return HandleMessage(WM_LBUTTONDOWN, wParam, lParam);
        }
        return 0;
    case WM_LBUTTONUP:
        if (const Hit pressed = pressed_; pressed.tab != kNone) {
            ReleaseCapture();
            if (HitAt(point) != pressed) {
                return 0;
            }
            if (pressed.part == Part::Cross) {
                owner_->OnTabClosed(pressed.tab);
            } else if (pressed.part == Part::Keep) {
                owner_->OnTabKept(pressed.tab);
            }
        }
        return 0;
    case WM_CAPTURECHANGED:
        pressed_  = {};
        dragging_ = false;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_MBUTTONDOWN:
        middle_ = HitAt(point).tab;
        return 0;
    case WM_MBUTTONUP:
        if (const size_t tab = std::exchange(middle_, kNone); tab < tabs_.size() && HitAt(point).tab == tab) {
            owner_->OnTabClosed(tab);
        }
        return 0;
    case WM_CONTEXTMENU: {
        POINT inside = point;
        ScreenToClient(hwnd_, &inside);
        if (const Hit hit = HitAt(inside); hit.tab < tabs_.size()) {
            owner_->OnTabMenu(hit.tab, point);
        }
        return 0;
    }
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        const int delta = GET_WHEEL_DELTA_WPARAM(wParam) * (msg == WM_MOUSEWHEEL ? -1 : 1);
        ScrollTo(scroll_ + MulDiv(delta, Scale(kWheelStep), WHEEL_DELTA));
        return 0;
    }
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&track);
        SetHot(HitAt(point));
        if (pressed_.tab < tabs_.size() && pressed_.part == Part::Name) {
            Drag(point);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        SetHot({});
        return 0;
    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

void DocumentTabs::Set(std::vector<Tab> tabs, size_t active)
{
    active = active < tabs.size() ? active : kNone;
    if (tabs == tabs_ && active == active_) {
        return;
    }
    const bool resized = tabs != tabs_;
    tabs_   = std::move(tabs);
    active_ = active;
    if (resized) {
        hot_ = {}; // another one may be under the mouse
        Measure();
        ScrollTo(scroll_);
    }
    ScrollIntoView(active_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void DocumentTabs::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    if (italic_) {
        DeleteObject(italic_);
    }
    LOGFONTW info{};
    GetObjectW(font, sizeof(info), &info);
    info.lfItalic = TRUE;
    italic_ = CreateFontIndirectW(&info);
    SendMessageW(tips_, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
    Measure();
    ScrollTo(scroll_);
    ScrollIntoView(active_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void DocumentTabs::ApplyTheme()
{
    Theme::ApplyToControl(tips_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

int DocumentTabs::Height() const
{
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    return metrics.tmHeight + Scale(12);
}

// --- Places ---

/// The widths of the tabs, which have room for the cross even where it is not shown, so that nothing moves.
void DocumentTabs::Measure()
{
    ends_.clear();
    previewWidth_ = 0;
    HDC dc = GetDC(hwnd_);
    const int state = SaveDC(dc);
    int end = 0;
    for (const Tab& tab : tabs_) {
        SelectObject(dc, tab.preview && italic_ ? italic_ : font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
        SIZE size{};
        GetTextExtentPoint32W(dc, tab.name.c_str(), static_cast<int>(tab.name.size()), &size);
        const int width =
            Scale(kPadding) + std::min<int>(size.cx + Scale(2), Scale(kMaxName)) + Scale(kCross + 2 * kCrossGap);
        if (HasPreview() && &tab == &tabs_.back()) {
            previewWidth_ = width + Scale(kCross);
        } else {
            end += width;
            ends_.push_back(end);
        }
    }
    RestoreDC(dc, state);
    ReleaseDC(hwnd_, dc);
}

/// The preview leaves half of the width to the others.
int DocumentTabs::PreviewWidth() const
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    return std::min<int>(previewWidth_, ends_.empty() ? client.right : client.right / 2);
}

bool DocumentTabs::HasMore() const
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    return !ends_.empty() && ends_.back() > client.right - PreviewWidth();
}

/// For those on the left, without the preview and the arrow, which is there only if it is needed.
int DocumentTabs::RoomForTabs() const
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    return std::max<int>(0, client.right - PreviewWidth() - (HasMore() ? Scale(kMoreWidth) : 0));
}

void DocumentTabs::ScrollTo(int scroll)
{
    const int most = ends_.empty() ? 0 : std::max(0, ends_.back() - RoomForTabs());
    scroll = std::clamp(scroll, 0, most);
    if (scroll != scroll_) {
        scroll_ = scroll;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void DocumentTabs::ScrollIntoView(size_t index)
{
    if (index >= ends_.size()) {
        return;
    }
    const int start = index > 0 ? ends_[index - 1] : 0;
    if (ends_[index] - scroll_ > RoomForTabs()) {
        ScrollTo(ends_[index] - RoomForTabs());
    }
    if (start < scroll_) {
        ScrollTo(start);
    }
}

RECT DocumentTabs::TabRect(size_t index) const
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    if (index >= ends_.size()) { // the preview
        const int left = RoomForTabs();
        return {left, 0, left + PreviewWidth(), client.bottom};
    }
    return {(index > 0 ? ends_[index - 1] : 0) - scroll_, 0, ends_[index] - scroll_, client.bottom};
}

RECT DocumentTabs::CrossRect(const RECT& tab) const
{
    const int size = Scale(kCross);
    const LONG right = tab.right - Scale(kCrossGap);
    const LONG top   = (tab.top + tab.bottom - size) / 2;
    return {right - size, top, right, top + size};
}

/// Only the preview has it, left of the cross.
RECT DocumentTabs::KeepRect(const RECT& tab) const
{
    RECT keep = CrossRect(tab);
    OffsetRect(&keep, -Scale(kCross), 0);
    return keep;
}

/// Empty if there is room for all tabs.
RECT DocumentTabs::MoreRect() const
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    return {client.right - (HasMore() ? Scale(kMoreWidth) : 0), 0, client.right, client.bottom};
}

DocumentTabs::Hit DocumentTabs::HitAt(POINT point) const
{
    if (const RECT more = MoreRect(); PtInRect(&more, point)) {
        return {kMore};
    }
    const bool kept = point.x < RoomForTabs();
    for (size_t i = kept ? 0 : ends_.size(); i < (kept ? ends_.size() : tabs_.size()); ++i) {
        if (const RECT tab = TabRect(i); PtInRect(&tab, point)) {
            const RECT cross = CrossRect(tab);
            const RECT keep  = KeepRect(tab);
            return {i, PtInRect(&cross, point)           ? Part::Cross
                       : !kept && PtInRect(&keep, point) ? Part::Keep
                                                         : Part::Name};
        }
    }
    return {};
}

void DocumentTabs::SetHot(Hit hit)
{
    if (hit == hot_) {
        return;
    }
    if (hit.tab != hot_.tab || (hit.part == Part::Keep) != (hot_.part == Part::Keep)) {
        SendMessageW(tips_, TTM_POP, 0, 0); // the next one has another text
    }
    hot_ = hit;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

/// Swaps places once the mouse is so far in the other tab that it stays in the dragged one after that. The preview is
/// kept once the mouse leaves it to the left, and is dragged on from there.
void DocumentTabs::Drag(POINT point)
{
    if (!dragging_ && std::abs(point.x - pressedX_) < GetSystemMetrics(SM_CXDRAG)) {
        return;
    }
    dragging_ = true;
    const size_t from = pressed_.tab;
    if (from >= ends_.size()) {
        if (point.x < TabRect(from).left) {
            owner_->OnTabKept(from);
        }
        return;
    }
    const RECT own    = TabRect(from);
    const LONG width  = own.right - own.left;
    size_t to = from;
    for (size_t i = 0; i < ends_.size(); ++i) {
        const RECT other = TabRect(i);
        if (i < from && point.x < other.left + width) {
            to = i;
            break;
        }
        if (i > from && point.x >= other.right - width) {
            to = i;
        }
    }
    if (to != from) {
        pressed_.tab = to;
        owner_->OnTabMoved(from, to);
    }
}

void DocumentTabs::ShowList()
{
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < tabs_.size(); ++i) {
        std::wstring text;
        for (const wchar_t c : tabs_[i].name) {
            text.append(c == L'&' ? 2 : 1, c);
        }
        AppendMenuW(menu, MF_STRING | (i == active_ ? MF_CHECKED : 0), i + 1, text.c_str());
    }
    RECT more = MoreRect();
    MapWindowPoints(hwnd_, nullptr, reinterpret_cast<POINT*>(&more), 2);
    const auto chosen = static_cast<size_t>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTALIGN,
                                                           more.right, more.bottom, 0, hwnd_, nullptr));
    DestroyMenu(menu);
    if (chosen > 0) {
        owner_->OnTabSelected(chosen - 1);
    }
}

// --- Drawing ---

/// The active tab joins the file below it.
void DocumentTabs::Paint(HDC dc) const
{
    const Palette& colors = Theme::Colors();
    RECT client{};
    GetClientRect(hwnd_, &client);
    FillRect(dc, &client, Theme::Brush(colors.face));
    const RECT line{0, client.bottom - 1, client.right, client.bottom};
    FillRect(dc, &line, Theme::Brush(colors.shadow));

    const int state = SaveDC(dc);
    SetBkMode(dc, TRANSPARENT);
    IntersectClipRect(dc, 0, 0, RoomForTabs(), client.bottom);
    for (size_t i = 0; i < ends_.size(); ++i) {
        PaintTab(dc, i);
    }
    RestoreDC(dc, state);
    if (HasPreview()) {
        const int before = SaveDC(dc);
        SetBkMode(dc, TRANSPARENT);
        PaintTab(dc, ends_.size());
        RestoreDC(dc, before);
    }

    if (RECT more = MoreRect(); more.left < more.right) {
        const RECT back{more.left, 0, more.right, more.bottom - 1};
        FillRect(dc, &back, Theme::Brush(hot_.tab == kMore ? colors.faceHot : colors.face));
        const int before = SaveDC(dc);
        SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, colors.faceText);
        DrawTextW(dc, L"\u25BE", 1, &more, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        RestoreDC(dc, before);
    }
}

void DocumentTabs::PaintTab(HDC dc, size_t index) const
{
    const RECT tab = TabRect(index);
    if (!RectVisible(dc, &tab)) {
        return;
    }
    const Palette& colors = Theme::Colors();
    const bool preview = index >= ends_.size();
    const bool active  = index == active_;
    const bool hot     = index == hot_.tab;
    if (active) {
        FillRect(dc, &tab, Theme::Brush(colors.window));
        const RECT accent{tab.left, 0, tab.right, Scale(kAccent)};
        FillRect(dc, &accent, Theme::Brush(colors.accent));
    } else if (hot) {
        const RECT back{tab.left, 0, tab.right, tab.bottom - 1};
        FillRect(dc, &back, Theme::Brush(colors.faceHot));
    }
    if (preview) { // apart from the others
        const RECT edge{tab.left, 0, tab.left + std::max(1, Scale(1)), tab.bottom};
        FillRect(dc, &edge, Theme::Brush(colors.shadow));
    }
    const COLORREF color = active ? colors.text : colors.faceText;
    const RECT cross = CrossRect(tab);
    const RECT keep  = KeepRect(tab);
    if (active || hot) {
        if (hot && hot_.part != Part::Name) {
            const RECT& button = hot_.part == Part::Cross ? cross : keep;
            const bool pressed = pressed_ == hot_;
            const COLORREF back = pressed ? colors.facePressed : active ? colors.faceHot : colors.faceChecked;
            FillRect(dc, &button, Theme::Brush(back));
        }
        PaintCross(dc, cross, color);
        if (preview) {
            PaintKeep(dc, keep, color);
        }
    }
    SelectObject(dc, preview && italic_ ? italic_ : font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    SetTextColor(dc, color);
    RECT text{tab.left + Scale(kPadding), tab.top, (preview ? keep : cross).left - Scale(kCrossGap), tab.bottom};
    DrawTextW(dc, tabs_[index].name.c_str(), static_cast<int>(tabs_[index].name.size()), &text,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
}

/// An arrow to the left that comes from below, as in Visual Studio.
void DocumentTabs::PaintKeep(HDC dc, const RECT& keep, COLORREF color) const
{
    const int inset = Scale(4);
    const int head  = Scale(3);
    const int left  = keep.left + inset;
    const int right = keep.right - inset;
    const int top   = keep.top + inset + head;
    const HPEN pen  = CreatePen(PS_SOLID, std::max(1, Scale(1)), color);
    const HGDIOBJ previous = SelectObject(dc, pen);
    MoveToEx(dc, left + head, top - head, nullptr);
    LineTo(dc, left, top);
    LineTo(dc, left + head + 1, top + head + 1);
    const POINT shaft[]{{left, top}, {right - Scale(2), top},
                        {right, top + Scale(2)}, {right, keep.bottom - inset + 1}};
    Polyline(dc, shaft, static_cast<int>(std::size(shaft)));
    SelectObject(dc, previous);
    DeleteObject(pen);
}

void DocumentTabs::PaintCross(HDC dc, const RECT& cross, COLORREF color) const
{
    const int inset = Scale(5);
    const int size  = cross.right - cross.left - 2 * inset;
    const int left  = cross.left + inset;
    const int top   = cross.top + inset;
    const HPEN pen  = CreatePen(PS_SOLID, std::max(1, Scale(1)), color);
    const HGDIOBJ previous = SelectObject(dc, pen);
    MoveToEx(dc, left, top, nullptr);
    LineTo(dc, left + size + 1, top + size + 1);
    MoveToEx(dc, left, top + size, nullptr);
    LineTo(dc, left + size + 1, top - 1);
    SelectObject(dc, previous);
    DeleteObject(pen);
}
