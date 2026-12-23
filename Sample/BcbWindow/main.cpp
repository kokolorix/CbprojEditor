// ClangWindow – minimales Win32-Fenster, gebaut mit clang-cl (ClangCL-Toolset)

#if !defined(__clang__)
#error "Dieses Projekt soll mit Clang (ClangCL-Toolset) gebaut werden."
#endif

#include <windows.h>
#include <string>

namespace {

constexpr wchar_t kClassName[] = L"ClangWindowClass";

std::wstring CompilerInfo()
{
    std::wstring s = L"Hallo aus Clang!\n\n";
    s += L"clang " __clang_version__ L"\n";
    s += L"_MSC_VER (Kompatibilität): " + std::to_wstring(_MSC_VER) + L"\n";
    s += L"__cplusplus: " + std::to_wstring(__cplusplus);
    return s;
}

HFONT CreateUiFont(HWND hwnd)
{
    const UINT dpi = GetDpiForWindow(hwnd);
    return CreateFontW(-MulDiv(16, static_cast<int>(dpi), 72), 0, 0, 0, FW_NORMAL,
                       FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                       L"Segoe UI");
}

struct WindowState {
    HFONT font = nullptr;
    std::wstring text = CompilerInfo();
};

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* state = reinterpret_cast<WindowState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_CREATE: {
        auto* s = new WindowState{};
        s->font = CreateUiFont(hwnd);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
        return 0;
    }
    case WM_DPICHANGED: {
        if (state) {
            DeleteObject(state->font);
            state->font = CreateUiFont(hwnd);
        }
        const auto* r = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left,
                     r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE:
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (state) {
            RECT rc;
            GetClientRect(hwnd, &rc);
            auto old = SelectObject(hdc, state->font);
            SetBkMode(hdc, TRANSPARENT);

            // Höhe des Textblocks messen, dann vertikal zentrieren
            RECT measure = rc;
            DrawTextW(hdc, state->text.c_str(), -1, &measure, DT_CENTER | DT_WORDBREAK | DT_CALCRECT);
            const int h = measure.bottom - measure.top;
            rc.top = (rc.bottom - h) / 2;
            DrawTextW(hdc, state->text.c_str(), -1, &rc, DT_CENTER | DT_WORDBREAK);

            SelectObject(hdc, old);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            DestroyWindow(hwnd);
        }
        return 0;
    case WM_DESTROY:
        if (state) {
            DeleteObject(state->font);
            delete state;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        }
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace

int WINAPI wWinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int nCmdShow)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInstance;
    wc.hIcon         = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = kClassName;
    wc.hIconSm       = wc.hIcon;

    if (!RegisterClassExW(&wc)) {
        MessageBoxW(nullptr, L"RegisterClassExW fehlgeschlagen", L"Fehler", MB_ICONERROR);
        return 1;
    }

    HWND hwnd = CreateWindowExW(0, kClassName, L"ClangWindow", WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT, 720, 420,
                                nullptr, nullptr, hInstance, nullptr);
    if (!hwnd) {
        MessageBoxW(nullptr, L"CreateWindowExW fehlgeschlagen", L"Fehler", MB_ICONERROR);
        return 1;
    }

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}
