#include "Theme.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <vsstyle.h>
#include <vssym32.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <unordered_map>

#include "Project.h"

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")

namespace {

ThemeMode mode_ = ThemeMode::System;
bool dark_ = false;
Palette palette_{};

// --- Functions of uxtheme without a public declaration ---

enum class AppMode { Default, AllowDark, ForceDark, ForceLight };

struct DarkModeApi {
    AppMode(WINAPI* setPreferredAppMode)(AppMode) = nullptr;
    BOOL(WINAPI* allowDarkModeForWindow)(HWND, BOOL) = nullptr;
    void(WINAPI* flushMenuThemes)() = nullptr;
};

/// The real build number of Windows; GetVersionEx depends on the manifest.
DWORD WindowsBuild()
{
    using RtlGetVersion = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto get = ntdll ? reinterpret_cast<RtlGetVersion>(GetProcAddress(ntdll, "RtlGetVersion")) : nullptr;
    return get && get(&info) == 0 ? info.dwBuildNumber : 0;
}

const DarkModeApi& Api()
{
    static const DarkModeApi api = [] {
        DarkModeApi result;
        // Ordinal 135 has this meaning since Windows 10 1903.
        if (WindowsBuild() < 18362) {
            return result;
        }
        if (const HMODULE uxtheme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
            const auto ordinal = [uxtheme](WORD number) { return GetProcAddress(uxtheme, MAKEINTRESOURCEA(number)); };
            result.setPreferredAppMode =
                reinterpret_cast<decltype(result.setPreferredAppMode)>(ordinal(135));
            result.allowDarkModeForWindow =
                reinterpret_cast<decltype(result.allowDarkModeForWindow)>(ordinal(133));
            result.flushMenuThemes = reinterpret_cast<decltype(result.flushMenuThemes)>(ordinal(136));
        }
        return result;
    }();
    return api;
}

/// Popup menus and the file dialog follow this.
void ApplyAppMode()
{
    if (Api().setPreferredAppMode) {
        Api().setPreferredAppMode(dark_ ? AppMode::ForceDark : AppMode::ForceLight);
    }
    if (Api().flushMenuThemes) {
        Api().flushMenuThemes();
    }
}

void AllowDarkMode(HWND hwnd)
{
    if (Api().allowDarkModeForWindow) {
        Api().allowDarkModeForWindow(hwnd, dark_);
    }
}

// --- Settings of Windows ---

bool SystemUsesDarkApps()
{
    DWORD light = 1;
    DWORD size  = sizeof(light);
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size) == ERROR_SUCCESS &&
           light == 0;
}

bool HighContrast()
{
    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
           (contrast.dwFlags & HCF_HIGHCONTRASTON);
}

// --- Palettes, with the values of ClipWatch ---

Palette LightPalette()
{
    Palette p{};
    p.window      = GetSysColor(COLOR_WINDOW);
    p.text        = GetSysColor(COLOR_WINDOWTEXT);
    p.grayText    = GetSysColor(COLOR_GRAYTEXT);
    p.shadow      = GetSysColor(COLOR_3DSHADOW);
    p.selection   = GetSysColor(COLOR_HIGHLIGHT);
    p.accent      = RGB(0, 51, 153);
    p.error       = RGB(192, 0, 0);
    p.face        = GetSysColor(COLOR_BTNFACE);
    p.faceText    = GetSysColor(COLOR_BTNTEXT);
    p.faceHot     = GetSysColor(COLOR_3DLIGHT);
    p.facePressed = GetSysColor(COLOR_3DLIGHT);
    p.faceChecked = GetSysColor(COLOR_3DLIGHT);
    p.progress    = GetSysColor(COLOR_HIGHLIGHT);

    p.marginBack        = RGB(245, 245, 245);
    p.lineNumber        = RGB(128, 128, 128);
    p.foldFore          = RGB(255, 255, 255);
    p.foldBack          = RGB(128, 128, 128);
    p.caretLine         = RGB(232, 242, 254);
    p.inactiveSelection = RGB(200, 200, 200);
    p.braceLight        = RGB(200, 230, 200);
    p.braceBad          = RGB(220, 0, 0);
    p.wordMatch         = RGB(0, 160, 0);
    p.findMatch         = RGB(255, 150, 0);
    p.viewBack          = RGB(208, 224, 248);
    p.lineAdded         = RGB(80, 170, 90);
    p.lineModified      = RGB(245, 200, 0);
    p.lineRemoved       = RGB(205, 50, 50);
    p.symbol            = RGB(43, 145, 175);
    p.indentGuide       = RGB(205, 205, 205);
    return p;
}

Palette HighContrastPalette()
{
    Palette p = LightPalette();
    p.accent            = GetSysColor(COLOR_HOTLIGHT);
    p.error             = GetSysColor(COLOR_HOTLIGHT);
    p.marginBack        = GetSysColor(COLOR_BTNFACE);
    p.lineNumber        = GetSysColor(COLOR_BTNTEXT);
    p.foldFore          = GetSysColor(COLOR_BTNFACE);
    p.foldBack          = GetSysColor(COLOR_BTNTEXT);
    p.caretLine         = GetSysColor(COLOR_WINDOW);
    p.inactiveSelection = GetSysColor(COLOR_BTNFACE);
    p.braceLight        = GetSysColor(COLOR_HIGHLIGHT);
    p.braceBad          = GetSysColor(COLOR_HOTLIGHT);
    p.viewBack          = GetSysColor(COLOR_HIGHLIGHT);
    p.symbol            = GetSysColor(COLOR_GRAYTEXT);
    p.indentGuide       = GetSysColor(COLOR_GRAYTEXT);
    return p;
}

Palette DarkPalette()
{
    Palette p{};
    p.window      = RGB(30, 30, 30);
    p.text        = RGB(212, 212, 212);
    p.grayText    = RGB(140, 140, 140);
    p.shadow      = RGB(80, 80, 80);
    p.selection   = RGB(38, 79, 120);
    p.accent      = RGB(120, 175, 240);
    p.error       = RGB(244, 112, 112);
    p.face        = RGB(43, 43, 43);
    p.faceText    = RGB(230, 230, 230);
    p.faceHot     = RGB(62, 62, 64);
    p.facePressed = RGB(80, 80, 84);
    p.faceChecked = RGB(52, 72, 98);
    p.progress    = RGB(70, 140, 210);

    p.marginBack        = RGB(37, 37, 38);
    p.lineNumber        = RGB(133, 133, 133);
    p.foldFore          = RGB(37, 37, 38);
    p.foldBack          = RGB(133, 133, 133);
    p.caretLine         = RGB(42, 45, 52);
    p.inactiveSelection = RGB(58, 61, 65);
    p.braceLight        = RGB(30, 80, 50);
    p.braceBad          = RGB(244, 71, 71);
    p.wordMatch         = RGB(80, 200, 80);
    p.findMatch         = RGB(255, 150, 0);
    p.viewBack          = RGB(55, 65, 85);
    p.lineAdded         = RGB(80, 160, 85);
    p.lineModified      = RGB(230, 185, 30);
    p.lineRemoved       = RGB(225, 80, 75);
    p.symbol            = RGB(80, 140, 160);
    p.indentGuide       = RGB(70, 70, 70);
    return p;
}

// --- Drawing ---

int Scale(HWND hwnd, int value)
{
    return MulDiv(value, static_cast<int>(GetDpiForWindow(hwnd)), USER_DEFAULT_SCREEN_DPI);
}

HFONT FontOf(HWND hwnd)
{
    return reinterpret_cast<HFONT>(SendMessageW(hwnd, WM_GETFONT, 0, 0));
}

/// Transparent text in a font and a color; restores the device context at the end.
class TextStyle {
public:
    TextStyle(HDC dc, HFONT font, COLORREF color) : dc_(dc), state_(SaveDC(dc))
    {
        if (font) {
            SelectObject(dc, font);
        }
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, color);
    }
    ~TextStyle() { RestoreDC(dc_, state_); }
    TextStyle(const TextStyle&) = delete;
    TextStyle& operator=(const TextStyle&) = delete;

private:
    HDC dc_;
    int state_;
};

/// The header has no reliable dark style.
void PaintHeader(HWND hwnd, HDC dc)
{
    RECT client{};
    GetClientRect(hwnd, &client);
    FillRect(dc, &client, Theme::Brush(palette_.face));
    const TextStyle style(dc, FontOf(hwnd), palette_.faceText);
    const int count = Header_GetItemCount(hwnd);
    for (int i = 0; i < count; ++i) {
        RECT area{};
        wchar_t text[256]{};
        HDITEMW item{};
        item.mask       = HDI_TEXT;
        item.pszText    = text;
        item.cchTextMax = ARRAYSIZE(text);
        if (!Header_GetItemRect(hwnd, i, &area) || !Header_GetItem(hwnd, i, &item)) {
            continue;
        }
        const RECT separator{area.right - 1, area.top + 2, area.right, area.bottom - 2};
        FillRect(dc, &separator, Theme::Brush(palette_.shadow));
        InflateRect(&area, -Scale(hwnd, 6), 0);
        DrawTextW(dc, text, -1, &area, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    const RECT bottom{client.left, client.bottom - 1, client.right, client.bottom};
    FillRect(dc, &bottom, Theme::Brush(palette_.shadow));
}

/// The status bar has no dark style at all.
void PaintStatusBar(HWND hwnd, HDC dc)
{
    RECT client{};
    GetClientRect(hwnd, &client);
    FillRect(dc, &client, Theme::Brush(palette_.face));
    const RECT top{client.left, client.top, client.right, client.top + 1};
    FillRect(dc, &top, Theme::Brush(palette_.shadow));

    const TextStyle style(dc, FontOf(hwnd), palette_.faceText);
    const auto count = static_cast<int>(SendMessageW(hwnd, SB_GETPARTS, 0, 0));
    for (int i = 0; i < count; ++i) {
        const auto part = static_cast<WPARAM>(i);
        RECT area{};
        SendMessageW(hwnd, SB_GETRECT, part, reinterpret_cast<LPARAM>(&area));
        if (i > 0) {
            const RECT separator{area.left - 1, area.top + 2, area.left, area.bottom - 2};
            FillRect(dc, &separator, Theme::Brush(palette_.shadow));
        }
        std::wstring text(LOWORD(SendMessageW(hwnd, SB_GETTEXTLENGTHW, part, 0)) + size_t{1}, L'\0');
        SendMessageW(hwnd, SB_GETTEXTW, part, reinterpret_cast<LPARAM>(text.data()));
        InflateRect(&area, -Scale(hwnd, 3), 0);
        DrawTextW(dc, text.c_str(), -1, &area, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    }

    // The size grip: three diagonal rows of dots.
    if (GetWindowLongPtrW(hwnd, GWL_STYLE) & SBARS_SIZEGRIP && !IsZoomed(GetParent(hwnd))) {
        const int dot  = std::max(1, Scale(hwnd, 2));
        const int step = Scale(hwnd, 4);
        for (int row = 0; row < 3; ++row) {
            for (int column = 0; column < 3 - row; ++column) {
                const int right  = client.right - Scale(hwnd, 2) - column * step;
                const int bottom = client.bottom - Scale(hwnd, 2) - row * step;
                const RECT area{right - dot, bottom - dot, right, bottom};
                FillRect(dc, &area, Theme::Brush(palette_.grayText));
            }
        }
    }
}

/// It takes colors only without a visual style, and then it gets a white edge.
void PaintProgressBar(HWND hwnd, HDC dc)
{
    RECT client{};
    GetClientRect(hwnd, &client);
    FillRect(dc, &client, Theme::Brush(palette_.window));
    PBRANGE range{};
    SendMessageW(hwnd, PBM_GETRANGE, TRUE, reinterpret_cast<LPARAM>(&range));
    const auto position = static_cast<int>(SendMessageW(hwnd, PBM_GETPOS, 0, 0));
    if (range.iHigh > range.iLow) {
        RECT bar  = client;
        bar.right = MulDiv(client.right, position - range.iLow, range.iHigh - range.iLow);
        FillRect(dc, &bar, Theme::Brush(palette_.progress));
    }
    FrameRect(dc, &client, Theme::Brush(palette_.shadow));
}

/// The text of a button in its font. Returns the size without drawing it if the rectangle is empty.
SIZE DrawButtonText(HWND hwnd, HDC dc, RECT rect, bool enabled)
{
    wchar_t text[128]{};
    GetWindowTextW(hwnd, text, ARRAYSIZE(text));
    const HGDIOBJ before = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(hwnd, WM_GETFONT, 0, 0)));
    const bool keys  = SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0) & UISF_HIDEACCEL;
    const UINT flags = DT_SINGLELINE | (keys ? DT_HIDEPREFIX : 0u);
    RECT size{};
    DrawTextW(dc, text, -1, &size, flags | DT_CALCRECT);
    if (!IsRectEmpty(&rect)) {
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, enabled ? palette_.text : palette_.grayText);
        DrawTextW(dc, text, -1, &rect, flags | DT_VCENTER);
    }
    SelectObject(dc, before);
    return {size.right, size.bottom};
}

void PaintGroupBox(HWND hwnd, HDC dc)
{
    RECT client{};
    GetClientRect(hwnd, &client);
    FillRect(dc, &client, Theme::Brush(palette_.window));
    const SIZE text = DrawButtonText(hwnd, dc, {}, true);
    RECT frame = client;
    frame.top += text.cy / 2;
    FrameRect(dc, &frame, Theme::Brush(palette_.shadow));
    const int indent = text.cy / 2;
    RECT caption{indent, 0, indent + text.cx + indent / 2, text.cy};
    FillRect(dc, &caption, Theme::Brush(palette_.window));
    caption.left += indent / 4;
    DrawButtonText(hwnd, dc, caption, true);
}

void PaintRadioButton(HWND hwnd, HDC dc)
{
    RECT client{};
    GetClientRect(hwnd, &client);
    FillRect(dc, &client, Theme::Brush(palette_.window));
    const bool enabled   = IsWindowEnabled(hwnd);
    const LRESULT state  = SendMessageW(hwnd, BM_GETSTATE, 0, 0);
    const int base       = state & BST_CHECKED ? RBS_CHECKEDNORMAL : RBS_UNCHECKEDNORMAL;
    const int part       = base + (!enabled ? 3 : state & BST_PUSHED ? 2 : state & BST_HOT ? 1 : 0);
    SIZE mark{13, 13};
    if (const HTHEME theme = OpenThemeData(hwnd, L"Button")) {
        GetThemePartSize(theme, dc, BP_RADIOBUTTON, part, nullptr, TS_DRAW, &mark);
        RECT place{0, (client.bottom - mark.cy) / 2, mark.cx, (client.bottom - mark.cy) / 2 + mark.cy};
        DrawThemeBackground(theme, dc, BP_RADIOBUTTON, part, &place, nullptr);
        CloseThemeData(theme);
    }
    RECT text{mark.cx + mark.cx / 3, 0, client.right, client.bottom};
    const SIZE size = DrawButtonText(hwnd, dc, text, enabled);
    if (GetFocus() == hwnd && !(SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        const int top = (client.bottom - size.cy) / 2;
        RECT focus{text.left - 1, top, text.left + size.cx + 1, top + size.cy};
        SetTextColor(dc, palette_.text);
        DrawFocusRect(dc, &focus);
    }
}

COLORREF ToolbarBack(UINT state)
{
    return state & CDIS_SELECTED  ? palette_.facePressed
           : state & CDIS_HOT     ? palette_.faceHot
           : state & CDIS_CHECKED ? palette_.faceChecked
                                  : palette_.face;
}

/// Over the one of the toolbar, which is black.
void PaintDropDownArrow(const NMTBCUSTOMDRAW& draw)
{
    const HWND toolbar = draw.nmcd.hdr.hwndFrom;
    const LRESULT index = SendMessageW(toolbar, TB_COMMANDTOINDEX, draw.nmcd.dwItemSpec, 0);
    TBBUTTON button{};
    RECT area{};
    if (index < 0 || !SendMessageW(toolbar, TB_GETBUTTON, static_cast<WPARAM>(index), reinterpret_cast<LPARAM>(&button)) ||
        !(button.fsStyle & BTNS_DROPDOWN) ||
        !SendMessageW(toolbar, TB_GETITEMDROPDOWNRECT, static_cast<WPARAM>(index), reinterpret_cast<LPARAM>(&area))) {
        return;
    }
    HDC dc = draw.nmcd.hdc;
    FillRect(dc, &area, Theme::Brush(ToolbarBack(draw.nmcd.uItemState)));
    const int half = Scale(toolbar, 3);
    const int x    = (area.left + area.right) / 2;
    const int y    = (area.top + area.bottom - half) / 2;
    for (int row = 0; row <= half; ++row) {
        const RECT line{x - half + row, y + row, x + half - row + 1, y + row + 1};
        FillRect(dc, &line, Theme::Brush(palette_.faceText));
    }
}

/// A button that opens a list, in every style as a box with its text on the left. Returns false for another button.
bool PaintToolbarList(const NMTBCUSTOMDRAW& draw)
{
    const HWND toolbar  = draw.nmcd.hdr.hwndFrom;
    const auto id       = static_cast<WPARAM>(draw.nmcd.dwItemSpec);
    TBBUTTONINFOW info{};
    info.cbSize = sizeof(info);
    info.dwMask = TBIF_STYLE;
    if (SendMessageW(toolbar, TB_GETBUTTONINFOW, id, reinterpret_cast<LPARAM>(&info)) < 0 ||
        !(info.fsStyle & BTNS_WHOLEDROPDOWN)) {
        return false;
    }
    const UINT state = draw.nmcd.uItemState;
    const HDC dc     = draw.nmcd.hdc;
    RECT area        = draw.nmcd.rc;
    FillRect(dc, &area, Theme::Brush(palette_.face));
    InflateRect(&area, -Scale(toolbar, 2), -Scale(toolbar, 1));
    FillRect(dc, &area, Theme::Brush(state & (CDIS_SELECTED | CDIS_HOT) ? ToolbarBack(state) : palette_.window));
    FrameRect(dc, &area, Theme::Brush(palette_.shadow));

    const COLORREF color = state & CDIS_DISABLED                    ? palette_.grayText
                           : state & (CDIS_SELECTED | CDIS_HOT) ? palette_.faceText
                                                                    : palette_.text;
    const int half  = Scale(toolbar, 3);
    const int right = area.right - Scale(toolbar, 6);
    const int y     = (area.top + area.bottom - half) / 2;
    for (int row = 0; row <= half; ++row) {
        const RECT line{right - 2 * half + row, y + row, right - row + 1, y + row + 1};
        FillRect(dc, &line, Theme::Brush(color));
    }
    const LRESULT length = SendMessageW(toolbar, TB_GETBUTTONTEXTW, id, 0);
    std::wstring text(static_cast<size_t>(std::max<LRESULT>(length, 0)) + 1, L'\0');
    SendMessageW(toolbar, TB_GETBUTTONTEXTW, id, reinterpret_cast<LPARAM>(text.data()));
    area.left += Scale(toolbar, 6);
    area.right = right - 2 * half - Scale(toolbar, 4);
    const TextStyle style(dc, FontOf(toolbar), color);
    DrawTextW(dc, text.c_str(), -1, &area, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    return true;
}

/// Paints a control in dark mode with the function in @p data; in light mode it paints itself.
LRESULT CALLBACK DarkPaintProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    switch (msg) {
    case WM_ERASEBKGND:
        if (dark_) {
            return 1;
        }
        break;
    case WM_PAINT:
        if (dark_) {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            HDC memory = nullptr;
            RECT client{};
            GetClientRect(hwnd, &client);
            const HPAINTBUFFER buffer = BeginBufferedPaint(dc, &client, BPBF_COMPATIBLEBITMAP, nullptr, &memory);
            reinterpret_cast<void (*)(HWND, HDC)>(data)(hwnd, buffer ? memory : dc);
            if (buffer) {
                EndBufferedPaint(buffer, TRUE);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, DarkPaintProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void SetDarkPainter(HWND hwnd, void (*paint)(HWND, HDC))
{
    SetWindowSubclass(hwnd, DarkPaintProc, 1, reinterpret_cast<DWORD_PTR>(paint));
}

/// The border of a control whose visual style has only a light one.
LRESULT CALLBACK BorderProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR)
{
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, BorderProc, id);
    }
    const LRESULT result = DefSubclassProc(hwnd, msg, wParam, lParam);
    const bool sunken = (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_CLIENTEDGE) != 0;
    if (msg == WM_NCPAINT && dark_ && (sunken || GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_BORDER)) {
        RECT edge{};
        GetWindowRect(hwnd, &edge);
        OffsetRect(&edge, -edge.left, -edge.top);
        if (HDC dc = GetWindowDC(hwnd)) {
            FrameRect(dc, &edge, Theme::Brush(palette_.shadow));
            if (sunken) {
                InflateRect(&edge, -1, -1);
                FrameRect(dc, &edge, Theme::Brush(palette_.window));
            }
            ReleaseDC(hwnd, dc);
        }
    }
    return result;
}

bool IsClass(HWND hwnd, const wchar_t* name)
{
    wchar_t actual[64]{};
    GetClassNameW(hwnd, actual, ARRAYSIZE(actual));
    return _wcsicmp(actual, name) == 0;
}

// --- Menu bar ---

constexpr UINT WM_UAHDRAWMENU     = 0x0091;
constexpr UINT WM_UAHDRAWMENUITEM = 0x0092;

struct UahMenu {
    HMENU menu;
    HDC dc;
    DWORD flags;
};

/// The beginning of the structure; the measurements that follow are not needed.
struct UahDrawMenuItem {
    DRAWITEMSTRUCT draw;
    UahMenu menu;
    int position;
};

void DrawMenuBarItem(HWND hwnd, const UahDrawMenuItem& item)
{
    wchar_t text[256]{};
    MENUITEMINFOW info{};
    info.cbSize     = sizeof(info);
    info.fMask      = MIIM_STRING;
    info.dwTypeData = text;
    info.cch        = ARRAYSIZE(text);
    GetMenuItemInfoW(item.menu.menu, static_cast<UINT>(item.position), TRUE, &info);

    const UINT state = item.draw.itemState;
    const COLORREF back = state & ODS_SELECTED   ? palette_.facePressed
                          : state & ODS_HOTLIGHT ? palette_.faceHot
                                                 : palette_.face;
    RECT area = item.draw.rcItem;
    FillRect(item.menu.dc, &area, Theme::Brush(back));

    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, GetDpiForWindow(hwnd));
    const HFONT font = CreateFontIndirectW(&metrics.lfMenuFont);
    {
        const bool gray = state & (ODS_GRAYED | ODS_DISABLED | ODS_INACTIVE);
        const TextStyle style(item.menu.dc, font, gray ? palette_.grayText : palette_.faceText);
        DrawTextW(item.menu.dc, text, -1, &area,
                  DT_CENTER | DT_SINGLELINE | DT_VCENTER | (state & ODS_NOACCEL ? DT_HIDEPREFIX : 0u));
    }
    DeleteObject(font);
}

/// Covers the light line that Windows draws below the menu bar.
void PaintMenuBarLine(HWND hwnd)
{
    if (!GetMenu(hwnd) || IsIconic(hwnd)) {
        return;
    }
    RECT window{};
    GetWindowRect(hwnd, &window);
    RECT line{};
    GetClientRect(hwnd, &line);
    MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&line), 2);
    OffsetRect(&line, -window.left, -window.top);
    line.bottom = line.top;
    --line.top;
    if (HDC dc = GetWindowDC(hwnd)) {
        FillRect(dc, &line, Theme::Brush(palette_.face));
        ReleaseDC(hwnd, dc);
    }
}

} // namespace

namespace Theme {

void Initialize(ThemeMode mode)
{
    BufferedPaintInit();
    SetMode(mode);
    ApplyAppMode();
}

ThemeMode Mode()
{
    return mode_;
}

bool SetMode(ThemeMode mode)
{
    mode_ = mode;
    return Update();
}

bool Update()
{
    const bool highContrast = HighContrast();
    const bool dark =
        !highContrast && (mode_ == ThemeMode::Dark || (mode_ == ThemeMode::System && SystemUsesDarkApps()));
    const Palette palette = dark ? DarkPalette() : highContrast ? HighContrastPalette() : LightPalette();
    const bool changed = dark != dark_ || std::memcmp(&palette, &palette_, sizeof(palette)) != 0;
    palette_ = palette;
    if (dark != dark_) {
        dark_ = dark;
        ApplyAppMode();
    }
    return changed;
}

bool IsDark()
{
    return dark_;
}

bool IsHighContrast()
{
    return HighContrast();
}

const Palette& Colors()
{
    return palette_;
}

HBRUSH Brush(COLORREF color)
{
    static std::unordered_map<COLORREF, HBRUSH> brushes; // a handful, until the process ends
    HBRUSH& brush = brushes[color];
    if (!brush) {
        brush = CreateSolidBrush(color);
    }
    return brush;
}

const wchar_t* ModeName(ThemeMode mode)
{
    switch (mode) {
    case ThemeMode::Light:
        return L"light";
    case ThemeMode::Dark:
        return L"dark";
    default:
        return L"system";
    }
}

ThemeMode ModeFromName(std::wstring_view name)
{
    return EqualNoCase(name, L"light")  ? ThemeMode::Light
           : EqualNoCase(name, L"dark") ? ThemeMode::Dark
                                        : ThemeMode::System;
}

void ApplyToWindow(HWND hwnd)
{
    AllowDarkMode(hwnd);
    const BOOL dark = dark_;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    // Windows 10 repaints the title bar only when the frame changes.
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    DrawMenuBar(hwnd);
}

void ApplyToControl(HWND hwnd)
{
    if (!hwnd) {
        return;
    }
    AllowDarkMode(hwnd);
    if (IsClass(hwnd, WC_LISTVIEWW)) {
        SetWindowTheme(hwnd, dark_ ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        ListView_SetBkColor(hwnd, palette_.window);
        ListView_SetTextBkColor(hwnd, palette_.window);
        ListView_SetTextColor(hwnd, palette_.text);
        if (const HWND header = ListView_GetHeader(hwnd)) {
            SetDarkPainter(header, PaintHeader);
            InvalidateRect(header, nullptr, TRUE);
        }
        ApplyToControl(ListView_GetToolTips(hwnd));
    } else if (IsClass(hwnd, WC_TREEVIEWW)) {
        SetWindowTheme(hwnd, dark_ ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        TreeView_SetBkColor(hwnd, palette_.window);
        TreeView_SetTextColor(hwnd, palette_.text);
        ApplyToControl(TreeView_GetToolTips(hwnd));
    } else if (IsClass(hwnd, TOOLBARCLASSNAMEW)) {
        ApplyToControl(reinterpret_cast<HWND>(SendMessageW(hwnd, TB_GETTOOLTIPS, 0, 0)));
    } else if (IsClass(hwnd, STATUSCLASSNAMEW)) {
        SetDarkPainter(hwnd, PaintStatusBar);
    } else if (IsClass(hwnd, PROGRESS_CLASSW)) {
        SetDarkPainter(hwnd, PaintProgressBar);
    } else if (IsClass(hwnd, WC_EDITW) && !(GetWindowLongPtrW(hwnd, GWL_STYLE) & ES_MULTILINE)) {
        SetWindowTheme(hwnd, dark_ ? L"DarkMode_CFD" : nullptr, nullptr); // its border
    } else if (IsClass(hwnd, WC_COMBOBOXW)) {
        SetWindowTheme(hwnd, dark_ ? L"DarkMode_CFD" : nullptr, nullptr);
        COMBOBOXINFO info{sizeof(info)};
        if (GetComboBoxInfo(hwnd, &info)) {
            ApplyToControl(info.hwndList);
        }
    } else if (const LONG_PTR type = GetWindowLongPtrW(hwnd, GWL_STYLE) & BS_TYPEMASK;
               IsClass(hwnd, WC_BUTTONW) && (type == BS_AUTORADIOBUTTON || type == BS_GROUPBOX)) {
        SetWindowTheme(hwnd, dark_ ? L"DarkMode_Explorer" : nullptr, nullptr);
        SetDarkPainter(hwnd, type == BS_GROUPBOX ? PaintGroupBox : PaintRadioButton); // their text would be black
    } else { // scroll bars, buttons and tooltips
        if (IsClass(hwnd, WC_EDITW) || IsClass(hwnd, WC_LISTBOXW)) {
            SetWindowSubclass(hwnd, BorderProc, 2, 0);
        }
        SetWindowTheme(hwnd, dark_ ? L"DarkMode_Explorer" : nullptr, nullptr);
    }
    InvalidateRect(hwnd, nullptr, TRUE);
}

void ApplyToDialog(HWND hwnd)
{
    ApplyToWindow(hwnd);
    for (HWND child = GetWindow(hwnd, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        ApplyToControl(child);
    }
}

void ApplyToCheckBoxes(HWND list)
{
    int width  = 0;
    int height = 0;
    // The list has a dark style already, so that this is the dark one.
    const HTHEME theme = dark_ ? OpenThemeData(list, L"Button") : nullptr;
    const HIMAGELIST present = ListView_GetImageList(list, LVSIL_STATE);
    if (!theme || !present || !ImageList_GetIconSize(present, &width, &height)) {
        if (theme) {
            CloseThemeData(theme);
        }
        return;
    }
    const HDC screen = GetDC(list);
    const HDC dc     = CreateCompatibleDC(screen);
    const HBITMAP bitmap = CreateCompatibleBitmap(screen, 2 * width, height);
    const HGDIOBJ previous = SelectObject(dc, bitmap);
    const RECT all{0, 0, 2 * width, height};
    FillRect(dc, &all, Brush(palette_.window));
    for (int i = 0; i < 2; ++i) {
        const RECT box{i * width, 0, (i + 1) * width, height};
        DrawThemeBackground(theme, dc, BP_CHECKBOX, i == 0 ? CBS_UNCHECKEDNORMAL : CBS_CHECKEDNORMAL, &box, nullptr);
    }
    SelectObject(dc, previous);
    DeleteDC(dc);
    ReleaseDC(list, screen);
    CloseThemeData(theme);
    const HIMAGELIST images = ImageList_Create(width, height, ILC_COLOR32, 2, 0);
    ImageList_Add(images, bitmap, nullptr);
    DeleteObject(bitmap);
    ImageList_Destroy(ListView_SetImageList(list, images, LVSIL_STATE)); // the list destroys the new one
}

bool DrawToolbar(LPARAM lParam, LRESULT& result)
{
    auto& draw = *reinterpret_cast<NMTBCUSTOMDRAW*>(lParam);
    if (draw.nmcd.dwDrawStage == CDDS_ITEMPREPAINT && PaintToolbarList(draw)) {
        result = CDRF_SKIPDEFAULT;
        return true;
    }
    if (!dark_) {
        result = CDRF_NOTIFYITEMDRAW;
        return draw.nmcd.dwDrawStage == CDDS_PREPAINT;
    }
    switch (draw.nmcd.dwDrawStage) {
    case CDDS_PREPAINT: {
        RECT client{};
        GetClientRect(draw.nmcd.hdr.hwndFrom, &client);
        FillRect(draw.nmcd.hdc, &client, Brush(palette_.face));
        result = CDRF_NOTIFYITEMDRAW;
        return true;
    }
    case CDDS_ITEMPREPAINT: {
        const UINT state = draw.nmcd.uItemState;
        FillRect(draw.nmcd.hdc, &draw.nmcd.rc, Brush(ToolbarBack(state)));
        draw.clrText = state & CDIS_DISABLED ? palette_.grayText : palette_.faceText;
        result = TBCDRF_NOEDGES | TBCDRF_NOBACKGROUND | TBCDRF_USECDCOLORS | TBCDRF_NOOFFSET | CDRF_NOTIFYPOSTPAINT;
        return true;
    }
    case CDDS_ITEMPOSTPAINT:
        PaintDropDownArrow(draw);
        result = CDRF_DODEFAULT;
        return true;
    default:
        return false;
    }
}

bool DrawListView(LPARAM lParam, LRESULT& result)
{
    if (!dark_) {
        return false;
    }
    const auto& draw = *reinterpret_cast<const NMLVCUSTOMDRAW*>(lParam);
    if (draw.nmcd.dwDrawStage != CDDS_PREPAINT) {
        return false; // the list view's own colors are right for the items
    }
    if (draw.dwItemType != LVCDI_GROUP) {
        result = CDRF_NOTIFYITEMDRAW; // asks for the groups
        return true;
    }

    // The heading of a group is dark blue in every style, so it is drawn here, with a line up to
    // the arrow that collapses it.
    const HWND list = draw.nmcd.hdr.hwndFrom;
    const auto id = static_cast<int>(draw.nmcd.dwItemSpec);
    wchar_t text[256]{};
    LVGROUP group{};
    group.cbSize    = sizeof(group);
    group.mask      = LVGF_HEADER;
    group.pszHeader = text;
    group.cchHeader = ARRAYSIZE(text);
    ListView_GetGroupInfo(list, id, &group);

    HDC dc = draw.nmcd.hdc;
    const TextStyle style(dc, FontOf(list), palette_.accent);
    RECT area = draw.rcText;
    const int padding = Scale(list, 6);
    area.left += padding;
    RECT measured = area;
    DrawTextW(dc, text, -1, &measured, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
    DrawTextW(dc, text, -1, &area, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);

    RECT header{};
    ListView_GetGroupRect(list, id, LVGGR_HEADER, &header);
    const int half   = Scale(list, 4);
    const int middle = (area.top + area.bottom) / 2;
    const int center = header.right - Scale(list, 14);
    const RECT line{measured.right + padding, middle, center - half - padding, middle + 1};
    if (line.right > line.left) {
        FillRect(dc, &line, Brush(palette_.shadow));
    }
    const int tip = ListView_GetGroupState(list, id, LVGS_COLLAPSED) & LVGS_COLLAPSED ? half / 2 : -half / 2;
    const POINT arrow[]{{center - half, middle - tip}, {center, middle + tip}, {center + half, middle - tip}};
    const HPEN pen = CreatePen(PS_SOLID, std::max(1, Scale(list, 1)), palette_.faceText);
    const HGDIOBJ previous = SelectObject(dc, pen);
    Polyline(dc, arrow, ARRAYSIZE(arrow));
    SelectObject(dc, previous);
    DeleteObject(pen);
    result = CDRF_SKIPDEFAULT;
    return true;
}

bool HandleMenuBar(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& result)
{
    if (!dark_) {
        return false;
    }
    switch (msg) {
    case WM_UAHDRAWMENU: {
        MENUBARINFO info{};
        info.cbSize = sizeof(info);
        RECT window{};
        if (GetMenuBarInfo(hwnd, OBJID_MENU, 0, &info) && GetWindowRect(hwnd, &window)) {
            OffsetRect(&info.rcBar, -window.left, -window.top);
            FillRect(reinterpret_cast<const UahMenu*>(lParam)->dc, &info.rcBar, Brush(palette_.face));
        }
        result = 0;
        return true;
    }
    case WM_UAHDRAWMENUITEM:
        DrawMenuBarItem(hwnd, *reinterpret_cast<const UahDrawMenuItem*>(lParam));
        result = 0;
        return true;
    case WM_NCPAINT:
    case WM_NCACTIVATE:
        result = DefWindowProcW(hwnd, msg, wParam, lParam);
        PaintMenuBarLine(hwnd);
        return true;
    default:
        return false;
    }
}

LRESULT ColorText(WPARAM wParam)
{
    HDC dc = reinterpret_cast<HDC>(wParam);
    SetTextColor(dc, palette_.text);
    SetBkColor(dc, palette_.window);
    return reinterpret_cast<LRESULT>(Brush(palette_.window));
}

} // namespace Theme
