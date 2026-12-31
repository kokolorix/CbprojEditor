#include "DialogText.h"

#include <algorithm>

#include "Theme.h"

std::wstring TrimmedText(HWND control)
{
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(control)), L'\0');
    GetWindowTextW(control, text.data(), static_cast<int>(text.size()) + 1);
    const size_t first = text.find_first_not_of(L' ');
    return first == std::wstring::npos ? std::wstring() : text.substr(first, text.find_last_not_of(L' ') - first + 1);
}

bool IsIdentifier(const std::wstring& text)
{
    const auto letter = [](wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'_'; };
    return !text.empty() && text.size() <= 100 && letter(text.front()) &&
           std::ranges::all_of(text, [&letter](wchar_t c) { return letter(c) || (c >= L'0' && c <= L'9'); });
}

bool IsFileName(const std::wstring& name)
{
    return !name.empty() && name.find_first_of(L"\\/:*?\"<>|$%") == std::wstring::npos && name.back() != L'.';
}

bool IsFormClass(const std::wstring& name)
{
    return IsIdentifier(name) && name.front() == L'T' && IsIdentifier(name.substr(1));
}

void DrawListLine(const DRAWITEMSTRUCT& draw)
{
    if (draw.itemID == static_cast<UINT>(-1)) {
        return;
    }
    const bool combo    = draw.CtlType == ODT_COMBOBOX;
    const bool selected = draw.itemState & ODS_SELECTED && !(draw.itemState & ODS_COMBOBOXEDIT);
    const LRESULT length = SendMessageW(draw.hwndItem, combo ? CB_GETLBTEXTLEN : LB_GETTEXTLEN, draw.itemID, 0);
    std::wstring text(static_cast<size_t>(std::max<LRESULT>(length, 0)), L'\0');
    SendMessageW(draw.hwndItem, combo ? CB_GETLBTEXT : LB_GETTEXT, draw.itemID, reinterpret_cast<LPARAM>(text.data()));
    FillRect(draw.hDC, &draw.rcItem, Theme::Brush(selected ? Theme::Colors().selection : Theme::Colors().window));
    SetBkMode(draw.hDC, TRANSPARENT);
    SetTextColor(draw.hDC, selected && !Theme::IsDark() ? GetSysColor(COLOR_HIGHLIGHTTEXT) : Theme::Colors().text);
    RECT rect = draw.rcItem;
    InflateRect(&rect, -MulDiv(4, static_cast<int>(GetDpiForWindow(draw.hwndItem)), 96), 0);
    DrawTextW(draw.hDC, text.c_str(), -1, &rect, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
}

void PlaceDialog(HWND dialog, SIZE size)
{
    const auto dpi = static_cast<int>(GetDpiForWindow(dialog));
    RECT own{};
    GetWindowRect(dialog, &own);
    size = {size.cx ? MulDiv(size.cx, dpi, USER_DEFAULT_SCREEN_DPI) : own.right - own.left,
            size.cy ? MulDiv(size.cy, dpi, USER_DEFAULT_SCREEN_DPI) : own.bottom - own.top};
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(MonitorFromWindow(GetParent(dialog), MONITOR_DEFAULTTONEAREST), &info);
    const RECT& work = info.rcWork;
    RECT owner = work;
    GetWindowRect(GetParent(dialog), &owner);
    size.cx = std::min(size.cx, work.right - work.left);
    size.cy = std::min(size.cy, work.bottom - work.top);
    const LONG x = std::clamp((owner.left + owner.right - size.cx) / 2, work.left, work.right - size.cx);
    const LONG y = std::clamp((owner.top + owner.bottom - size.cy) / 2, work.top, work.bottom - size.cy);
    SetWindowPos(dialog, nullptr, x, y, size.cx, size.cy, SWP_NOZORDER | SWP_NOACTIVATE);
}

SIZE SizeOfDialog(HWND dialog)
{
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    if (!GetWindowPlacement(dialog, &placement)) {
        return {};
    }
    const RECT& rect = placement.rcNormalPosition;
    const auto dpi = static_cast<int>(GetDpiForWindow(dialog));
    return {MulDiv(rect.right - rect.left, USER_DEFAULT_SCREEN_DPI, dpi),
            MulDiv(rect.bottom - rect.top, USER_DEFAULT_SCREEN_DPI, dpi)};
}
