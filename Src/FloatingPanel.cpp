#include "FloatingPanel.h"

#include <windowsx.h>

#include <utility>

#include "Settings.h"
#include "Theme.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorFloatingPanel";
constexpr int kMinWidth        = 200; // at 96 DPI
constexpr int kMinHeight       = 120; // at 96 DPI
constexpr UINT kDock           = 0x0010; // in the system menu, where the last four bits belong to Windows
constexpr UINT kDockMessage    = WM_APP + 1;

} // namespace

bool FloatingPanel::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

bool FloatingPanel::Create(HWND main, const wchar_t* title, const RECT& bounds, Owner& owner)
{
    main_  = main;
    owner_ = &owner;
    if (!CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, title,
                         WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_CLIPCHILDREN, bounds.left,
                         bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top, main, nullptr,
                         GetModuleHandleW(nullptr), this)) {
        return false;
    }
    SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, static_cast<LPARAM>(GetClassLongPtrW(main, GCLP_HICONSM)));
    const HMENU menu = GetSystemMenu(hwnd_, FALSE);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kDock, L"&Dock\tCtrl+Double-click");
    Theme::ApplyToWindow(hwnd_);
    return true;
}

void FloatingPanel::Destroy()
{
    if (hwnd_) {
        DestroyWindow(hwnd_);
    }
    if (font_) {
        DeleteObject(std::exchange(font_, nullptr));
    }
}

void FloatingPanel::SetTitle(const std::wstring& title)
{
    std::wstring present(static_cast<size_t>(GetWindowTextLengthW(hwnd_)) + 1, L'\0');
    present.resize(static_cast<size_t>(GetWindowTextW(hwnd_, present.data(), static_cast<int>(present.size()))));
    if (present != title) { // otherwise it would be drawn again and again
        SetWindowTextW(hwnd_, title.c_str());
    }
}

RECT FloatingPanel::Bounds() const
{
    return Settings::NormalBounds(hwnd_);
}

void FloatingPanel::SetSplitter(const RECT& splitter)
{
    if (!EqualRect(&splitter, &splitter_)) {
        InvalidateRect(hwnd_, &splitter_, TRUE);
        splitter_ = splitter;
        InvalidateRect(hwnd_, &splitter_, TRUE);
    }
}

void FloatingPanel::ApplyTheme()
{
    Theme::ApplyToWindow(hwnd_);
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

void FloatingPanel::UpdateFont()
{
    dpi_ = GetDpiForWindow(hwnd_);
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi_);
    font_ = CreateFontIndirectW(&metrics.lfMessageFont);
}

LRESULT CALLBACK FloatingPanel::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<FloatingPanel*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        EnableNonClientDpiScaling(hwnd);
        self->UpdateFont();
    }
    auto* self = reinterpret_cast<FloatingPanel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) {
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    if (msg == WM_NCDESTROY) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        self->hwnd_ = nullptr; // also if it goes with the main window
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    return self->HandleMessage(msg, wParam, lParam);
}

LRESULT FloatingPanel::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    switch (msg) {
    // From the controls, to where they usually are
    case WM_COMMAND:
    case WM_NOTIFY:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
    case WM_APPCOMMAND:
        return SendMessageW(main_, msg, wParam, lParam);
    case WM_CONTEXTMENU:
        if (reinterpret_cast<HWND>(wParam) != hwnd_) {
            return SendMessageW(main_, msg, wParam, lParam);
        }
        break;
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) {
            owner_->OnFloatLayout(*this);
        }
        return 0;
    case WM_ENTERSIZEMOVE:
        owner_->OnFloatMoving(*this);
        return 0;
    case WM_EXITSIZEMOVE:
        owner_->OnFloatMoved(*this);
        return 0;
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lParam)->ptMinTrackSize = {MulDiv(kMinWidth, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI),
                                                                 MulDiv(kMinHeight, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI)};
        return 0;
    case WM_DPICHANGED: {
        const HFONT before = font_;
        UpdateFont();
        const auto* r = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        owner_->OnFloatLayout(*this); // also if the size is the same
        DeleteObject(before);
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE) {
            if (const HWND focus = GetFocus(); IsChild(hwnd_, focus)) {
                focus_ = focus;
            }
        } else if (IsChild(hwnd_, focus_) && IsWindowVisible(focus_)) {
            SetFocus(focus_);
        } else {
            owner_->OnFloatFocus(*this);
        }
        return 0;
    case WM_ENABLE: // a dialog that belongs to one of the windows is for all of them
        EnableWindow(main_, wParam != 0);
        return 0;
    case WM_NCLBUTTONDBLCLK: // without Ctrl Windows maximizes it, or restores its size
        if (wParam == HTCAPTION && GetKeyState(VK_CONTROL) < 0) {
            PostMessageW(hwnd_, kDockMessage, 0, 0); // not in the middle of the click
            return 0;
        }
        break;
    case WM_SYSCOMMAND:
        if ((wParam & 0xFFF0) == kDock) {
            PostMessageW(hwnd_, kDockMessage, 0, 0);
            return 0;
        }
        break;
    case kDockMessage:
        owner_->OnFloatDocked(*this);
        return 0;
    case WM_CLOSE:
        owner_->OnFloatClosed(*this);
        return 0;
    case WM_ERASEBKGND: {
        RECT client{};
        GetClientRect(hwnd_, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client, Theme::Brush(Theme::Colors().window));
        FillRect(reinterpret_cast<HDC>(wParam), &splitter_, Theme::Brush(Theme::Colors().face));
        return TRUE;
    }
    case WM_SETCURSOR: {
        POINT cursor{};
        GetCursorPos(&cursor);
        ScreenToClient(hwnd_, &cursor);
        if (LOWORD(lParam) == HTCLIENT && PtInRect(&splitter_, cursor)) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return TRUE;
        }
        break;
    }
    case WM_LBUTTONDOWN:
        if (PtInRect(&splitter_, point)) {
            SetCapture(hwnd_);
            dragOffset_ = point.x - splitter_.left;
        }
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == hwnd_) {
            owner_->OnFloatSplitter(*this, point.x - dragOffset_);
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd_) {
            ReleaseCapture();
        }
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}
