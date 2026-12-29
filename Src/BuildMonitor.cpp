#include "BuildMonitor.h"

#include <windowsx.h>
#include <uxtheme.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <iterator>

#include "Theme.h"

#pragma comment(lib, "msimg32.lib")
#pragma comment(lib, "uxtheme.lib")

namespace {

constexpr wchar_t kClassName[]  = L"CbprojEditorBuildMonitor";
constexpr UINT_PTR kTimer       = 1;
constexpr UINT kInterval        = 200; // ms, while a build runs
constexpr int kPadding          = 4;   // at 96 DPI
constexpr int kMaxNamePercent   = 50;  // of the width
constexpr int kFixedRows        = 3;   // CPU, HDD and the summary

/// From the top of a bar to its bottom. The text on it is white in both themes.
struct BarColors {
    COLORREF top;
    COLORREF bottom;
};
constexpr BarColors kSucceeded{RGB(46, 150, 74), RGB(0, 88, 20)};
constexpr BarColors kRunning{RGB(108, 136, 220), RGB(16, 20, 130)};
constexpr BarColors kFailed{RGB(222, 92, 84), RGB(130, 12, 12)};
constexpr BarColors kStopped{RGB(140, 140, 140), RGB(80, 80, 80)};
constexpr COLORREF kBarText = RGB(255, 255, 255);

struct Colors {
    COLORREF succeeded; ///< The names.
    COLORREF running;
    COLORREF failed;
    COLORREF cpuLine;
    COLORREF cpuArea;
    COLORREF diskLine;
    COLORREF diskArea;
};
constexpr Colors kLight{RGB(0, 120, 30),    RGB(20, 80, 200),  RGB(200, 20, 20),  RGB(150, 60, 160),
                        RGB(226, 196, 230), RGB(30, 120, 190), RGB(190, 218, 238)};
constexpr Colors kDark{RGB(120, 225, 120), RGB(90, 160, 255), RGB(255, 110, 110), RGB(200, 110, 210),
                       RGB(88, 42, 96),    RGB(80, 170, 230), RGB(28, 66, 96)};

/// Those of the names, for the current theme.
COLORREF NameColor(BuildTimeline::State state)
{
    if (Theme::IsHighContrast()) {
        return Theme::Colors().text;
    }
    const Colors& colors = Theme::IsDark() ? kDark : kLight;
    switch (state) {
    case BuildTimeline::State::Running:
        return colors.running;
    case BuildTimeline::State::Succeeded:
        return colors.succeeded;
    case BuildTimeline::State::Failed:
        return colors.failed;
    default:
        return Theme::Colors().grayText;
    }
}

std::wstring DurationText(double seconds)
{
    if (seconds < 59.95) {
        return std::format(L"{:.1f}s", seconds);
    }
    const auto whole = static_cast<long long>(seconds + 0.5);
    return whole < 3600 ? std::format(L"{}m{:02}s", whole / 60, whole % 60)
                        : std::format(L"{}h{:02}m{:02}s", whole / 3600, whole / 60 % 60, whole % 60);
}

/// How many seconds the width stands for. While a build runs this grows in steps, so that the bars do not shrink all the
/// time.
double TimeSpan(double elapsed)
{
    for (const double step : {5, 10, 20, 30, 60, 120, 180, 300, 600, 900, 1200, 1800, 2700, 3600}) {
        if (elapsed <= step) {
            return step;
        }
    }
    return std::ceil(elapsed / 3600) * 3600;
}

int TextWidth(HDC dc, const std::wstring& text)
{
    SIZE size{};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
    return size.cx;
}

void Text(HDC dc, const std::wstring& text, RECT area, UINT format, COLORREF color)
{
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &area,
              format | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
}

void FillBar(HDC dc, const RECT& bar, const BarColors& colors)
{
    const auto vertex = [](LONG x, LONG y, COLORREF color) {
        return TRIVERTEX{x, y, static_cast<COLOR16>(GetRValue(color) << 8), static_cast<COLOR16>(GetGValue(color) << 8),
                         static_cast<COLOR16>(GetBValue(color) << 8), 0};
    };
    std::array corners{vertex(bar.left, bar.top, colors.top), vertex(bar.right, bar.bottom, colors.bottom)};
    GRADIENT_RECT rect{0, 1};
    GradientFill(dc, corners.data(), static_cast<ULONG>(corners.size()), &rect, 1, GRADIENT_FILL_RECT_V);
}

} // namespace

bool BuildMonitor::Register(HINSTANCE instance)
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

bool BuildMonitor::Create(HWND parent, int id)
{
    return CreateWindowExW(0, kClassName, L"Build Monitor", WS_CHILD | WS_TABSTOP | WS_VSCROLL, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           this) != nullptr;
}

void BuildMonitor::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    Update();
}

void BuildMonitor::ApplyTheme()
{
    Theme::ApplyToControl(hwnd_); // the scroll bar
}

void BuildMonitor::Move(const RECT& area)
{
    MoveWindow(hwnd_, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top),
               TRUE);
}

// --- The build ---

double BuildMonitor::Now() const
{
    return static_cast<double>(GetTickCount64() - start_) / 1000;
}

void BuildMonitor::Start(const std::wstring& target)
{
    start_ = GetTickCount64();
    timeline_.Start(target);
    samples_.clear();
    selected_.clear();
    scroll_ = 0;
    follow_ = true;
    load_.Start();
    SetTimer(hwnd_, kTimer, kInterval, nullptr);
    Update();
}

std::wstring BuildMonitor::Add(const std::wstring& text)
{
    const double now = Now();
    FILETIME clock{};
    GetSystemTimePreciseAsFileTime(&clock);
    const uint64_t ticks = static_cast<uint64_t>(clock.dwHighDateTime) << 32 | clock.dwLowDateTime;
    std::wstring shown;
    const auto state = [this] {
        const BuildTimeline::Project* project = Selected();
        return project ? project->state : BuildTimeline::State::Running;
    };
    const BuildTimeline::State before = state();
    for (size_t begin = 0; begin < text.size();) {
        const size_t end = std::min(text.find(L'\n', begin), text.size());
        if (!timeline_.Add(std::wstring_view(text).substr(begin, end - begin), now, ticks)) {
            shown.append(text, begin, end + 1 - begin);
        }
        begin = end + 1;
    }
    if (state() != before) { // once the output has the lines
        Notify(kSelected);
    }
    Update();
    return shown;
}

void BuildMonitor::End(BuildTimeline::Result result)
{
    if (const BuildTimeline::Project* project = Selected(); project && project->state == BuildTimeline::State::Running) {
        Notify(kSelected);
    }
    timeline_.End(result, Now());
    load_.Stop();
    std::ranges::copy(load_.Take(), std::back_inserter(samples_));
    KillTimer(hwnd_, kTimer);
    Update();
}

// --- Window ---

LRESULT CALLBACK BuildMonitor::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<BuildMonitor*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<BuildMonitor*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT BuildMonitor::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_SIZE:
        Update();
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
    case WM_TIMER:
        std::ranges::copy(load_.Take(), std::back_inserter(samples_));
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_GETDLGCODE: { // Tab and Escape are for the window
        const auto* key  = reinterpret_cast<const MSG*>(lParam);
        const bool enter = key && key->message == WM_KEYDOWN && key->wParam == VK_RETURN;
        return DLGC_WANTARROWS | (enter ? DLGC_WANTMESSAGE : 0);
    }
    case WM_KEYDOWN:
        if (wParam == VK_RETURN) {
            if (!selected_.empty()) {
                Notify(kGo);
            }
        } else {
            MoveSelection(static_cast<UINT>(wParam));
        }
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(hwnd_);
        Select(RowAt(GET_Y_LPARAM(lParam)));
        return 0;
    case WM_LBUTTONDBLCLK:
        if (RowAt(GET_Y_LPARAM(lParam)) >= 0 && !selected_.empty()) { // the first click has selected it
            Notify(kGo);
        }
        return 0;
    case WM_MOUSEWHEEL: {
        UINT lines = 3;
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
        wheel_ += GET_WHEEL_DELTA_WPARAM(wParam) * static_cast<int>(std::min(lines, 20u));
        const int rows = wheel_ / WHEEL_DELTA;
        wheel_ -= rows * WHEEL_DELTA;
        ScrollTo(scroll_ - rows);
        return 0;
    }
    case WM_VSCROLL: {
        SCROLLINFO info{sizeof(info), SIF_ALL, 0, 0, 0, 0, 0};
        GetScrollInfo(hwnd_, SB_VERT, &info);
        const int page = std::max(1, static_cast<int>(info.nPage) - 1);
        switch (LOWORD(wParam)) {
        case SB_LINEUP:
            ScrollTo(scroll_ - 1);
            break;
        case SB_LINEDOWN:
            ScrollTo(scroll_ + 1);
            break;
        case SB_PAGEUP:
            ScrollTo(scroll_ - page);
            break;
        case SB_PAGEDOWN:
            ScrollTo(scroll_ + page);
            break;
        case SB_TOP:
            ScrollTo(0);
            break;
        case SB_BOTTOM:
            ScrollTo(info.nMax);
            break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION:
            ScrollTo(info.nTrackPos);
            break;
        default:
            break;
        }
        return 0;
    }
    case WM_DESTROY:
        KillTimer(hwnd_, kTimer);
        load_.Stop();
        return 0;
    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

/// The scroll bar and the picture, after a change of the projects or of the size.
void BuildMonitor::Update()
{
    const int count = static_cast<int>(timeline_.Projects().size());
    const int rows  = Measure().rows;
    const int last  = std::max(0, count - rows);
    scroll_ = follow_ ? last : std::clamp(scroll_, 0, last);
    const SCROLLINFO info{sizeof(info), SIF_ALL | SIF_DISABLENOSCROLL, 0, std::max(0, count - 1), static_cast<UINT>(rows),
                          scroll_, 0};
    SetScrollInfo(hwnd_, SB_VERT, &info, TRUE);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void BuildMonitor::ScrollTo(int row)
{
    const int last = std::max(0, static_cast<int>(timeline_.Projects().size()) - Measure().rows);
    scroll_ = std::clamp(row, 0, last);
    follow_ = scroll_ == last;
    Update();
}

int BuildMonitor::SelectedRow() const
{
    const auto& projects = timeline_.Projects();
    const auto found = std::ranges::find(projects, selected_, &BuildTimeline::Project::number);
    return found == projects.end() ? -1 : static_cast<int>(found - projects.begin());
}

const BuildTimeline::Project* BuildMonitor::Selected() const
{
    const int row = SelectedRow();
    return row >= 0 ? &timeline_.Projects()[static_cast<size_t>(row)] : nullptr;
}

void BuildMonitor::Notify(int code) const
{
    PostMessageW(GetParent(hwnd_), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(hwnd_), code), reinterpret_cast<LPARAM>(hwnd_));
}

/// -1 if there is no project.
int BuildMonitor::RowAt(int y) const
{
    const Geometry at = Measure();
    const int row     = scroll_ + y / at.row;
    return y >= 0 && y < at.list && row < static_cast<int>(timeline_.Projects().size()) ? row : -1;
}

void BuildMonitor::Select(int row)
{
    const bool before = !selected_.empty();
    selected_ = row >= 0 ? timeline_.Projects()[static_cast<size_t>(row)].number : std::wstring();
    if (before || !selected_.empty()) { // also for the same one, to go to its line again
        Notify(kSelected);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void BuildMonitor::MoveSelection(UINT key)
{
    const int count = static_cast<int>(timeline_.Projects().size());
    const int rows  = Measure().rows;
    const int old   = SelectedRow();
    int row = 0;
    switch (key) {
    case VK_UP:
        row = old < 0 ? count - 1 : old - 1;
        break;
    case VK_DOWN:
        row = old + 1;
        break;
    case VK_PRIOR:
        row = old - rows;
        break;
    case VK_NEXT:
        row = old + rows;
        break;
    case VK_HOME:
        break;
    case VK_END:
        row = count - 1;
        break;
    default:
        return;
    }
    if (count == 0) {
        return;
    }
    row = std::clamp(row, 0, count - 1);
    Select(row);
    if (row < scroll_) {
        ScrollTo(row);
    } else if (row >= scroll_ + rows) {
        ScrollTo(row - rows + 1);
    }
}

// --- Painting ---

BuildMonitor::Geometry BuildMonitor::Measure() const
{
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    const Geometry at = Measure(dc);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    return at;
}

/// The font has to be selected.
BuildMonitor::Geometry BuildMonitor::Measure(HDC dc) const
{
    Geometry at;
    GetClientRect(hwnd_, &at.client);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    at.row  = metrics.tmHeight + Scale(3);
    at.rows = std::max(1, (static_cast<int>(at.client.bottom) - Scale(1)) / at.row - kFixedRows);
    at.list = at.rows * at.row;
    int numbers = 0;
    int names   = 0;
    for (const BuildTimeline::Project& project : timeline_.Projects()) {
        numbers = std::max(numbers, TextWidth(dc, project.number + L">"));
        names   = std::max(names, TextWidth(dc, project.name));
    }
    for (const wchar_t* label : {L"CPU usage (Avg. 100%)", L"HDD usage (Avg. 100%)"}) {
        names = std::max(names, TextWidth(dc, label) - numbers - Scale(kPadding));
    }
    at.number = Scale(kPadding) + numbers;
    at.name   = at.number + Scale(kPadding);
    at.bars   = std::min(at.name + names + Scale(2 * kPadding),
                         MulDiv(static_cast<int>(at.client.right), kMaxNamePercent, 100));
    return at;
}

void BuildMonitor::Paint(HDC dc) const
{
    const Palette& palette = Theme::Colors();
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(dc, TRANSPARENT);
    const Geometry at = Measure(dc);
    FillRect(dc, &at.client, Theme::Brush(palette.window));

    const bool running   = timeline_.Outcome() == BuildTimeline::Result::Running;
    const double elapsed = running ? Now() : timeline_.Duration();
    const double span    = running ? TimeSpan(elapsed) : std::max(elapsed, 0.1);
    const double scale   = std::max(0L, at.client.right - at.bars - Scale(1)) / span;
    const auto line = [&](int y) {
        const RECT rect{0, y, at.client.right, y + 1};
        FillRect(dc, &rect, Theme::Brush(palette.indentGuide));
    };
    const auto& projects = timeline_.Projects();
    const int count = std::min(at.rows, static_cast<int>(projects.size()) - scroll_);
    for (int i = 0; i < count; ++i) {
        PaintProject(dc, at, projects[static_cast<size_t>(scroll_ + i)], i * at.row, scale);
        line((i + 1) * at.row - 1);
    }

    // On a window that is too low, the projects win.
    if (timeline_.Outcome() != BuildTimeline::Result::None) {
        const RECT separator{0, at.list, at.client.right, at.list + Scale(1)};
        FillRect(dc, &separator, Theme::Brush(palette.shadow));
        int top = at.list + Scale(1);
        for (const bool disk : {false, true}) {
            PaintLoad(dc, at, top, disk, scale);
            top += at.row;
            line(top - 1);
        }
        RECT area{Scale(kPadding), top, at.client.right - Scale(kPadding), top + at.row};
        const std::wstring total = DurationText(elapsed);
        Text(dc, total, area, DT_RIGHT, palette.text);
        area.right -= TextWidth(dc, total) + Scale(2 * kPadding);
        Text(dc, timeline_.Summary(elapsed), area, DT_LEFT, palette.text);
    } else {
        RECT area{Scale(kPadding), 0, at.client.right - Scale(kPadding), at.row};
        Text(dc, L"Shows which projects a build runs in parallel", area, DT_LEFT, palette.grayText);
    }
    SelectObject(dc, previous);
}

void BuildMonitor::PaintProject(HDC dc, const Geometry& at, const BuildTimeline::Project& project, int top,
                                double scale) const
{
    const Palette& palette = Theme::Colors();
    COLORREF color = NameColor(project.state);
    if (project.number == selected_) {
        const RECT name{0, top, at.bars, top + at.row - 1};
        const bool focus = GetFocus() == hwnd_;
        FillRect(dc, &name, Theme::Brush(focus ? palette.selection : palette.inactiveSelection));
        if (focus && (Theme::IsHighContrast() || !Theme::IsDark())) { // there the selection is a strong blue
            color = GetSysColor(COLOR_HIGHLIGHTTEXT);
        }
    }
    Text(dc, project.number + L">", {0, top, at.number, top + at.row}, DT_RIGHT, color);
    Text(dc, project.name, {at.name, top, at.bars - Scale(kPadding), top + at.row}, DT_LEFT, color);

    const double end = project.state == BuildTimeline::State::Running ? Now() : project.end;
    RECT bar{at.bars + static_cast<LONG>(project.start * scale), top, 0, top + at.row - 1};
    bar.right = std::min(std::max(at.bars + static_cast<LONG>(end * scale), bar.left + Scale(2)), at.client.right);
    bar.left  = std::min(bar.left, bar.right - Scale(2));
    const bool contrast = Theme::IsHighContrast();
    if (contrast) {
        FillRect(dc, &bar, Theme::Brush(palette.selection));
    } else {
        FillBar(dc, bar, project.state == BuildTimeline::State::Running     ? kRunning
                         : project.state == BuildTimeline::State::Succeeded ? kSucceeded
                         : project.state == BuildTimeline::State::Failed    ? kFailed
                                                                            : kStopped);
    }
    // In the bar, or beside it if that is too short.
    const std::wstring duration = DurationText(end - project.start);
    const int width = TextWidth(dc, duration) + Scale(4);
    if (bar.right - bar.left >= width) {
        Text(dc, duration, {bar.left, top, bar.right - Scale(2), top + at.row}, DT_RIGHT,
             contrast ? GetSysColor(COLOR_HIGHLIGHTTEXT) : kBarText);
    } else if (bar.right + width <= at.client.right) {
        Text(dc, duration, {bar.right + Scale(3), top, at.client.right, top + at.row}, DT_LEFT, palette.text);
    } else {
        Text(dc, duration, {at.bars, top, bar.left - Scale(3), top + at.row}, DT_RIGHT, palette.text);
    }
}

void BuildMonitor::PaintLoad(HDC dc, const Geometry& at, int top, bool disk, double scale) const
{
    const Palette& palette = Theme::Colors();
    double sum = 0;
    int count  = 0;
    std::vector<POINT> points;
    const int bottom = top + at.row - 1;
    for (const LoadMeter::Sample& sample : samples_) {
        const std::optional<double> percent = disk ? sample.disk : std::optional(sample.cpu);
        if (!percent) {
            continue;
        }
        sum += *percent;
        ++count;
        const LONG x = std::min(at.bars + static_cast<LONG>(sample.time * scale), at.client.right - 1);
        const LONG y = bottom - 1 - static_cast<LONG>(std::lround(*percent / 100 * (at.row - 3)));
        if (points.empty()) { // the first one stands for the time before it
            points.push_back({at.bars, y});
        }
        points.push_back({x, y});
    }
    const std::wstring name = disk ? L"HDD usage" : L"CPU usage";
    Text(dc, count > 0 ? std::format(L"{} (Avg. {:.0f}%)", name, sum / count) : name,
         {Scale(kPadding), top, at.bars, top + at.row}, DT_LEFT, palette.text);
    if (points.empty()) {
        return;
    }
    const Colors& colors  = Theme::IsDark() ? kDark : kLight;
    const bool contrast   = Theme::IsHighContrast();
    const COLORREF stroke = contrast ? palette.text : disk ? colors.diskLine : colors.cpuLine;
    if (!contrast) {
        std::vector<POINT> area = points;
        area.push_back({points.back().x, bottom});
        area.push_back({points.front().x, bottom});
        const HGDIOBJ pen   = SelectObject(dc, GetStockObject(NULL_PEN));
        const HGDIOBJ brush = SelectObject(dc, Theme::Brush(disk ? colors.diskArea : colors.cpuArea));
        Polygon(dc, area.data(), static_cast<int>(area.size()));
        SelectObject(dc, brush);
        SelectObject(dc, pen);
    }
    const HPEN pen     = CreatePen(PS_SOLID, Scale(1), stroke);
    const HGDIOBJ old  = SelectObject(dc, pen);
    Polyline(dc, points.data(), static_cast<int>(points.size()));
    SelectObject(dc, old);
    DeleteObject(pen);
}
