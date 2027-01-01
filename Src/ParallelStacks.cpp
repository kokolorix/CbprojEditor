#include "ParallelStacks.h"

#include <windowsx.h>
#include <commctrl.h>
#include <uxtheme.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <iterator>
#include <utility>

#include "Theme.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorParallelStacks";
constexpr int kMinZoom = 30; // percent
constexpr int kMaxZoom = 300;

// Sizes at 96 DPI
constexpr int kMargin   = 12; // around the picture
constexpr int kGapX     = 16; // between boxes
constexpr int kGapY     = 32;
constexpr int kIndent   = 8;  // of the text in a box
constexpr int kMinWidth = 120;
constexpr int kMaxWidth = 360;

} // namespace

bool ParallelStacks::Register(HINSTANCE instance)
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

bool ParallelStacks::Create(HWND parent, int id)
{
    if (!CreateWindowExW(0, kClassName, L"Parallel Stacks", WS_CHILD | WS_TABSTOP | WS_HSCROLL | WS_VSCROLL, 0, 0, 0, 0, parent,
                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), this)) {
        return false;
    }
    tips_ = CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT, CW_USEDEFAULT,
                            CW_USEDEFAULT, CW_USEDEFAULT, hwnd_, nullptr, GetModuleHandleW(nullptr), nullptr);
    TTTOOLINFOW info{};
    info.cbSize   = sizeof(info);
    info.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
    info.hwnd     = hwnd_;
    info.uId      = reinterpret_cast<UINT_PTR>(hwnd_);
    info.lpszText = LPSTR_TEXTCALLBACKW;
    SendMessageW(tips_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
    SendMessageW(tips_, TTM_SETMAXTIPWIDTH, 0, 800);
    return tips_ != nullptr;
}

LRESULT CALLBACK ParallelStacks::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<ParallelStacks*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<ParallelStacks*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT ParallelStacks::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; // for the messages of the mouse
    switch (msg) {
    case WM_SIZE:
        UpdateScrollBars();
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
    case WM_HSCROLL:
        OnScroll(SB_HORZ, LOWORD(wParam));
        return 0;
    case WM_VSCROLL:
        OnScroll(SB_VERT, LOWORD(wParam));
        return 0;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        if (msg == WM_MOUSEWHEEL && (GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL)) {
            POINT place = point;
            ScreenToClient(hwnd_, &place);
            Zoom(zoom_ * (delta > 0 ? 11 : 9) / 10 + (delta > 0 ? 1 : 0), place);
        } else if (msg == WM_MOUSEHWHEEL) {
            Scroll(offset_.x + MulDiv(delta, 3 * row_, WHEEL_DELTA), offset_.y);
        } else if (GET_KEYSTATE_WPARAM(wParam) & MK_SHIFT) {
            Scroll(offset_.x - MulDiv(delta, 3 * row_, WHEEL_DELTA), offset_.y);
        } else {
            Scroll(offset_.x, offset_.y - MulDiv(delta, 3 * row_, WHEEL_DELTA));
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
        SetFocus(hwnd_);
        if (Place place; Find(point, place)) {
            if (place.row > 0) {
                Choose(place, boxes_[place.box].threads.front(), kSelect);
            }
        } else {
            SetCapture(hwnd_);
            panning_ = true;
            grabbed_ = {point.x + offset_.x, point.y + offset_.y};
            SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
        }
        return 0;
    case WM_LBUTTONDBLCLK:
        if (Place place; Find(point, place) && place.row > 0) {
            Choose(place, boxes_[place.box].threads.front(), kGo);
        }
        return 0;
    case WM_MOUSEMOVE: {
        if (panning_) {
            Scroll(grabbed_.x - point.x, grabbed_.y - point.y);
            return 0;
        }
        Place place;
        const bool has = Find(point, place);
        if (has != hasHot_ || !(place == hot_)) {
            hasHot_ = has;
            hot_    = place;
            SendMessageW(tips_, TTM_POP, 0, 0);
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (panning_) {
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        panning_ = false;
        return 0;
    case WM_CONTEXTMENU:
        ShowMenu(point);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_KEYDOWN:
        switch (wParam) {
        case VK_LEFT: Scroll(offset_.x - 2 * row_, offset_.y); return 0;
        case VK_RIGHT: Scroll(offset_.x + 2 * row_, offset_.y); return 0;
        case VK_UP: Scroll(offset_.x, offset_.y - 2 * row_); return 0;
        case VK_DOWN: Scroll(offset_.x, offset_.y + 2 * row_); return 0;
        default: break;
        }
        break;
    case WM_NOTIFY: {
        auto& header = *reinterpret_cast<NMHDR*>(lParam);
        if (header.code == TTN_GETDISPINFOW) {
            tip_ = hasHot_ ? TipText(hot_) : std::wstring();
            reinterpret_cast<NMTTDISPINFOW&>(header).lpszText = tip_.data();
        }
        return 0;
    }
    case WM_DESTROY:
        if (zoomed_) {
            DeleteObject(std::exchange(zoomed_, nullptr));
        }
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

void ParallelStacks::Notify(int code) const
{
    SendMessageW(GetParent(hwnd_), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(hwnd_), code), reinterpret_cast<LPARAM>(hwnd_));
}

// --- The content ---

void ParallelStacks::Show(std::vector<debug::Thread> threads, std::vector<std::vector<debug::Frame>> stacks)
{
    threads_ = std::move(threads);
    stacks_  = std::move(stacks);
    threads_.resize(stacks_.size());
    Build();
    ShowCurrent();
}

void ParallelStacks::Clear()
{
    Show({}, {});
}

void ParallelStacks::SetCurrent(size_t thread, size_t frame)
{
    if (thread != thread_ || frame != frame_) {
        thread_ = thread;
        frame_  = frame;
        ShowCurrent();
    }
}

void ParallelStacks::SetRunning(bool running)
{
    running_ = running;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void ParallelStacks::ShowExternalCode(bool show)
{
    external_ = show;
    Build();
    ShowCurrent();
}

void ParallelStacks::Build()
{
    calls_.clear();
    boxes_.clear();
    hasHot_ = false;
    std::vector<size_t> all;
    for (const std::vector<debug::Frame>& stack : stacks_) {
        std::vector<Call>& calls = calls_.emplace_back();
        for (size_t i = stack.size(); i-- > 0;) {
            const debug::Frame& frame = stack[i];
            if (!external_ && frame.external) {
                if (calls.empty() || !calls.back().external) {
                    calls.push_back({L"[External Code]", i, i, true});
                }
                calls.back().first = i;
            } else {
                calls.push_back({frame.external && frame.line == 0 ? frame.module + L"!" + frame.function : frame.function, i, i, frame.external});
            }
        }
        if (!calls.empty()) {
            all.push_back(calls_.size() - 1);
        }
    }
    lowest_ = AddBoxes(all, 0);
    Arrange();
}

std::vector<size_t> ParallelStacks::AddBoxes(const std::vector<size_t>& threads, size_t level)
{
    const auto same = [this](size_t a, size_t b, size_t at) {
        return calls_[a].size() > at && calls_[b].size() > at && calls_[a][at].text == calls_[b][at].text;
    };
    std::vector<size_t> added;
    std::vector<size_t> rest = threads;
    std::erase_if(rest, [this, level](size_t thread) { return calls_[thread].size() <= level; });
    while (!rest.empty()) {
        Box box;
        box.level = level;
        const size_t first = rest.front();
        std::ranges::copy_if(rest, std::back_inserter(box.threads), [&](size_t thread) { return same(first, thread, level); });
        std::erase_if(rest, [&box](size_t thread) { return std::ranges::find(box.threads, thread) != box.threads.end(); });
        box.count = 1;
        while (calls_[first].size() > level + box.count && std::ranges::all_of(box.threads, [&](size_t thread) {
            return same(first, thread, level + box.count);
        })) {
            ++box.count;
        }
        const size_t index = boxes_.size();
        boxes_.push_back(box);
        std::vector<size_t> above = AddBoxes(box.threads, level + box.count); // the vector grows
        boxes_[index].above = std::move(above);
        added.push_back(index);
    }
    return added;
}

// --- Places ---

void ParallelStacks::Arrange()
{
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, zoomed_ ? zoomed_ : GetStockObject(DEFAULT_GUI_FONT));
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    row_ = metrics.tmHeight + Scale(3);
    const auto width = [dc](const std::wstring& text) {
        SIZE size{};
        GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
        return static_cast<int>(size.cx);
    };
    for (Box& box : boxes_) {
        int widest = width(Title(box));
        for (size_t row = 1; row <= box.count; ++row) {
            widest = std::max(widest, width(CallAt(box, row).text));
        }
        box.area = {0, 0, std::clamp(widest + 2 * Scale(kIndent) + 2, Scale(kMinWidth), Scale(kMaxWidth)),
                    static_cast<int>(box.count + 1) * row_ + Scale(6)};
    }
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);

    int left = Scale(kMargin);
    for (const size_t box : lowest_) {
        left = Put(box, left, 0) + Scale(kGapX);
    }
    // They were put upwards from 0.
    int top = 0;
    for (const Box& box : boxes_) {
        top = std::min(top, static_cast<int>(box.area.top));
    }
    for (Box& box : boxes_) {
        OffsetRect(&box.area, 0, Scale(kMargin) - top);
    }
    size_ = boxes_.empty() ? SIZE{} : SIZE{left - Scale(kGapX) + Scale(kMargin), 2 * Scale(kMargin) - top};
    UpdateScrollBars();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

/// With the boxes above it.
int ParallelStacks::Width(size_t index) const
{
    int above = 0;
    for (const size_t other : boxes_[index].above) {
        above += Width(other) + (above > 0 ? Scale(kGapX) : 0);
    }
    return std::max(above, static_cast<int>(boxes_[index].area.right - boxes_[index].area.left));
}

/// Returns the right end of it and the boxes above it.
int ParallelStacks::Put(size_t index, int left, int bottom)
{
    Box& box = boxes_[index];
    const int all    = Width(index);
    const int width  = box.area.right - box.area.left;
    const int height = box.area.bottom - box.area.top;
    box.area = {left + (all - width) / 2, bottom - height, left + (all - width) / 2 + width, bottom};
    int above = box.above.empty() ? 0 : -Scale(kGapX);
    for (const size_t other : box.above) {
        above += Width(other) + Scale(kGapX);
    }
    int x = left + (all - above) / 2;
    for (const size_t other : box.above) {
        x = Put(other, x, bottom - height - Scale(kGapY)) + Scale(kGapX);
    }
    return left + all;
}

const ParallelStacks::Call& ParallelStacks::CallAt(const Box& box, size_t row) const
{
    return calls_[box.threads.front()][box.level + box.count - row];
}

bool ParallelStacks::IsCurrent(const Box& box) const
{
    return std::ranges::find(box.threads, thread_) != box.threads.end();
}

bool ParallelStacks::Find(POINT point, Place& place) const
{
    const POINT at{point.x + offset_.x, point.y + offset_.y};
    for (size_t i = 0; i < boxes_.size(); ++i) {
        if (PtInRect(&boxes_[i].area, at)) {
            const auto row = static_cast<size_t>((at.y - boxes_[i].area.top) / std::max(1, row_));
            place = {i, std::min(row, boxes_[i].count)};
            return true;
        }
    }
    return false;
}

void ParallelStacks::Choose(const Place& place, size_t thread, int code)
{
    if (running_) {
        return;
    }
    const Box& box = boxes_[place.box];
    if (code != 0 && IsCurrent(box) && thread == box.threads.front()) { // the one that is chosen already is as good
        thread = thread_;
    }
    thread_ = thread;
    frame_  = calls_[thread][box.level + box.count - std::max<size_t>(1, place.row)].first;
    InvalidateRect(hwnd_, nullptr, FALSE);
    Notify(code == 0 ? kGo : code);
}

/// The threads of a box.
void ParallelStacks::ShowMenu(POINT point)
{
    POINT at = point;
    ScreenToClient(hwnd_, &at);
    Place place;
    if (running_ || (point.x == -1 && point.y == -1) || !Find(at, place)) {
        return;
    }
    const std::vector<size_t> threads = boxes_[place.box].threads;
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < threads.size(); ++i) {
        AppendMenuW(menu, MF_STRING | (threads[i] == thread_ ? MF_CHECKED : 0), i + 1, (L"Go to " + ThreadText(threads[i])).c_str());
    }
    const auto chosen = static_cast<size_t>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr));
    DestroyMenu(menu);
    // The program may have gone on while the menu was open.
    if (chosen > 0 && chosen <= threads.size() && place.box < boxes_.size() && boxes_[place.box].threads == threads) {
        Choose(place, threads[chosen - 1], 0);
    }
}

// --- Scrolling ---

void ParallelStacks::UpdateScrollBars()
{
    if (std::exchange(updating_, true)) {
        return;
    }
    for (int pass = 0; pass < 3; ++pass) { // one bar takes space from the other
        RECT client{};
        GetClientRect(hwnd_, &client);
        offset_.x = std::clamp<LONG>(offset_.x, 0, std::max<LONG>(0, size_.cx - client.right));
        offset_.y = std::clamp<LONG>(offset_.y, 0, std::max<LONG>(0, size_.cy - client.bottom));
        SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS, 0, std::max<int>(0, size_.cx - 1), static_cast<UINT>(client.right),
                        offset_.x, 0};
        SetScrollInfo(hwnd_, SB_HORZ, &info, TRUE);
        info.nMax  = std::max<int>(0, size_.cy - 1);
        info.nPage = static_cast<UINT>(client.bottom);
        info.nPos  = offset_.y;
        SetScrollInfo(hwnd_, SB_VERT, &info, TRUE);
    }
    updating_ = false;
}

void ParallelStacks::Scroll(int x, int y)
{
    offset_ = {x, y};
    UpdateScrollBars();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void ParallelStacks::OnScroll(int bar, int code)
{
    SCROLLINFO info{sizeof(info), SIF_ALL, 0, 0, 0, 0, 0};
    GetScrollInfo(hwnd_, bar, &info);
    int at = info.nPos;
    switch (code) {
    case SB_LINEUP: at -= row_; break;
    case SB_LINEDOWN: at += row_; break;
    case SB_PAGEUP: at -= static_cast<int>(info.nPage); break;
    case SB_PAGEDOWN: at += static_cast<int>(info.nPage); break;
    case SB_TOP: at = 0; break;
    case SB_BOTTOM: at = info.nMax; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: at = info.nTrackPos; break;
    default: return;
    }
    bar == SB_HORZ ? Scroll(at, offset_.y) : Scroll(offset_.x, at);
}

/// What is under the mouse stays there.
void ParallelStacks::Zoom(int percent, POINT point)
{
    const int before = zoom_;
    zoom_ = std::clamp(percent, kMinZoom, kMaxZoom);
    if (zoom_ == before) {
        return;
    }
    const POINT at{MulDiv(offset_.x + point.x, zoom_, before) - point.x, MulDiv(offset_.y + point.y, zoom_, before) - point.y};
    MakeFont();
    Arrange();
    Scroll(at.x, at.y);
}

void ParallelStacks::ShowCurrent()
{
    InvalidateRect(hwnd_, nullptr, FALSE);
    RECT client{};
    GetClientRect(hwnd_, &client);
    for (const Box& box : boxes_) {
        for (size_t row = 1; IsCurrent(box) && row <= box.count; ++row) {
            const Call& call = calls_[thread_][box.level + box.count - row];
            if (frame_ < call.first || frame_ > call.last) {
                continue;
            }
            const int y = box.area.top + static_cast<int>(row) * row_;
            POINT at    = offset_;
            if (box.area.left < at.x || box.area.right > at.x + client.right) {
                at.x = box.area.left - Scale(kMargin);
            }
            if (y - row_ < at.y || y + 2 * row_ > at.y + client.bottom) {
                at.y = y - client.bottom / 3;
            }
            Scroll(at.x, at.y);
            return;
        }
    }
}

// --- Appearance ---

void ParallelStacks::Move(const RECT& area)
{
    MoveWindow(hwnd_, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top), TRUE);
}

void ParallelStacks::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    SendMessageW(tips_, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
    MakeFont();
    Arrange();
}

void ParallelStacks::MakeFont()
{
    LOGFONTW data{};
    if (font_ && GetObjectW(font_, sizeof(data), &data)) {
        data.lfHeight = MulDiv(data.lfHeight, zoom_, 100);
        if (const HFONT created = CreateFontIndirectW(&data)) {
            if (const HFONT previous = std::exchange(zoomed_, created)) {
                DeleteObject(previous);
            }
        }
    }
}

void ParallelStacks::ApplyTheme()
{
    Theme::ApplyToControl(hwnd_);
    Theme::ApplyToControl(tips_);
    InvalidateRect(hwnd_, nullptr, TRUE);
}

std::wstring ParallelStacks::ThreadText(size_t thread) const
{
    const debug::Thread& data = threads_[thread];
    return std::format(L"[{}] {}", data.id, data.name.empty() ? L"Thread" : data.name);
}

std::wstring ParallelStacks::Title(const Box& box) const
{
    return box.threads.size() == 1 ? ThreadText(box.threads.front()) : std::format(L"{} Threads", box.threads.size());
}

std::wstring ParallelStacks::TipText(const Place& place) const
{
    if (place.box >= boxes_.size()) {
        return {};
    }
    const Box& box = boxes_[place.box];
    std::wstring text;
    if (place.row == 0) {
        for (const size_t thread : box.threads) {
            text += (text.empty() ? L"" : L"\r\n") + ThreadText(thread);
        }
        return text;
    }
    const Call& call = CallAt(box, place.row);
    for (size_t i = call.first; i <= call.last && i < call.first + 30; ++i) {
        const debug::Frame& frame = stacks_[box.threads.front()][i];
        text += (text.empty() ? L"" : L"\r\n") + frame.module + L"!" + frame.function;
        if (frame.line > 0) {
            text += std::format(L"  {} ({})", std::filesystem::path(frame.file).filename().wstring(), frame.line);
        }
    }
    return text;
}

void ParallelStacks::Paint(HDC dc) const
{
    const Palette& colors = Theme::Colors();
    RECT client{};
    GetClientRect(hwnd_, &client);
    FillRect(dc, &client, Theme::Brush(colors.window));
    const int state = SaveDC(dc);
    SelectObject(dc, zoomed_ ? zoomed_ : GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(dc, TRANSPARENT);
    if (boxes_.empty()) {
        SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT)); // the size of the picture is not for this
        SetTextColor(dc, colors.grayText);
        InflateRect(&client, -Scale(kMargin), -Scale(kMargin));
        DrawTextW(dc, L"The calls of all threads are here while a program is stopped", -1, &client, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
        RestoreDC(dc, state);
        return;
    }
    const HPEN plain = CreatePen(PS_SOLID, 1, colors.grayText);
    const HPEN thick = CreatePen(PS_SOLID, std::max(2, Scale(2)), running_ ? colors.grayText : colors.accent);
    SetViewportOrgEx(dc, -offset_.x, -offset_.y, nullptr);
    for (const Box& box : boxes_) {
        for (const size_t other : box.above) {
            const RECT& above = boxes_[other].area;
            SelectObject(dc, IsCurrent(boxes_[other]) ? thick : plain);
            MoveToEx(dc, (above.left + above.right) / 2, above.bottom, nullptr);
            LineTo(dc, (box.area.left + box.area.right) / 2, box.area.top);
        }
    }
    for (const Box& box : boxes_) {
        SelectObject(dc, IsCurrent(box) ? thick : plain);
        PaintBox(dc, box);
    }
    RestoreDC(dc, state);
    DeleteObject(plain);
    DeleteObject(thick);
}

/// With the pen that is selected.
void ParallelStacks::PaintBox(HDC dc, const Box& box) const
{
    const Palette& colors = Theme::Colors();
    SelectObject(dc, Theme::Brush(colors.window));
    Rectangle(dc, box.area.left, box.area.top, box.area.right, box.area.bottom);
    RECT line{box.area.left + 1, box.area.top + 1, box.area.right - 1, box.area.top + row_};
    FillRect(dc, &line, Theme::Brush(colors.face));
    const auto text = [&](const std::wstring& content, COLORREF color, UINT format) {
        RECT area = line;
        InflateRect(&area, -Scale(kIndent), 0);
        SetTextColor(dc, color);
        DrawTextW(dc, content.c_str(), static_cast<int>(content.size()), &area,
                  format | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    };
    text(Title(box), running_ ? colors.grayText : colors.faceText, DT_CENTER);
    for (size_t row = 1; row <= box.count; ++row) {
        line.top    = box.area.top + static_cast<int>(row) * row_ + 1;
        line.bottom = line.top + row_;
        const Call& call = CallAt(box, row);
        if (IsCurrent(box) && !running_) {
            const Call& own = calls_[thread_][box.level + box.count - row];
            if (frame_ >= own.first && frame_ <= own.last) {
                RECT mark = line;
                InflateRect(&mark, -Scale(2), 0);
                FillRect(dc, &mark, Theme::Brush(colors.faceChecked));
            }
        }
        text(call.text, running_ || call.external ? colors.grayText : colors.text, DT_LEFT);
    }
}
