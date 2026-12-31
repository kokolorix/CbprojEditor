#include "ToolbarArea.h"

#include <commctrl.h>
#include <windowsx.h>

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "Theme.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorToolbarArea";
constexpr size_t kNone         = static_cast<size_t>(-1);

} // namespace

std::vector<BarPlace> ArrangeBars(const BarRows& rows, const std::vector<BarSize>& sizes, int width, int reserved)
{
    std::vector<BarPlace> places(sizes.size());
    std::vector<size_t> present; // in the current line
    size_t line = 0;
    int used    = 0;
    const auto limit = [&] { return std::max(0, width - (line == 0 ? reserved : 0)); };
    const auto finish = [&] {
        if (present.empty()) {
            return;
        }
        int rest = limit() - used; // below zero only for a single one
        int left = 0;
        for (const size_t bar : present) {
            const int more = std::min(rest, sizes[bar].full - sizes[bar].wanted);
            places[bar]    = {true, line, left, std::max(0, sizes[bar].wanted + more)};
            left += places[bar].width;
            rest -= more;
        }
        present.clear();
        used = 0;
        ++line;
    };
    for (const std::vector<size_t>& row : rows) {
        for (const size_t bar : row) {
            if (!sizes[bar].shown) {
                continue;
            }
            if (used + sizes[bar].wanted > limit()) {
                finish();
            }
            present.push_back(bar);
            used += sizes[bar].wanted;
        }
        finish();
    }
    return places;
}

BarRows MoveBar(BarRows rows, const BarDrop& drop)
{
    for (std::vector<size_t>& row : rows) { // what stays there keeps the place until the other one is found
        std::ranges::replace(row, drop.bar, kNone);
    }
    const size_t beside = drop.beside == drop.bar ? kNone : drop.beside;
    for (auto row = rows.begin(); row != rows.end(); ++row) {
        auto place = std::ranges::find(*row, beside);
        if (place == row->end()) {
            continue;
        }
        if (drop.after) {
            ++place;
        }
        if (drop.alone) {
            const std::vector<size_t> below(place, row->end());
            row->erase(place, row->end());
            row = rows.insert(row + 1, std::vector<size_t>{drop.bar});
            rows.insert(row + 1, below);
        } else {
            row->insert(place, drop.bar);
        }
        break;
    }
    for (std::vector<size_t>& row : rows) {
        std::erase(row, kNone);
    }
    std::erase_if(rows, [](const std::vector<size_t>& row) { return row.empty(); });
    return rows;
}

bool ToolbarArea::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

bool ToolbarArea::Create(HWND parent, int id, size_t count)
{
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!CreateWindowExW(0, kClassName, nullptr, WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, this)) {
        return false;
    }
    marker_ = CreateWindowExW(0, WC_STATICW, nullptr, WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 0, 0, hwnd_, nullptr, instance, nullptr);
    for (size_t i = 0; i < count; ++i) {
        const HWND bar = CreateWindowExW(0, TOOLBARCLASSNAMEW, nullptr,
                                         WS_CHILD | WS_CLIPSIBLINGS | TBSTYLE_FLAT | TBSTYLE_LIST | TBSTYLE_TOOLTIPS |
                                             CCS_NODIVIDER | CCS_NORESIZE | CCS_NOPARENTALIGN,
                                         0, 0, 0, 0, hwnd_, nullptr, instance, nullptr);
        if (!bar) {
            return false;
        }
        SendMessageW(bar, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
        // Buttons without BTNS_SHOWTEXT show their text as a tooltip instead.
        SendMessageW(bar, TB_SETEXTENDEDSTYLE, 0, TBSTYLE_EX_MIXEDBUTTONS | TBSTYLE_EX_DRAWDDARROWS);
        bars_.push_back(bar);
    }
    return marker_ != nullptr;
}

bool ToolbarArea::Has(HWND window) const
{
    return window && (window == hwnd_ || std::ranges::find(bars_, window) != bars_.end());
}

void ToolbarArea::ApplyTheme()
{
    for (const HWND bar : bars_) {
        Theme::ApplyToControl(bar);
    }
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void ToolbarArea::Place(const std::vector<BarPlace>& places, int last)
{
    std::vector<int> heights;
    for (const HWND bar : bars_) {
        heights.push_back(HIWORD(SendMessageW(bar, TB_GETBUTTONSIZE, 0, 0)));
    }
    const int barHeight = std::ranges::max(heights);
    RECT parent{};
    GetClientRect(GetParent(hwnd_), &parent);
    size_t lines = 1; // the last one is always there
    for (const BarPlace& place : places) {
        lines = place.shown ? std::max(lines, place.line + 1) : lines;
    }
    places_     = places;
    lineHeight_ = barHeight + Scale(2);
    height_     = static_cast<int>(lines) * lineHeight_ + Scale(2);
    const auto move = [](HWND window, const RECT& area, bool shown) {
        RECT present{};
        GetWindowRect(window, &present);
        MapWindowPoints(nullptr, GetParent(window), reinterpret_cast<POINT*>(&present), 2);
        const bool visible = (GetWindowLongPtrW(window, GWL_STYLE) & WS_VISIBLE) != 0;
        if (shown != visible || (shown && !EqualRect(&present, &area))) {
            SetWindowPos(window, nullptr, area.left, area.top, area.right - area.left, area.bottom - area.top,
                         SWP_NOZORDER | SWP_NOACTIVATE | (shown ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
        }
    };
    const auto top = [&](size_t bar, size_t line) {
        return static_cast<int>(line) * lineHeight_ + Scale(2) + (barHeight - heights[bar]) / 2;
    };
    move(hwnd_, {0, 0, parent.right, height_}, true);
    for (size_t i = 0; i < places.size(); ++i) {
        const BarPlace& place = places[i];
        const int left = place.left + GripWidth();
        const int y    = top(i, place.line);
        move(bars_[i], {left, y, std::max(left, place.left + place.width), y + heights[i]}, place.shown);
    }
    const int y = top(bars_.size() - 1, 0);
    move(bars_.back(), {parent.right - last, y, parent.right, y + heights.back()}, true);
    InvalidateRect(hwnd_, nullptr, TRUE); // the grips; the toolbars are clipped
}

RECT ToolbarArea::GripRect(size_t bar) const
{
    const BarPlace& place = places_[bar];
    const int top = static_cast<int>(place.line) * lineHeight_ + Scale(2);
    return {place.left, top, place.left + GripWidth(), top + lineHeight_ - Scale(2)};
}

std::optional<size_t> ToolbarArea::GripAt(POINT point) const
{
    for (size_t i = 0; i < places_.size(); ++i) {
        if (const RECT grip = GripRect(i); places_[i].shown && PtInRect(&grip, point)) {
            return i;
        }
    }
    return std::nullopt;
}

/// Above, below and on the edge between two lines, the toolbar gets a row of its own.
BarDrop ToolbarArea::DropAt(POINT point) const
{
    std::vector<size_t> order;
    for (size_t i = 0; i < places_.size(); ++i) {
        if (places_[i].shown) {
            order.push_back(i);
        }
    }
    std::ranges::sort(order, {}, [this](size_t bar) { return std::pair{places_[bar].line, places_[bar].left}; });
    BarDrop drop{*pressed_, order.front(), false, true};
    if (point.y < 0) {
        return drop;
    }
    if (point.y >= height_) {
        drop.beside = order.back();
        drop.after  = true;
        return drop;
    }
    const size_t last = places_[order.back()].line;
    const size_t line = std::min(static_cast<size_t>(point.y / lineHeight_), last);
    const size_t edge = static_cast<size_t>((point.y + lineHeight_ / 2) / lineHeight_); // the nearest one
    drop.alone = edge > 0 && edge <= last && std::abs(point.y - static_cast<int>(edge) * lineHeight_) <= Scale(3);
    for (const size_t bar : order) {
        const BarPlace& place = places_[bar];
        if (drop.alone ? place.line == edge : place.line == line) {
            drop.beside = bar;
            drop.after  = !drop.alone && point.x >= place.left + place.width / 2;
            if (!drop.after) {
                break;
            }
        }
    }
    return drop;
}

void ToolbarArea::ShowMarker(const BarDrop& drop)
{
    const BarPlace& place = places_[drop.beside];
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int stroke = Scale(2);
    const int top    = static_cast<int>(place.line) * lineHeight_;
    RECT area{0, 0, client.right, stroke};
    if (drop.alone) {
        OffsetRect(&area, 0, drop.after ? client.bottom - stroke : top);
    } else {
        const int x = drop.after ? place.left + place.width : place.left;
        area = {x, top + Scale(2), x + stroke, top + lineHeight_};
    }
    SetWindowPos(marker_, HWND_TOP, area.left, area.top, area.right - area.left, area.bottom - area.top,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void ToolbarArea::Cancel()
{
    pressed_.reset();
    drop_.reset();
    ShowWindow(marker_, SW_HIDE);
}

/// Until the mouse is released. The keys would go to the control with the focus, and Escape would do something else there.
void ToolbarArea::WaitForDrop()
{
    MSG msg{};
    while (GetCapture() == hwnd_) {
        const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) {
            ReleaseCapture();
            if (got == 0) {
                PostQuitMessage(static_cast<int>(msg.wParam)); // for the loop of the application
            }
            return;
        }
        if (msg.message >= WM_KEYFIRST && msg.message <= WM_KEYLAST) {
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
                ReleaseCapture();
            }
        } else {
            DispatchMessageW(&msg);
        }
    }
}

LRESULT CALLBACK ToolbarArea::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<ToolbarArea*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<ToolbarArea*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT ToolbarArea::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    switch (msg) {
    case WM_COMMAND:
    case WM_NOTIFY:
        return SendMessageW(GetParent(hwnd_), msg, wParam, lParam);
    case WM_CTLCOLORSTATIC:
        return reinterpret_cast<LRESULT>(Theme::Brush(Theme::Colors().accent));
    case WM_ERASEBKGND: // a flat toolbar asks for this as well, with its own device context
    case WM_PRINTCLIENT: {
        const HDC dc = reinterpret_cast<HDC>(wParam);
        RECT area{};
        GetClipBox(dc, &area);
        FillRect(dc, &area, Theme::Brush(Theme::Colors().face));
        return TRUE;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        Paint(BeginPaint(hwnd_, &ps));
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_SETCURSOR: {
        POINT mouse{};
        GetCursorPos(&mouse);
        ScreenToClient(hwnd_, &mouse);
        if (reinterpret_cast<HWND>(wParam) == hwnd_ && GripAt(mouse)) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            return TRUE;
        }
        break;
    }
    case WM_LBUTTONDOWN:
        if (const std::optional<size_t> bar = GripAt(point)) {
            SetCapture(hwnd_);
            pressed_ = bar;
            start_   = point;
            WaitForDrop();
        }
        return 0;
    case WM_MOUSEMOVE:
        if (!pressed_) {
            return 0;
        }
        if (drop_ || std::abs(point.x - start_.x) >= GetSystemMetrics(SM_CXDRAG) ||
            std::abs(point.y - start_.y) >= GetSystemMetrics(SM_CYDRAG)) {
            if (const BarDrop drop = DropAt(point); drop_ != drop) {
                drop_ = drop;
                ShowMarker(drop);
            }
        }
        return 0;
    case WM_LBUTTONUP: {
        const std::optional<BarDrop> drop = drop_;
        if (GetCapture() == hwnd_ && !(wParam & MK_RBUTTON)) {
            ReleaseCapture();
        }
        if (drop) {
            dropped_ = *drop;
            SendMessageW(GetParent(hwnd_), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(hwnd_), kDropped), reinterpret_cast<LPARAM>(hwnd_));
        }
        return 0;
    }
    case WM_RBUTTONDOWN:
        if (pressed_) { // cancels as well, but keeps the mouse, as releasing the button would open the context menu
            Cancel();
        }
        return 0;
    case WM_RBUTTONUP:
        if (GetCapture() == hwnd_) {
            ReleaseCapture();
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        Cancel();
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

void ToolbarArea::Paint(HDC dc) const
{
    const Palette& colors = Theme::Colors();
    const int dot  = Scale(2);
    const int step = Scale(4);
    for (size_t i = 0; i < places_.size(); ++i) {
        if (!places_[i].shown) {
            continue;
        }
        const RECT grip  = GripRect(i);
        const int x      = grip.left + Scale(4);
        const int height = (grip.bottom - grip.top) * 2 / 3;
        const int top    = (grip.top + grip.bottom - height) / 2;
        for (int y = top; y + dot <= top + height; y += step) {
            const RECT part{x, y, x + dot, y + dot};
            FillRect(dc, &part, Theme::Brush(colors.grayText));
        }
    }
}
