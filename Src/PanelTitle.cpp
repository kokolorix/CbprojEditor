#include "PanelTitle.h"

#include <windowsx.h>

#include <utility>

#include "Theme.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorPanelTitle";
constexpr int kPadding         = 8; // at 96 DPI, left of the text

} // namespace

bool PanelTitle::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_DBLCLKS | CS_HREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

bool PanelTitle::Create(HWND parent, int id)
{
    return CreateWindowExW(0, kClassName, nullptr, WS_CHILD, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), this) != nullptr;
}

void PanelTitle::SetText(const std::wstring& text)
{
    if (text != text_) {
        text_ = text;
        InvalidateRect(hwnd_, nullptr, TRUE);
    }
}

void PanelTitle::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    InvalidateRect(hwnd_, nullptr, TRUE);
}

int PanelTitle::Height() const
{
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    return metrics.tmHeight + Scale(10);
}

RECT PanelTitle::ButtonRect() const
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    client.left = client.right - client.bottom - Scale(kPadding);
    return client;
}

void PanelTitle::Notify(int code) const
{
    SendMessageW(GetParent(hwnd_), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(hwnd_), code), reinterpret_cast<LPARAM>(hwnd_));
}

LRESULT CALLBACK PanelTitle::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<PanelTitle*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<PanelTitle*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT PanelTitle::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    const RECT button = ButtonRect();
    switch (msg) {
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        Paint(BeginPaint(hwnd_, &ps));
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
        pressed_ = PtInRect(&button, point) != FALSE;
        return 0;
    case WM_LBUTTONUP:
        if (std::exchange(pressed_, false) && PtInRect(&button, point)) {
            Notify(kDock);
        }
        return 0;
    case WM_LBUTTONDBLCLK:
        Notify(wParam & MK_CONTROL ? kFloat : kDock);
        return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&track);
        if (const bool hot = PtInRect(&button, point) != FALSE; hot != hot_) {
            hot_ = hot;
            InvalidateRect(hwnd_, nullptr, TRUE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        hot_     = false;
        pressed_ = false;
        InvalidateRect(hwnd_, nullptr, TRUE);
        return 0;
    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

void PanelTitle::Paint(HDC dc) const
{
    const Palette& colors = Theme::Colors();
    RECT client{};
    GetClientRect(hwnd_, &client);
    FillRect(dc, &client, Theme::Brush(colors.face));
    const RECT line{0, client.bottom - 1, client.right, client.bottom};
    FillRect(dc, &line, Theme::Brush(colors.shadow));

    const RECT button = ButtonRect();
    if (hot_) {
        const RECT back{button.left, 0, button.right, button.bottom - 1};
        FillRect(dc, &back, Theme::Brush(colors.faceHot));
    }
    // Two windows, as on the button of Windows that restores one
    const int size   = Scale(7);
    const int shift  = Scale(2);
    const int stroke = Scale(1);
    const int x      = (button.left + button.right - size - shift) / 2;
    const int y      = (button.bottom - size + shift) / 2;
    const HBRUSH ink = Theme::Brush(colors.faceText);
    for (const RECT& part : {RECT{x, y, x + size, y + stroke}, RECT{x, y + size - stroke, x + size, y + size},
                             RECT{x, y, x + stroke, y + size}, RECT{x + size - stroke, y, x + size, y + size},
                             RECT{x + shift, y - shift, x + shift + size, y - shift + stroke},
                             RECT{x + shift + size - stroke, y - shift, x + shift + size, y - shift + size}}) {
        FillRect(dc, &part, ink);
    }

    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, colors.faceText);
    RECT text{Scale(kPadding), 0, button.left, client.bottom - 1};
    DrawTextW(dc, text_.c_str(), static_cast<int>(text_.size()), &text,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, previous);
}
