#include "ClearButton.h"

#include <commctrl.h>

#include "Theme.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorClearButton";
constexpr UINT_PTR kSubclass   = 3; // others of the same field have lower numbers
constexpr int kCross           = 7; // at 96 DPI
constexpr int kMinWidths       = 4; // a field with less room than for this many buttons has none

/// The state of the button, in its user data.
struct State {
    bool hot     = false;
    bool pressed = false;
};

State* StateOf(HWND button)
{
    return reinterpret_cast<State*>(GetWindowLongPtrW(button, GWLP_USERDATA));
}

void Paint(HWND button, HDC dc, const State& state)
{
    const Palette& colors = Theme::Colors();
    RECT client{};
    GetClientRect(button, &client);
    const COLORREF back = state.hot ? (state.pressed ? colors.facePressed : colors.faceHot) : colors.window;
    FillRect(dc, &client, Theme::Brush(back));

    const int dpi   = static_cast<int>(GetDpiForWindow(button));
    const int size  = MulDiv(kCross, dpi, USER_DEFAULT_SCREEN_DPI);
    const int left  = (client.right - size) / 2;
    const int top   = (client.bottom - size) / 2;
    const LOGBRUSH brush{BS_SOLID, state.hot ? colors.faceText : colors.grayText, 0};
    const HPEN pen  = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_SQUARE,
                                   static_cast<DWORD>(MulDiv(1, dpi, USER_DEFAULT_SCREEN_DPI)), &brush, 0, nullptr);
    const HGDIOBJ previous = SelectObject(dc, pen);
    MoveToEx(dc, left, top, nullptr);
    LineTo(dc, left + size - 1, top + size - 1);
    MoveToEx(dc, left + size - 1, top, nullptr);
    LineTo(dc, left, top + size - 1);
    SelectObject(dc, previous);
    DeleteObject(pen);
}

LRESULT CALLBACK ButtonProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    State* state = StateOf(hwnd);
    if (!state) {
        if (msg == WM_NCCREATE) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(new State));
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    const auto set = [hwnd](bool& flag, bool value) {
        if (flag != value) {
            flag = value;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    };
    switch (msg) {
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        Paint(hwnd, BeginPaint(hwnd, &paint), *state);
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&track);
        const POINT point{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
        RECT client{};
        GetClientRect(hwnd, &client);
        set(state->hot, PtInRect(&client, point));
        return 0;
    }
    case WM_MOUSELEAVE:
        set(state->hot, false);
        return 0;
    case WM_LBUTTONDOWN:
        SetCapture(hwnd);
        set(state->pressed, true);
        return 0;
    case WM_LBUTTONUP: {
        const bool click = state->pressed && state->hot;
        ReleaseCapture();
        if (click) {
            const HWND edit = GetParent(hwnd);
            SetFocus(edit);
            SetWindowTextW(edit, L""); // hides the button
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        set(state->pressed, false);
        return 0;
    case WM_SHOWWINDOW:
        state->hot = false;
        break;
    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        delete state;
        break;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/// The button is square, and the text of the field ends before it.
void Place(HWND edit, HWND button)
{
    RECT client{};
    GetClientRect(edit, &client);
    const int size = client.right >= kMinWidths * client.bottom ? client.bottom : 0;
    SendMessageW(edit, EM_SETMARGINS, EC_RIGHTMARGIN, MAKELPARAM(0, size));
    MoveWindow(button, client.right - size, 0, size, size, TRUE);
}

void ShowIfText(HWND edit, HWND button)
{
    const bool show = GetWindowTextLengthW(edit) > 0;
    if (show != ((GetWindowLongPtrW(button, GWL_STYLE) & WS_VISIBLE) != 0)) {
        ShowWindow(button, show ? SW_SHOWNA : SW_HIDE);
    }
}

LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    const HWND button = reinterpret_cast<HWND>(data);
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, EditProc, id);
        return DefSubclassProc(hwnd, msg, wParam, lParam);
    }
    const LRESULT result = DefSubclassProc(hwnd, msg, wParam, lParam);
    switch (msg) {
    case WM_SIZE:
    case WM_SETFONT: // sets the margins anew
        Place(hwnd, button);
        break;
    case WM_THEMECHANGED: // see Theme::ApplyToControl()
        InvalidateRect(button, nullptr, FALSE);
        break;
    // Whatever can change the text. The field paints it at once, so that there is no WM_PAINT to rely on.
    case WM_SETTEXT:
    case WM_CHAR:
    case WM_KEYDOWN:
    case WM_CUT:
    case WM_PASTE:
    case WM_CLEAR:
    case WM_UNDO:
    case EM_UNDO:
    case EM_REPLACESEL:
    case WM_CONTEXTMENU:
    case WM_IME_COMPOSITION:
    case WM_IME_ENDCOMPOSITION:
        ShowIfText(hwnd, button);
        break;
    default:
        break;
    }
    return result;
}

} // namespace

void AddClearButton(HWND edit)
{
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    static const ATOM atom = [instance] {
        WNDCLASSEXW wc{};
        wc.cbSize        = sizeof(wc);
        wc.lpfnWndProc   = ButtonProc;
        wc.hInstance     = instance;
        wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kClassName;
        return RegisterClassExW(&wc);
    }();
    if (!edit || !atom) {
        return;
    }
    // The field must not paint over the button.
    SetWindowLongPtrW(edit, GWL_STYLE, GetWindowLongPtrW(edit, GWL_STYLE) | WS_CLIPCHILDREN);
    const HWND button = CreateWindowExW(WS_EX_NOPARENTNOTIFY, kClassName, L"Clear", WS_CHILD, 0, 0, 0, 0, edit, nullptr,
                                        instance, nullptr);
    if (button && SetWindowSubclass(edit, EditProc, kSubclass, reinterpret_cast<DWORD_PTR>(button))) {
        Place(edit, button);
        ShowIfText(edit, button);
    }
}
