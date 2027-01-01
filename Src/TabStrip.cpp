#include "TabStrip.h"

#include <windowsx.h>
#include <uxtheme.h>

#include <algorithm>
#include <numeric>
#include <utility>

#include "Theme.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorTabStrip";
constexpr int kPadding = 10; // at 96 DPI, left and right of a caption
constexpr int kAccent  = 2;  // at 96 DPI, the line below the active tab

} // namespace

bool TabStrip::Register(HINSTANCE instance)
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

bool TabStrip::Create(HWND parent, int id, std::vector<std::wstring> captions)
{
    captions_ = std::move(captions);
    return CreateWindowExW(0, kClassName, nullptr, WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           this) != nullptr;
}

LRESULT CALLBACK TabStrip::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<TabStrip*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<TabStrip*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT TabStrip::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_SIZE:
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
    case WM_LBUTTONDBLCLK:
        if (const int tab = TabAt({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}); doubleClicks_ && tab >= 0 && tab == active_) {
            pressed_ = tab;
            Notify(wParam & MK_CONTROL ? kFloat : kMaximize);
            return 0;
        }
        [[fallthrough]]; // two single ones
    case WM_LBUTTONDOWN:
        if (const int tab = TabAt({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}); tab >= 0) {
            if (tab != active_) {
                SetActive(tab);
                Notify(kChanged);
            }
            if (draggable_) {
                pressed_ = tab;
                SetCapture(hwnd_);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd_) {
            const bool dropped = dragging_;
            ReleaseCapture();
            if (dropped) {
                Notify(kDropped);
            }
        }
        return 0;
    case WM_CAPTURECHANGED:
        dragging_ = false;
        return 0;
    case WM_RBUTTONUP:
        if (const int tab = TabAt({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}); tab >= 0) {
            pressed_ = tab;
            Notify(kMenu);
        }
        return 0;
    case WM_MOUSEMOVE: {
        if (GetCapture() == hwnd_) {
            RECT around{};
            GetClientRect(hwnd_, &around);
            InflateRect(&around, 0, Scale(8));
            const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            dragging_ = !PtInRect(&around, point);
            SetCursor(LoadCursorW(nullptr, dragging_ ? IDC_SIZEALL : IDC_ARROW));
            return 0;
        }
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&track);
        SetHot(TabAt({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}));
        return 0;
    }
    case WM_MOUSELEAVE:
        SetHot(-1);
        return 0;
    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

void TabStrip::Notify(int code) const
{
    SendMessageW(GetParent(hwnd_), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(hwnd_), code), reinterpret_cast<LPARAM>(hwnd_));
}

void TabStrip::SetCaptions(std::vector<std::wstring> captions)
{
    captions_ = std::move(captions);
    hot_      = -1;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void TabStrip::SetActive(int index)
{
    active_ = index;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void TabStrip::SetHot(int index)
{
    if (hot_ != index) {
        hot_ = index;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void TabStrip::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

int TabStrip::Height() const
{
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    return metrics.tmHeight + Scale(10);
}

int TabStrip::Width() const
{
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    const std::vector<int> widths = TabWidths(dc);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    return std::accumulate(widths.begin(), widths.end(), 0);
}

/// The font has to be selected.
std::vector<int> TabStrip::TabWidths(HDC dc) const
{
    std::vector<int> widths;
    for (const std::wstring& caption : captions_) {
        SIZE size{};
        GetTextExtentPoint32W(dc, caption.c_str(), static_cast<int>(caption.size()), &size);
        widths.push_back(size.cx + 2 * Scale(kPadding));
    }
    return widths;
}

/// The font has to be selected.
std::vector<RECT> TabStrip::TabRects(HDC dc) const
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const std::vector<int> widths = TabWidths(dc);
    const int total = std::accumulate(widths.begin(), widths.end(), 0);
    std::vector<RECT> rects;
    int x = 0;
    for (int width : widths) {
        if (total > client.right) { // all narrower, in proportion
            width = MulDiv(width, client.right, total);
        }
        rects.push_back({x, 0, x + width, client.bottom});
        x += width;
    }
    return rects;
}

int TabStrip::TabAt(POINT point) const
{
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    const std::vector<RECT> rects = TabRects(dc);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    const auto tab = std::ranges::find_if(rects, [point](const RECT& rect) { return PtInRect(&rect, point); });
    return tab == rects.end() ? -1 : static_cast<int>(tab - rects.begin());
}

/// The active tab joins the page above it. A strip above its page needs no line between them.
void TabStrip::Paint(HDC dc) const
{
    const Palette& colors = Theme::Colors();
    RECT client{};
    GetClientRect(hwnd_, &client);
    FillRect(dc, &client, Theme::Brush(colors.face));
    if (!above_) {
        const RECT line{0, 0, client.right, 1};
        FillRect(dc, &line, Theme::Brush(colors.shadow));
    }

    const int state = SaveDC(dc);
    SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(dc, TRANSPARENT);
    const std::vector<RECT> rects = TabRects(dc);
    for (int i = 0; i < static_cast<int>(rects.size()); ++i) {
        RECT tab = rects[static_cast<size_t>(i)];
        if (i == active_) {
            FillRect(dc, &tab, Theme::Brush(colors.window));
            const RECT accent{tab.left, tab.bottom - Scale(kAccent), tab.right, tab.bottom};
            FillRect(dc, &accent, Theme::Brush(colors.accent));
        } else if (i == hot_) {
            const RECT back{tab.left, 1, tab.right, tab.bottom};
            FillRect(dc, &back, Theme::Brush(colors.faceHot));
        }
        SetTextColor(dc, i == active_ ? colors.text : colors.faceText);
        InflateRect(&tab, -Scale(kPadding) / 2, 0);
        const std::wstring& caption = captions_[static_cast<size_t>(i)];
        DrawTextW(dc, caption.c_str(), static_cast<int>(caption.size()), &tab,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    RestoreDC(dc, state);
}
