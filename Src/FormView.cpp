#include "FormView.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <climits>
#include <cstdlib>
#include <map>
#include <tuple>
#include <utility>
#include <vector>

#include "FormEdit.h"
#include "Project.h"
#include "Theme.h"
#include "VclPalette.h"
#include "Xml.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorFormView";
constexpr int kMargin = 16; // at 96 DPI, around the form
constexpr int kHandle = 7;  // at 96 DPI
constexpr int kGrid   = 8;  // in the pixels of the form, as in C++Builder
constexpr int kZooms[]{25, 33, 50, 67, 75, 80, 90, 100, 110, 125, 150, 175, 200, 250, 300, 400};

int Snap(int value)
{
    return static_cast<int>(std::floor(value / static_cast<double>(kGrid) + 0.5)) * kGrid;
}

bool Down(int key)
{
    return GetKeyState(key) < 0;
}

} // namespace

bool FormView::Register(HINSTANCE instance)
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

bool FormView::Create(HWND parent, int id, Owner& owner)
{
    owner_ = &owner;
    return CreateWindowExW(0, kClassName, nullptr, WS_CHILD | WS_TABSTOP | WS_HSCROLL | WS_VSCROLL, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           this) != nullptr;
}

LRESULT CALLBACK FormView::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<FormView*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<FormView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT FormView::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    switch (msg) {
    case WM_SIZE:
        UpdateScrollBars();
        Redraw();
        return 0;
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd_, &ps);
        Paint(dc);
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_GETDLGCODE: { // IsDialogMessageW would take Escape and Enter
        const auto* message = reinterpret_cast<const MSG*>(lParam);
        const bool wanted = message && (message->wParam == VK_ESCAPE || message->wParam == VK_RETURN);
        return DLGC_WANTARROWS | DLGC_WANTCHARS | (wanted ? DLGC_WANTMESSAGE : 0);
    }
    case WM_SETFOCUS:
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_KILLFOCUS:
        Finish(nudging_);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_KEYDOWN:
        if (OnKey(wParam)) {
            return 0;
        }
        break;
    case WM_KEYUP:
        if (nudging_ && (wParam == VK_CONTROL || wParam == VK_SHIFT ||
                         !(Down(VK_LEFT) || Down(VK_RIGHT) || Down(VK_UP) || Down(VK_DOWN)))) {
            Finish(true);
        }
        break;
    case WM_LBUTTONDOWN:
        SetFocus(hwnd_);
        OnButtonDown(point);
        return 0;
    case WM_LBUTTONDBLCLK:
        if (model_ && !tool_ && !Down(VK_SHIFT) && !Down(VK_CONTROL)) {
            Finish(false);
            const form::ActionBox* item = layout_.ActionAt(ToForm(point));
            owner_->OnViewOpen(item && item->item.action ? *item->item.action : *layout_.At(ToForm(point)));
        } else {
            OnButtonDown(point);
        }
        return 0;
    case WM_RBUTTONDOWN:
        SetFocus(hwnd_);
        if (model_) {
            if (const form::ActionBox* action = layout_.ActionAt(ToForm(point))) {
                const form::ActionItem item = action->item;
                owner_->OnViewSelectItem(item);
            } else if (const form::Component* component = layout_.At(ToForm(point)); !IsSelected(*component)) {
                owner_->OnViewSelect({component});
            }
        }
        return 0;
    case WM_CONTEXTMENU: {
        POINT at = point;
        if (at.x == -1 && at.y == -1) { // opened with the keyboard
            const std::optional<RECT> rect = RectOf(First());
            at = rect ? POINT{rect->left, rect->bottom} : POINT{};
            ClientToScreen(hwnd_, &at);
        }
        if (model_) {
            owner_->OnViewMenu(at);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (dragging_ || container_) {
            OnMouseMove(point);
        } else if (tool_) {
            MoveTool(point);
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&track);
        }
        return 0;
    case WM_MOUSELEAVE:
        if (!dragging_ && !container_) {
            DropGuidelines();
        }
        return 0;
    case WM_LBUTTONUP:
        OnButtonUp();
        return 0;
    case WM_CAPTURECHANGED:
        if (dragging_ || container_) {
            Finish(false);
        }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT && tool_) {
            SetCursor(LoadCursorW(nullptr, IDC_CROSS));
            return TRUE;
        }
        if (LOWORD(lParam) == HTCLIENT && !dragging_) {
            POINT cursor{};
            GetCursorPos(&cursor);
            ScreenToClient(hwnd_, &cursor);
            const int edges = HandleAt(cursor);
            const wchar_t* name = edges == (kLeft | kTop) || edges == (kRight | kBottom)   ? IDC_SIZENWSE
                                  : edges == (kRight | kTop) || edges == (kLeft | kBottom) ? IDC_SIZENESW
                                  : edges & (kLeft | kRight)                               ? IDC_SIZEWE
                                  : edges & (kTop | kBottom)                               ? IDC_SIZENS
                                                                                           : IDC_ARROW;
            SetCursor(LoadCursorW(nullptr, name));
            return TRUE;
        }
        break;
    case WM_HSCROLL:
        Scroll(SB_HORZ, LOWORD(wParam));
        return 0;
    case WM_VSCROLL:
        Scroll(SB_VERT, LOWORD(wParam));
        return 0;
    case WM_MOUSEHWHEEL:
        ScrollTo(scroll_.x + MulDiv(GET_WHEEL_DELTA_WPARAM(wParam), Scale(60), WHEEL_DELTA), scroll_.y);
        return 0;
    case WM_MOUSEWHEEL: {
        const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        if (!(GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL)) {
            const int way = MulDiv(-delta, Scale(60), WHEEL_DELTA);
            const bool across = GET_KEYSTATE_WPARAM(wParam) & MK_SHIFT;
            ScrollTo(scroll_.x + (across ? way : 0), scroll_.y + (across ? 0 : way));
            return 0;
        }
        wheel_ += delta;
        for (; std::abs(wheel_) >= WHEEL_DELTA; wheel_ -= wheel_ > 0 ? WHEEL_DELTA : -WHEEL_DELTA) {
            const auto larger = std::ranges::upper_bound(kZooms, zoom_);
            const auto same   = std::ranges::lower_bound(kZooms, zoom_);
            if (wheel_ > 0 && larger != std::end(kZooms)) {
                SetZoom(*larger);
            } else if (wheel_ < 0 && same != std::begin(kZooms)) {
                SetZoom(*std::prev(same));
            }
        }
        return 0;
    }
    case WM_NCDESTROY:
        if (picture_) {
            DeleteObject(std::exchange(picture_, nullptr));
        }
        break;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

bool FormView::OnKey(WPARAM key)
{
    const bool control = Down(VK_CONTROL);
    const bool shift   = Down(VK_SHIFT);
    if (control && (key == VK_ADD || key == VK_OEM_PLUS || key == VK_SUBTRACT || key == VK_OEM_MINUS)) {
        const bool in = key == VK_ADD || key == VK_OEM_PLUS;
        const auto larger = std::ranges::upper_bound(kZooms, zoom_);
        const auto same   = std::ranges::lower_bound(kZooms, zoom_);
        SetZoom(in ? (larger != std::end(kZooms) ? *larger : zoom_) : same != std::begin(kZooms) ? *std::prev(same) : zoom_);
        return true;
    }
    if (control && (key == '0' || key == VK_NUMPAD0)) {
        SetZoom(100);
        return true;
    }
    if (!model_) {
        return false;
    }
    if (key == VK_ESCAPE && tool_ && !container_) {
        owner_->OnViewToolCancelled();
        return true;
    }
    if (key == VK_ESCAPE) {
        if (dragging_ || nudging_ || container_) {
            Finish(false);
        } else if (const form::ActionBox* action = Marked()) {
            owner_->OnViewSelect({action->bar});
        } else if (First() && First()->parent) {
            owner_->OnViewSelect({First()->parent});
        }
        return true;
    }
    if (key == VK_RETURN || key == VK_F11) {
        owner_->OnViewEnter();
        return true;
    }
    if (!dragging_ && !container_) {
        const std::optional<Command> command = key == VK_DELETE && !control && !shift ? std::optional(Command::Delete)
                                               : key == VK_F2                         ? Command::Rename
                                               : !control || shift                    ? std::optional<Command>()
                                               : key == 'X'                           ? Command::Cut
                                               : key == 'C'                           ? Command::Copy
                                               : key == 'V'                           ? Command::Paste
                                               : key == 'H'                           ? Command::ToggleIcons
                                                                                      : std::optional<Command>();
        if (command) {
            Finish(nudging_);
            owner_->OnViewCommand(*command);
            return true;
        }
    }
    if (control && key == 'A') {
        SelectAll();
        return true;
    }
    const int dx = key == VK_LEFT ? -1 : key == VK_RIGHT ? 1 : 0;
    const int dy = key == VK_UP ? -1 : key == VK_DOWN ? 1 : 0;
    if ((dx == 0 && dy == 0) || dragging_ || container_) {
        return false;
    }
    if (control || shift) { // as in C++Builder
        Nudge(dx, dy, !control, control && shift ? kGrid : 1);
    } else {
        SelectNeighbor(dx, dy);
    }
    return true;
}

// --- Content ---

void FormView::Show(const form::Model& model, bool same)
{
    dragging_  = 0;
    nudging_   = false;
    clicked_   = nullptr;
    container_ = nullptr;
    places_.clear();
    DropGuidelines();
    model_   = &model;
    manager_ = nullptr;
    marked_.clear();
    selected_.clear();
    problem_.clear();
    if (!same) {
        pages_.clear();
        anchorings_.clear();
        scroll_ = {};
    }
    painter_.Reset();
    Rebuild();
}

void FormView::ShowProblem(const std::wstring& problem)
{
    Clear();
    problem_ = problem;
}

void FormView::Clear()
{
    dragging_  = 0;
    nudging_   = false;
    clicked_   = nullptr;
    container_ = nullptr;
    places_.clear();
    DropGuidelines();
    model_   = nullptr;
    manager_ = nullptr;
    marked_.clear();
    selected_.clear();
    layout_ = {};
    problem_.clear();
    painter_.Reset();
    UpdateScrollBars();
    Redraw();
}

void FormView::Rebuild()
{
    if (!model_) {
        return;
    }
    const long long pixels = model_->root->Integer(L"PixelsPerInch", USER_DEFAULT_SCREEN_DPI);
    painter_.SetScale(static_cast<double>(dpi_) / static_cast<double>(std::clamp(pixels, 48LL, 960LL)) * zoom_ / 100);
    // Always from where it began, so that nothing drifts while the mouse goes to and fro.
    form::Layout::Moved moved{{}, &base_, &anchorings_};
    for (const Place& place : places_) {
        if (!EqualRect(&place.from, &place.to)) {
            moved.places.emplace(place.component, place.to);
        }
    }
    layout_ = form::Layout(*model_, pages_, Measuring(), moved.places.empty() ? form::Layout::Moved() : moved);
    if (!icons_) {
        layout_.DropIcons();
    }
    UpdateScrollBars();
    Redraw();
}

form::Layout::Measure FormView::Measuring()
{
    return [this](const form::Component& component, const std::wstring& text) { return painter_.Measure(component, text); };
}

form::Placing FormView::Arrange(const std::vector<Place>& places)
{
    form::Placing placing = form::Arrange(*model_, pages_, Measuring(), anchorings_, places);
    anchorings_ = placing.anchorings;
    return placing;
}

void FormView::Select(const form::Components& components)
{
    if (components == selected_) {
        return;
    }
    Finish(false); // what was moved is applied before the model of the component exists
    const form::Component* before = First();
    selected_ = components;
    if (TurnTo(First())) {
        Rebuild();
    }
    if (First() && First() != before) {
        Reveal(*First());
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

bool FormView::TurnTo(const form::Component* component)
{
    bool turned = false;
    for (const form::Component* page = component; page && page->parent; page = page->parent) {
        if (form::IsPage(*page) && layout_.ActivePage(*page->parent) != page) {
            pages_[form::Model::PathOf(*page->parent)] = page->name;
            turned = true;
        }
    }
    return turned;
}

const form::ActionBox* FormView::Marked() const
{
    return manager_ && model_ ? layout_.FindAction(*manager_, marked_) : nullptr;
}

bool FormView::MarkItem(const form::Component* manager, const std::vector<std::pair<std::wstring, size_t>>& path)
{
    const bool same = manager == manager_ && path == marked_;
    manager_ = path.empty() ? nullptr : manager;
    marked_  = path;
    if (manager_ && model_ && !Marked()) { // perhaps on a page behind
        const form::Component* bar = nullptr;
        form::ForEach(*model_->root, [&](const form::Component& component) {
            if (!bar && form::IsActionBar(component)) {
                const auto items = form::ItemsOf(component);
                bar = std::ranges::any_of(items, [&](const form::ActionItem& item) {
                    return item.manager == manager_ && item.path == marked_;
                }) ? &component : nullptr;
            }
        });
        if (TurnTo(bar)) {
            Rebuild();
        }
    }
    const form::ActionBox* marked = Marked();
    if (marked && !same) {
        RECT rect = painter_.Scaled(marked->bounds);
        const POINT origin = Origin();
        OffsetRect(&rect, origin.x, origin.y);
        Reveal(rect);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
    return marked != nullptr;
}

bool FormView::IsSelected(const form::Component& component) const
{
    return std::ranges::find(selected_, &component) != selected_.end();
}

std::optional<RECT> FormView::BoundsOf(const form::Component& component) const
{
    const form::Box* box = model_ ? layout_.Find(&component) : nullptr;
    if (!box) {
        return std::nullopt;
    }
    if (!component.parent) {
        return RECT{0, 0, layout_.Client().cx, layout_.Client().cy};
    }
    return layout_.InParent(component);
}

std::optional<form::Placed> FormView::PlacedOf(const form::Component& component) const
{
    const std::optional<RECT> bounds = BoundsOf(component);
    if (!bounds) {
        return std::nullopt;
    }
    const int edges = Edges(component);
    return form::Placed{&component, *bounds, (edges & kMove) != 0, (edges & (kLeft | kRight)) != 0,
                        (edges & (kTop | kBottom)) != 0};
}

std::optional<RECT> FormView::ClientOf(const form::Component& component) const
{
    const form::Box* box = model_ ? layout_.Find(&component) : nullptr;
    return box ? std::optional(box->client) : std::nullopt;
}

void FormView::SetTool(const std::wstring& className)
{
    tool_      = editable_ && model_;
    toolClass_ = className;
    SetCursor(LoadCursorW(nullptr, tool_ ? IDC_CROSS : IDC_ARROW));
}

void FormView::ClearTool()
{
    tool_ = false;
    if (!dragging_) {
        DropGuidelines();
    }
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
}

void FormView::SetAids(bool grid, bool guidelines)
{
    painter_.SetGrid(grid ? kGrid : 0);
    showGuidelines_ = guidelines;
    DropGuidelines();
    Redraw();
}

void FormView::SetLocked(bool locked)
{
    if (locked_ != locked) {
        Finish(false);
        locked_ = locked;
        Redraw();
    }
}

void FormView::ShowIcons(bool show)
{
    if (icons_ != show) {
        Finish(false);
        icons_ = show;
        Rebuild();
    }
}

// --- Size and place of the view ---

void FormView::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    Rebuild();
}

void FormView::ApplyTheme()
{
    Theme::ApplyToControl(hwnd_);
    Redraw();
}

void FormView::Move(const RECT& area)
{
    MoveWindow(hwnd_, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top),
               TRUE);
}

void FormView::SetZoom(int percent)
{
    percent = std::clamp(percent, kMinZoom, kMaxZoom);
    if (percent == zoom_) {
        return;
    }
    // What is in the middle stays there.
    RECT client{};
    GetClientRect(hwnd_, &client);
    const POINT middle{client.right / 2, client.bottom / 2};
    const POINT place = model_ ? ToForm(middle) : POINT{};
    zoom_ = percent;
    Rebuild();
    if (model_) {
        const POINT origin = Origin();
        ScrollTo(scroll_.x + origin.x + painter_.Scaled(place.x) - middle.x,
                 scroll_.y + origin.y + painter_.Scaled(place.y) - middle.y);
    }
    owner_->OnViewStatus();
}

SIZE FormView::ContentSize() const
{
    if (!model_) {
        return {};
    }
    const RECT frame = painter_.FrameSize(*model_, layout_);
    return {painter_.Scaled(layout_.Client().cx) + frame.left + frame.right + 2 * Scale(kMargin),
            painter_.Scaled(layout_.Client().cy) + frame.top + frame.bottom + 2 * Scale(kMargin)};
}

POINT FormView::Origin() const
{
    const RECT frame = model_ ? painter_.FrameSize(*model_, layout_) : RECT{};
    return {Scale(kMargin) + frame.left - scroll_.x, Scale(kMargin) + frame.top - scroll_.y};
}

POINT FormView::ToForm(POINT point) const
{
    const POINT origin = Origin();
    return {static_cast<LONG>(std::floor((point.x - origin.x) / painter_.Scale())),
            static_cast<LONG>(std::floor((point.y - origin.y) / painter_.Scale()))};
}

void FormView::UpdateScrollBars()
{
    const SIZE content = ContentSize();
    // One bar takes room from the other direction, so twice.
    for (int i = 0; i < 2; ++i) {
        RECT client{};
        GetClientRect(hwnd_, &client);
        for (const auto& [bar, size, page, place] : {std::tuple{SB_HORZ, content.cx, client.right, &scroll_.x},
                                                     {SB_VERT, content.cy, client.bottom, &scroll_.y}}) {
            *place = std::clamp(*place, 0L, std::max(0L, size - page));
            SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS};
            info.nMax  = std::max(0L, size - 1);
            info.nPage = static_cast<UINT>(std::max(0L, page));
            info.nPos  = *place;
            SetScrollInfo(hwnd_, bar, &info, TRUE);
        }
    }
}

void FormView::Scroll(int bar, int request)
{
    SCROLLINFO info{sizeof(info), SIF_ALL};
    GetScrollInfo(hwnd_, bar, &info);
    int place = info.nPos;
    switch (request) {
    case SB_LINEUP: place -= Scale(20); break;
    case SB_LINEDOWN: place += Scale(20); break;
    case SB_PAGEUP: place -= static_cast<int>(info.nPage); break;
    case SB_PAGEDOWN: place += static_cast<int>(info.nPage); break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: place = info.nTrackPos; break;
    case SB_TOP: place = 0; break;
    case SB_BOTTOM: place = info.nMax; break;
    default: return;
    }
    ScrollTo(bar == SB_HORZ ? place : scroll_.x, bar == SB_VERT ? place : scroll_.y);
}

void FormView::ScrollTo(int x, int y)
{
    const POINT before = scroll_;
    scroll_ = {x, y};
    UpdateScrollBars(); // limits it
    if (scroll_.x != before.x || scroll_.y != before.y) {
        Redraw();
    }
}

void FormView::Reveal(const form::Component& component)
{
    if (!component.parent) {
        return;
    }
    const std::optional<RECT> rect = RectOf(&component);
    if (rect) {
        Reveal(*rect);
    }
}

void FormView::Reveal(const RECT& rect)
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const auto way = [this](int from, int to, int size) { // the start, if not all of it has room
        const int space = Scale(kMargin);
        if (to + space > size && to - from + 2 * space <= size) {
            return to + space - size;
        }
        return from < space || from + space > size ? from - space : 0;
    };
    ScrollTo(scroll_.x + way(rect.left, rect.right, client.right),
             scroll_.y + way(rect.top, rect.bottom, client.bottom));
}

// --- Drawing ---

void FormView::Redraw()
{
    stale_ = true;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void FormView::Paint(HDC dc)
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    if (IsRectEmpty(&client)) {
        return;
    }
    if (!picture_ || pictureSize_.cx != client.right || pictureSize_.cy != client.bottom) {
        if (picture_) {
            DeleteObject(picture_);
        }
        picture_     = CreateCompatibleBitmap(dc, client.right, client.bottom);
        pictureSize_ = {client.right, client.bottom};
        stale_       = true;
    }
    const HDC memory = CreateCompatibleDC(dc);
    const HGDIOBJ previous = SelectObject(memory, picture_);
    const Palette& colors = Theme::Colors();
    if (std::exchange(stale_, false)) {
        FillRect(memory, &client, Theme::Brush(problem_.empty() ? colors.face : colors.window));
        if (model_) {
            const POINT origin = Origin();
            const int state = SaveDC(memory);
            SetViewportOrgEx(memory, origin.x, origin.y, nullptr);
            painter_.PaintFrame(memory, *model_, layout_);
            const SIZE size = layout_.Client();
            IntersectClipRect(memory, 0, 0, painter_.Scaled(size.cx), painter_.Scaled(size.cy));
            painter_.Paint(memory, *model_, layout_);
            RestoreDC(memory, state);
            GdiFlush();
        } else if (!problem_.empty()) {
            const HGDIOBJ font = SelectObject(memory, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
            SetBkMode(memory, TRANSPARENT);
            SetTextColor(memory, colors.text);
            RECT area = client;
            InflateRect(&area, -Scale(kMargin), -Scale(kMargin));
            DrawTextW(memory, problem_.c_str(), -1, &area, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
            SelectObject(memory, font);
        }
    }
    // The handles come on a copy.
    const HDC buffer = CreateCompatibleDC(dc);
    const HBITMAP copy = CreateCompatibleBitmap(dc, client.right, client.bottom);
    const HGDIOBJ before = SelectObject(buffer, copy);
    BitBlt(buffer, 0, 0, client.right, client.bottom, memory, 0, 0, SRCCOPY);
    PaintHandles(buffer);
    BitBlt(dc, 0, 0, client.right, client.bottom, buffer, 0, 0, SRCCOPY);
    SelectObject(buffer, before);
    DeleteObject(copy);
    DeleteDC(buffer);
    SelectObject(memory, previous);
    DeleteDC(memory);
}

std::optional<RECT> FormView::RectOf(const form::Component* component) const
{
    const form::Box* box = model_ && component ? layout_.Find(component) : nullptr;
    if (!box) {
        return std::nullopt;
    }
    RECT rect = painter_.Scaled(box->bounds);
    const POINT origin = Origin();
    OffsetRect(&rect, origin.x, origin.y);
    if (!component->parent) { // around the title as well
        const RECT frame = painter_.FrameSize(*model_, layout_);
        rect = {rect.left - frame.left, rect.top - frame.top, rect.right + frame.right, rect.bottom + frame.bottom};
    }
    return rect;
}

RECT FormView::HandleRect(const RECT& rect, int edges) const
{
    const int size = Scale(kHandle);
    const int x = edges & kLeft ? rect.left : edges & kRight ? rect.right : (rect.left + rect.right) / 2;
    const int y = edges & kTop ? rect.top : edges & kBottom ? rect.bottom : (rect.top + rect.bottom) / 2;
    return {x - size / 2, y - size / 2, x - size / 2 + size, y - size / 2 + size};
}

constexpr int kAllHandles[]{1 | 2, 2, 2 | 4, 4, 4 | 8, 8, 8 | 1, 1}; // clockwise from the left top

void FormView::PaintHandles(HDC dc)
{
    const COLORREF gray = RGB(0x70, 0x70, 0x70);
    // The first one last, over the others.
    for (size_t i = selected_.size(); i-- > 0;) {
        const std::optional<RECT> rect = RectOf(selected_[i]);
        if (!rect) {
            continue;
        }
        const COLORREF color = GetFocus() == hwnd_ && i == 0 ? RGB(0x00, 0x67, 0xC0) : gray;
        RECT frame = *rect;
        InflateRect(&frame, 1, 1);
        FrameRect(dc, &frame, Theme::Brush(color));
        if (layout_.Find(selected_[i])->icon) {
            InflateRect(&frame, 1, 1);
            FrameRect(dc, &frame, Theme::Brush(color));
            continue;
        }
        const int possible = selected_.size() == 1 ? Possible(*selected_[i]) : 0; // several only move
        for (const int edges : kAllHandles) {
            RECT handle = HandleRect(*rect, edges);
            const bool active = (possible & edges) == edges;
            FillRect(dc, &handle, Theme::Brush(active ? RGB(0xFF, 0xFF, 0xFF) : RGB(0xC8, 0xC8, 0xC8)));
            FrameRect(dc, &handle, Theme::Brush(active || (i == 0 && selected_.size() > 1) ? color : RGB(0x90, 0x90, 0x90)));
        }
    }
    if (const form::ActionBox* action = Marked()) {
        RECT frame = painter_.Scaled(action->bounds);
        const POINT origin = Origin();
        OffsetRect(&frame, origin.x, origin.y);
        for (int i = 0; i < 2; ++i) {
            FrameRect(dc, &frame, Theme::Brush(RGB(0x00, 0x67, 0xC0)));
            InflateRect(&frame, -1, -1);
        }
    }
    PaintGuidelines(dc);
    if (container_ && started_ && tool_) {
        RECT frame = painter_.Scaled(toolPlace_);
        const POINT origin = Origin();
        OffsetRect(&frame, origin.x, origin.y);
        FrameRect(dc, &frame, Theme::Brush(RGB(0x00, 0x67, 0xC0)));
    } else if (container_ && started_) {
        const RECT frame{std::min(start_.x, corner_.x), std::min(start_.y, corner_.y), std::max(start_.x, corner_.x) + 1,
                         std::max(start_.y, corner_.y) + 1};
        FrameRect(dc, &frame, Theme::Brush(RGB(0x00, 0x67, 0xC0)));
    }
}

void FormView::PaintGuidelines(HDC dc)
{
    if (lines_.empty()) {
        return;
    }
    const COLORREF back = form::ColorOf(*model_->root);
    const bool dark     = GetRValue(back) * 299 + GetGValue(back) * 587 + GetBValue(back) * 114 < 128000;
    const POINT origin  = Origin();
    const int width     = Scale(1);
    for (const form::Guideline& line : lines_) { // in the colors of C++Builder, but lighter on a dark form
        using Kind = form::Guideline::Kind;
        const COLORREF color = line.kind == Kind::Edge       ? (dark ? RGB(0x40, 0xA8, 0xFF) : RGB(0x00, 0x78, 0xD7))
                               : line.kind == Kind::Baseline ? RGB(0xFF, 0x00, 0xFF)
                               : line.kind == Kind::Margin   ? RGB(0xFF, 0x8C, 0x00)
                                                             : (dark ? RGB(0xFF, 0x70, 0x50) : RGB(0x7E, 0x17, 0x01));
        const int at   = painter_.Scaled(static_cast<int>(line.at)) - (line.end ? width : 0);
        const int from = painter_.Scaled(static_cast<int>(line.from));
        const int to   = painter_.Scaled(static_cast<int>(line.to));
        RECT rect = line.vertical ? RECT{at, from, at + width, to} : RECT{from, at, to, at + width};
        OffsetRect(&rect, origin.x, origin.y);
        FillRect(dc, &rect, Theme::Brush(color));
    }
}

// --- Changing place and size ---

int FormView::Edges(const form::Component& component) const
{
    const form::Box* box = layout_.Find(&component);
    if (!editable_ || !box) {
        return 0;
    }
    if (!component.parent) {
        return kRight | kBottom;
    }
    if (box->icon) {
        return kMove;
    }
    const form::Component& parent = *component.parent;
    // A ribbon places its parts itself, and a group the controls that its items name.
    if (form::IsPage(component) || component.Is(L"TCustomRibbonGroup") || parent.Is(L"TCustomRibbon") ||
        std::ranges::any_of(layout_.Actions(), [&component](const form::ActionBox& action) {
            return action.item.control == &component;
        })) {
        return 0;
    }
    if (component.Is(L"TCustomRibbon")) {
        return 0; // its height comes from its style
    }
    if (parent.Is(L"TToolBar") || parent.Is(L"TCustomFlowPanel") || parent.Is(L"TCustomGridPanel") ||
        parent.Is(L"TCoolBar") || parent.Is(L"TCustomCategoryPanelGroup")) { // which places its controls itself
        return component.Is(L"TToolButton") ? 0 : kRight | (parent.Is(L"TToolBar") ? 0 : kBottom);
    }
    const std::wstring align = form::AlignOf(component);
    int edges = EqualNoCase(align, L"alTop")      ? kBottom
                : EqualNoCase(align, L"alBottom") ? kTop
                : EqualNoCase(align, L"alLeft")   ? kRight
                : EqualNoCase(align, L"alRight")  ? kLeft
                : EqualNoCase(align, L"alClient") ? 0
                                                  : kLeft | kTop | kRight | kBottom | kMove;
    if (component.Is(L"TCustomLabel") && component.Boolean(L"AutoSize", true)) { // its text gives the size
        edges &= kMove;
    }
    return edges;
}

int FormView::HandleAt(POINT point) const
{
    const std::optional<RECT> rect = selected_.size() == 1 ? RectOf(First()) : std::nullopt;
    if (!rect || layout_.Find(First())->icon) {
        return 0;
    }
    const int possible = Possible(*First());
    for (const int edges : {1 | 2, 2 | 4, 4 | 8, 8 | 1, 2, 4, 8, 1}) { // the corners first
        RECT handle = HandleRect(*rect, edges);
        InflateRect(&handle, Scale(1), Scale(1));
        if ((possible & edges) == edges && PtInRect(&handle, point)) {
            return edges;
        }
    }
    return 0;
}

void FormView::OnButtonDown(POINT point)
{
    if (!model_) {
        return;
    }
    Finish(nudging_);
    started_ = false;
    start_   = point;
    corner_  = point;
    if (tool_) {
        container_ = layout_.At(ToForm(point));
        MoveTool(point);
        SetCapture(hwnd_);
        return;
    }
    if (const int edges = HandleAt(point)) {
        Start(edges);
        SetCapture(hwnd_);
        return;
    }
    const POINT at = ToForm(point);
    const form::Component* component = layout_.At(at);
    if (form::HasPages(*component)) {
        for (const auto& [page, tab] : layout_.Tabs(*component)) {
            if (page && PtInRect(&tab, at) && layout_.ActivePage(*component) != page) {
                pages_[form::Model::PathOf(*component)] = page->name;
                Rebuild();
                break;
            }
        }
    }
    if (const form::ActionBox* action = layout_.ActionAt(at); action && !Down(VK_CONTROL)) {
        const form::ActionItem item = action->item; // the view may change while the owner selects it
        owner_->OnViewSelectItem(item);
        return;
    }
    if (Down(VK_CONTROL) || !component->parent || !(Possible(*component) & kMove)) { // a frame, unless it is only a click
        if (!Down(VK_SHIFT)) {
            owner_->OnViewSelect({component});
        } else if (component->parent) {
            Toggle(*component);
        }
        container_ = component;
        SetCapture(hwnd_);
        return;
    }
    if (Down(VK_SHIFT)) {
        Toggle(*component);
        return;
    }
    if (!IsSelected(*component)) {
        owner_->OnViewSelect({component});
    } else if (selected_.size() > 1) {
        clicked_ = component;
    }
    if (IsSelected(*component)) {
        Start(kMove);
        SetCapture(hwnd_);
    }
}

/// Adds a component to the selection or takes it out. The form itself is never one of several.
void FormView::Toggle(const form::Component& component)
{
    form::Components components = selected_;
    std::erase_if(components, [](const form::Component* other) { return !other->parent; });
    if (std::erase(components, &component) == 0) {
        components.push_back(&component);
    }
    if (components.empty()) {
        components.push_back(component.parent);
    }
    owner_->OnViewSelect(components);
}

void FormView::Start(int edges)
{
    places_.clear();
    for (const form::Component* component : form::Outermost(*model_, selected_)) {
        const std::optional<RECT> bounds = BoundsOf(*component);
        const int possible = bounds ? Possible(*component) : 0;
        if (edges == kMove ? possible & kMove : possible & ~kMove) {
            places_.push_back({component, *bounds, *bounds});
        }
    }
    base_     = layout_;
    dragging_ = nudging_ ? 0 : edges;
    if (dragging_ && !places_.empty()) {
        const form::Component& component = *Lead().component;
        PrepareGuidelines(&component, *(component.parent ? component.parent : &component));
    }
}

const FormView::Place& FormView::Lead() const
{
    const auto lead = std::ranges::find(places_, clicked_ ? clicked_ : First(), &Place::component);
    return lead != places_.end() ? *lead : places_.front();
}

void FormView::PrepareGuidelines(const form::Component* component, const form::Component& parent)
{
    guidelines_.reset();
    const form::Box* const box = component ? layout_.Find(component) : nullptr;
    if (!showGuidelines_ || (component && (!component->parent || !box || box->icon))) { // not for an icon or the form
        return;
    }
    form::Components moved;
    for (const Place& place : places_) {
        moved.push_back(place.component);
    }
    guidelines_.emplace(layout_, parent, moved, component, [](const form::Component& other) {
        const TEXTMETRICW metrics = form::MetricsOf(form::FontOf(other));
        return form::Guidelines::FontSize{metrics.tmHeight, metrics.tmAscent};
    });
}

void FormView::ShowGuidelines(const RECT& box, int edges)
{
    std::vector<form::Guideline> lines = guidelines_ && !Down(VK_MENU) ? guidelines_->Find(box, edges)
                                                                       : std::vector<form::Guideline>();
    if (lines != lines_) {
        lines_ = std::move(lines);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void FormView::DropGuidelines()
{
    guidelines_.reset();
    toolHost_ = nullptr;
    if (!lines_.empty()) {
        lines_.clear();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void FormView::MoveTool(POINT point)
{
    if (!model_) {
        return;
    }
    const form::Component* host = model_->root.get();
    try {
        host = &form::HostFor(*model_, container_ ? *container_ : *layout_.At(ToForm(point)), toolClass_);
    } catch (const xml::Error&) { // it cannot go there, which the user learns after the click
    }
    if (host != toolHost_) {
        toolHost_ = host;
        const vcl::Class* type = vcl::FindClass(toolClass_);
        if (type && !type->Is(L"TControl")) {
            guidelines_.reset();
        } else {
            PrepareGuidelines(nullptr, *host);
        }
    }
    const POINT begin = ToForm(container_ ? start_ : point);
    const POINT end   = ToForm(point);
    const bool drawn  = container_ && started_;
    RECT raw{begin.x, begin.y, begin.x, begin.y};
    if (drawn) {
        raw = {std::min(begin.x, end.x), std::min(begin.y, end.y), std::max(begin.x, end.x), std::max(begin.y, end.y)};
    }
    RECT place = raw;
    if (!Down(VK_MENU)) {
        const RECT client = ClientOf(*host).value_or(RECT{});
        const auto lineUp = [&](int edge, bool vertical, LONG RECT::*side, LONG corner) {
            const std::optional<LONG> shift = guidelines_ ? guidelines_->Shift(raw, edge, vertical) : std::nullopt;
            place.*side = shift ? raw.*side + *shift : corner + Snap(raw.*side - corner);
        };
        lineUp(kLeft, false, &RECT::left, client.left);
        lineUp(kTop, true, &RECT::top, client.top);
        if (drawn) {
            lineUp(kRight, false, &RECT::right, client.left);
            lineUp(kBottom, true, &RECT::bottom, client.top);
        }
    }
    place.right  = drawn ? std::max(place.right, place.left) : place.left;
    place.bottom = drawn ? std::max(place.bottom, place.top) : place.top;
    if (drawn && !EqualRect(&place, &toolPlace_)) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    toolPlace_ = place;
    ShowGuidelines(place, drawn ? kLeft | kTop | kRight | kBottom : kLeft | kTop);
}

void FormView::OnMouseMove(POINT point)
{
    if (!started_) {
        if (std::abs(point.x - start_.x) < GetSystemMetrics(SM_CXDRAG) &&
            std::abs(point.y - start_.y) < GetSystemMetrics(SM_CYDRAG)) {
            return;
        }
        started_ = true;
    }
    if (container_) {
        corner_ = point;
        if (tool_) {
            MoveTool(point);
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (places_.empty()) {
        return;
    }
    const int dx = static_cast<int>(std::lround((point.x - start_.x) / painter_.Scale()));
    const int dy = static_cast<int>(std::lround((point.y - start_.y) / painter_.Scale()));
    const bool free = Down(VK_MENU);
    const Place lead = dragging_ == kMove ? Lead() : places_.front();
    // Guidelines count from the corner of the form.
    const form::Box* const parent = lead.component->parent ? layout_.Find(lead.component->parent) : nullptr;
    const POINT corner = parent ? POINT{parent->client.left, parent->client.top} : POINT{};
    RECT box = lead.from;
    OffsetRect(&box, corner.x, corner.y);
    // On a line if one is near, else on the grid.
    const auto place = [&](LONG from, int way, int edges, bool vertical) {
        RECT wanted = box;
        for (const auto& [edge, side] : {std::pair{kLeft, &RECT::left}, {kTop, &RECT::top}, {kRight, &RECT::right},
                                         {kBottom, &RECT::bottom}}) {
            if (edges & edge && vertical == (edge == kTop || edge == kBottom)) {
                wanted.*side += way;
            }
        }
        const std::optional<LONG> shift = guidelines_ && !free ? guidelines_->Shift(wanted, edges, vertical) : std::nullopt;
        return static_cast<LONG>(shift ? from + way + *shift : free ? from + way : Snap(from + way));
    };
    std::vector<Place> places = places_;
    if (dragging_ == kMove) {
        // All go as far as the one under the mouse, so that they keep their distances. A direction in which the
        // mouse does not move stays, even off the grid.
        const RECT& from = lead.from;
        const int x = dx != 0 ? place(from.left, dx, form::Guidelines::kAll, false) - from.left : 0;
        OffsetRect(&box, x, 0);
        const int y = dy != 0 ? place(from.top, dy, form::Guidelines::kAll, true) - from.top : 0;
        OffsetRect(&box, 0, y);
        for (Place& other : places) {
            other.to = other.from;
            OffsetRect(&other.to, x, y);
        }
    } else {
        const RECT& before = places.front().from;
        RECT now = before;
        if (dragging_ & kLeft && dx != 0) {
            now.left = std::min(place(before.left, dx, kLeft, false), now.right);
        }
        if (dragging_ & kRight && dx != 0) {
            now.right = std::max(place(before.right, dx, kRight, false), now.left);
        }
        if (dragging_ & kTop && dy != 0) {
            now.top = std::min(place(before.top, dy, kTop, true), now.bottom);
        }
        if (dragging_ & kBottom && dy != 0) {
            now.bottom = std::max(place(before.bottom, dy, kBottom, true), now.top);
        }
        // At a limit the edge under the mouse stops, the opposite one stays.
        const SIZE size = base_.LimitsOf(*lead.component).Clamp({now.right - now.left, now.bottom - now.top});
        (dragging_ & kLeft ? now.left : now.right)  = dragging_ & kLeft ? now.right - size.cx : now.left + size.cx;
        (dragging_ & kTop ? now.top : now.bottom)   = dragging_ & kTop ? now.bottom - size.cy : now.top + size.cy;
        places.front().to = now;
        box = now;
        OffsetRect(&box, corner.x, corner.y);
    }
    ShowGuidelines(box, dragging_ == kMove ? form::Guidelines::kAll : dragging_);
    Preview(places);
}

void FormView::OnButtonUp()
{
    if (container_) {
        FinishFrame(true);
    } else if (dragging_) {
        const form::Component* clicked = started_ ? nullptr : clicked_;
        Finish(true);
        if (clicked) {
            owner_->OnViewSelect({clicked});
        }
    }
}

void FormView::FinishFrame(bool apply)
{
    const form::Component* container = std::exchange(container_, nullptr);
    if (GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    const RECT toolPlace = toolPlace_;
    DropGuidelines();
    if (!container || (!started_ && !tool_)) {
        return;
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (!apply) {
        return;
    }
    if (tool_) {
        owner_->OnViewCreate(*container, toolPlace, Down(VK_SHIFT));
        return;
    }
    const POINT a = ToForm({std::min(start_.x, corner_.x), std::min(start_.y, corner_.y)});
    const POINT b = ToForm({std::max(start_.x, corner_.x), std::max(start_.y, corner_.y)});
    const RECT frame{a.x, a.y, b.x + 1, b.y + 1};
    form::Components found;
    if (Down(VK_SHIFT)) {
        found = selected_;
        std::erase_if(found, [container](const form::Component* other) { return !other->parent || other == container; });
    }
    for (const form::Box& box : layout_.Boxes()) {
        RECT common{};
        if (box.component->parent == container && IntersectRect(&common, &frame, &box.visible) &&
            std::ranges::find(found, box.component) == found.end()) {
            found.push_back(box.component);
        }
    }
    if (!found.empty()) {
        owner_->OnViewSelect(found);
    }
}

/// All in the container of the selection, or in the form.
void FormView::SelectAll()
{
    const form::Component* container = First() && First()->parent ? First()->parent : model_->root.get();
    form::Components all;
    for (const form::Box& box : layout_.Boxes()) {
        if (box.component->parent == container) {
            all.push_back(box.component);
        }
    }
    if (!all.empty()) {
        owner_->OnViewSelect(all);
    }
}

void FormView::Preview(const std::vector<Place>& places)
{
    if (std::ranges::equal(places, places_, [](const Place& a, const Place& b) { return EqualRect(&a.to, &b.to); })) {
        return;
    }
    places_ = places;
    Rebuild();
    UpdateWindow(hwnd_);
    owner_->OnViewStatus();
}

/// Ends moving, with or without the result.
void FormView::Finish(bool apply)
{
    if (container_) {
        FinishFrame(false);
        return;
    }
    const bool active = dragging_ || nudging_;
    if (std::exchange(dragging_, 0) && GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    nudging_ = false;
    clicked_ = nullptr;
    if (active) {
        DropGuidelines();
    }
    std::vector<Place> places = std::exchange(places_, {});
    std::erase_if(places, [](const Place& place) { return EqualRect(&place.from, &place.to); });
    if (!active || places.empty()) {
        return;
    }
    if (apply) {
        owner_->OnViewPlace(places); // which shows the changed form
    }
    if (model_) {
        Rebuild();
        owner_->OnViewStatus();
    }
}

void FormView::Nudge(int dx, int dy, bool size, int step)
{
    if (!nudging_ || size != sizing_) {
        Finish(true);
        nudging_ = true;
        sizing_  = size;
        Start(size ? kRight : kMove);
    }
    if (places_.empty()) {
        nudging_ = false;
        return;
    }
    std::vector<Place> places = places_;
    for (Place& place : places) {
        RECT& now = place.to;
        if (!size) {
            OffsetRect(&now, dx * step, dy * step);
            continue;
        }
        const int possible = Possible(*place.component); // with an aligned control it is the edge that is free
        if (possible & kRight) {
            now.right = std::max(now.right + dx * step, now.left);
        } else if (possible & kLeft) {
            now.left = std::min(now.left - dx * step, now.right);
        }
        if (possible & kBottom) {
            now.bottom = std::max(now.bottom + dy * step, now.top);
        } else if (possible & kTop) {
            now.top = std::min(now.top - dy * step, now.bottom);
        }
        const SIZE limited = base_.LimitsOf(*place.component).Clamp({now.right - now.left, now.bottom - now.top});
        (possible & kRight ? now.right : now.left)  = possible & kRight ? now.left + limited.cx : now.right - limited.cx;
        (possible & kBottom ? now.bottom : now.top) = possible & kBottom ? now.top + limited.cy : now.bottom - limited.cy;
    }
    Preview(places);
}

/// The nearest component of the same parent in a direction.
void FormView::SelectNeighbor(int dx, int dy)
{
    const form::Component* first = First();
    const form::Box* from = first ? layout_.Find(first) : nullptr;
    if (!from || !first->parent) {
        return;
    }
    const auto middle = [](const RECT& rect) { return POINT{(rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2}; };
    const POINT start = middle(from->bounds);
    const form::Component* best = nullptr;
    long nearest = LONG_MAX;
    for (const form::Box& box : layout_.Boxes()) {
        if (box.component == first || box.component->parent != first->parent) {
            continue;
        }
        const POINT at = middle(box.bounds);
        const long along  = (at.x - start.x) * dx + (at.y - start.y) * dy;
        const long across = std::abs((at.x - start.x) * dy) + std::abs((at.y - start.y) * dx);
        if (along > 0 && along + 3 * across < nearest) {
            nearest = along + 3 * across;
            best    = box.component;
        }
    }
    if (best) {
        owner_->OnViewSelect({best});
    }
}
