#include "DebugView.h"

#include <windowsx.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <utility>

#include "ClearButton.h"
#include "Clipboard.h"
#include "Theme.h"
#include "TreeText.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorDebug";
constexpr UINT kGoMessage     = WM_APP;     // after a double click the list takes the focus once more
constexpr UINT kExpandMessage = WM_APP + 1; // the tree is in the middle of a change; wParam is the ID of the variable
constexpr UINT kGoBreakpointMessage = WM_APP + 2; // like the first one
constexpr wchar_t kSeparator  = L'\x1';     // in a path
constexpr size_t kNone        = static_cast<size_t>(-1);
constexpr size_t kMaxShown    = 200; // characters of a value; the tree shows no more than 260 in all
constexpr int kMaxCopyDepth   = 20;

// Sizes at 96 DPI
constexpr int kPadding     = 4; // around the row
constexpr int kItemHeight  = 20;
constexpr int kSplitter    = 5;
constexpr int kThreadWidth = 200;
constexpr int kWatchWidth  = 240;
constexpr int kPlaceWidth  = 180;
constexpr int kFilterWidth = 320; // at most
constexpr int kMinFilter   = 90;
constexpr int kStateWidth  = 130;
constexpr int kExternalWidth = 100;
constexpr UINT_PTR kFilterTimer = 1;
constexpr UINT kFilterDelay     = 150; // ms after the last key

/// Between the value and the type.
constexpr wchar_t kTypeGap[] = L"   ";

std::wstring Shortened(const std::wstring& text)
{
    return text.size() > kMaxShown ? text.substr(0, kMaxShown) + L"..." : text;
}

std::wstring LowerCase(std::wstring text)
{
    CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
    return text;
}

/// The text before, in and after the first place that the filter has found.
std::array<std::wstring_view, 3> SplitAt(const std::wstring& text, const std::wstring& filter)
{
    const std::wstring_view whole(text);
    const size_t at = filter.empty() ? text.npos : LowerCase(text).find(filter);
    if (at == text.npos) {
        return {whole, {}, {}};
    }
    return {whole.substr(0, at), whole.substr(at, filter.size()), whole.substr(at + filter.size())};
}

std::wstring TrimmedText(HWND edit)
{
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(edit)) + 1, L'\0');
    text.resize(static_cast<size_t>(GetWindowTextW(edit, text.data(), static_cast<int>(text.size()))));
    const size_t begin = text.find_first_not_of(L" \t\r\n");
    return begin == text.npos ? std::wstring() : text.substr(begin, text.find_last_not_of(L" \t\r\n") - begin + 1);
}

std::wstring PlaceText(const debug::Frame& frame)
{
    return frame.line == 0 ? frame.module : std::format(L"{} ({})", std::filesystem::path(frame.file).filename().wstring(), frame.line);
}

} // namespace

bool DebugView::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

bool DebugView::Create(HWND parent, int id, std::vector<std::wstring> watches)
{
    watches_ = std::move(watches);
    return CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, nullptr, WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), this) != nullptr;
}

LRESULT CALLBACK DebugView::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<DebugView*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<DebugView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT DebugView::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_CREATE:
        return CreateControls() ? 0 : -1;
    case WM_SIZE:
        Layout();
        return 0;
    case WM_SETFOCUS:
        SetFocus(variables_);
        return 0;
    case WM_COMMAND:
        OnCommand(LOWORD(wParam), HIWORD(wParam));
        return 0;
    case kGoMessage:
        Notify(kGo);
        return 0;
    case kGoBreakpointMessage:
        Notify(kGoBreakpoint);
        return 0;
    case kExpandMessage:
        expanding_ = static_cast<size_t>(wParam);
        Notify(kExpand);
        return 0;
    case WM_TIMER:
        KillTimer(hwnd_, kFilterTimer);
        ApplyFilter();
        return 0;
    case WM_NOTIFY:
        return OnNotify(*reinterpret_cast<NMHDR*>(lParam));
    case WM_CONTEXTMENU:
        if (reinterpret_cast<HWND>(wParam) == variables_) {
            ShowMenu({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            return 0;
        }
        if (reinterpret_cast<HWND>(wParam) == breakpoints_) {
            ShowBreakpointMenu({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            return 0;
        }
        break;
    case WM_LBUTTONDOWN: // only the splitter is not covered by a control that takes it
        if (const RECT splitter = SplitterRect(); GET_X_LPARAM(lParam) >= splitter.left && GET_X_LPARAM(lParam) < splitter.right &&
                                                  GET_Y_LPARAM(lParam) >= splitter.top) {
            SetCapture(hwnd_);
            dragging_ = true;
        }
        return 0;
    case WM_MOUSEMOVE:
        if (dragging_) {
            RECT client{};
            GetClientRect(hwnd_, &client);
            shares_[static_cast<size_t>(pages_.Active())] = std::clamp(MulDiv(GET_X_LPARAM(lParam), 100, std::max<int>(1, client.right)), 10, 90);
            Layout();
        }
        return 0;
    case WM_LBUTTONUP:
        if (dragging_) {
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        dragging_ = false;
        return 0;
    case WM_SETCURSOR: {
        POINT point{};
        GetCursorPos(&point);
        ScreenToClient(hwnd_, &point);
        if (const RECT splitter = SplitterRect(); LOWORD(lParam) == HTCLIENT && PtInRect(&splitter, point)) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return TRUE;
        }
        break;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return Theme::ColorText(wParam);
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        const Palette& colors = Theme::Colors();
        const bool problem = problem_ && reinterpret_cast<HWND>(lParam) == status_;
        SetTextColor(reinterpret_cast<HDC>(wParam), problem ? colors.error : colors.faceText);
        SetBkColor(reinterpret_cast<HDC>(wParam), colors.face);
        return reinterpret_cast<LRESULT>(Theme::Brush(colors.face));
    }
    case WM_ERASEBKGND: {
        RECT client{};
        GetClientRect(hwnd_, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client, Theme::Brush(Theme::Colors().face));
        return TRUE;
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

bool DebugView::CreateControls()
{
    const auto control = [this](const wchar_t* className, const wchar_t* text, DWORD style, int id, DWORD exStyle = 0) {
        return CreateWindowExW(exStyle, className, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, hwnd_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    };
    tips_ = CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT, CW_USEDEFAULT,
                            CW_USEDEFAULT, CW_USEDEFAULT, hwnd_, nullptr, GetModuleHandleW(nullptr), nullptr);
    // In the order of the Tab key
    threads_   = control(WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, kThreads);
    status_    = control(WC_STATICW, L"", SS_LEFTNOWORDWRAP | SS_CENTERIMAGE | SS_NOPREFIX | SS_ENDELLIPSIS, kStatus);
    external_  = control(WC_BUTTONW, L"External Code", WS_TABSTOP | BS_CHECKBOX | BS_PUSHLIKE, kExternalButton);
    filter_    = control(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, kFilter, WS_EX_CLIENTEDGE);
    watch_     = control(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, kWatch, WS_EX_CLIENTEDGE);
    const HWND close = control(WC_BUTTONW, L"\u00D7", WS_TABSTOP | BS_PUSHBUTTON, kCloseButton);
    frames_    = control(WC_LISTVIEWW, L"Call Stack", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, kFrames);
    breakpoints_ = control(WC_LISTVIEWW, L"Breakpoints",
                           WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, kBreakpoints);
    if (!picture_.Create(hwnd_, kPicture) || !pages_.Create(hwnd_, kPages, {L"Call Stack", L"Parallel Stacks", L"Breakpoints"})) {
        return false;
    }
    variables_ = control(WC_TREEVIEWW, L"Variables",
                         WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS | TVS_FULLROWSELECT, kVariables);
    if (!tips_ || !threads_ || !status_ || !watch_ || !external_ || !filter_ || !breakpoints_ || !close || !frames_ || !variables_) {
        return false;
    }
    for (const auto& [window, tip] : {std::pair{threads_, L"Threads of the program"},
                                      {watch_, L"Enter adds an expression to the variables, such as list->Count, items[2].name or *pointer"},
                                      {filter_, L"Shows only the variables that have this text in their name, value or type"},
                                      {external_, L"Also the calls without source, such as those of the VCL and of Windows"},
                                      {close, L"Close (Escape)"}}) {
        TTTOOLINFOW info{};
        info.cbSize   = sizeof(info);
        info.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
        info.hwnd     = hwnd_;
        info.uId      = reinterpret_cast<UINT_PTR>(window);
        info.lpszText = const_cast<LPWSTR>(tip);
        SendMessageW(tips_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
    }
    ListView_SetExtendedListViewStyle(frames_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    ListView_SetExtendedListViewStyle(breakpoints_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    LVCOLUMNW column{};
    column.mask    = LVCF_TEXT;
    column.pszText = const_cast<wchar_t*>(L"Function");
    ListView_InsertColumn(frames_, 0, &column);
    column.pszText = const_cast<wchar_t*>(L"Place");
    ListView_InsertColumn(frames_, 1, &column);
    ListView_InsertColumn(breakpoints_, 0, &column);
    column.pszText = const_cast<wchar_t*>(L"Folder");
    ListView_InsertColumn(breakpoints_, 1, &column);
    column.pszText = const_cast<wchar_t*>(L"State");
    ListView_InsertColumn(breakpoints_, 2, &column);
    TreeView_SetExtendedStyle(variables_, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    SendMessageW(watch_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Add a watch"));
    SetWindowSubclass(watch_, EditProc, 0, reinterpret_cast<DWORD_PTR>(this));
    SetWindowSubclass(variables_, TreeProc, 0, reinterpret_cast<DWORD_PTR>(this));
    AddClearButton(watch_);
    SendMessageW(filter_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Filter variables"));
    SetWindowSubclass(filter_, EditProc, 0, reinterpret_cast<DWORD_PTR>(this));
    AddClearButton(filter_);
    CheckDlgButton(hwnd_, kExternalButton, showExternal_ ? BST_CHECKED : BST_UNCHECKED);
    ShowPage();
    ShowEnded(L"No program is being debugged (Alt+F9 starts one)", false);
    return true;
}

LRESULT CALLBACK DebugView::EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<DebugView*>(data);
    switch (msg) {
    case WM_GETDLGCODE:
        // Otherwise IsDialogMessageW takes Enter for a default button. Escape stays with the main window.
        if (const auto* message = reinterpret_cast<const MSG*>(lParam); message && message->wParam == VK_RETURN) {
            return DLGC_WANTMESSAGE;
        }
        break;
    case WM_KEYDOWN:
        if (hwnd == self.filter_ && (wParam == VK_RETURN || wParam == VK_DOWN)) {
            KillTimer(self.hwnd_, kFilterTimer);
            self.ApplyFilter();
            if (wParam == VK_DOWN) {
                SetFocus(self.variables_);
            }
            return 0;
        }
        if (wParam == VK_RETURN) {
            if (const std::wstring text = TrimmedText(hwnd); !text.empty()) {
                SetWindowTextW(hwnd, L"");
                self.AddWatch(text);
            }
            return 0;
        }
        break;
    case WM_CHAR:
        if (wParam == L'\r') { // done above; the control would beep
            return 0;
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, EditProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK DebugView::TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<DebugView*>(data);
    switch (msg) {
    case WM_KEYDOWN: {
        const HTREEITEM item = TreeView_GetSelection(hwnd);
        const size_t index   = self.IndexOf(item);
        if (index != kNone && wParam == 'C' && GetKeyState(VK_CONTROL) < 0) {
            CopyToClipboard(self.hwnd_, self.CopyText(item, 0));
            return 0;
        }
        if (index != kNone && wParam == VK_DELETE && self.nodes_[index].variable.watch) {
            self.RemoveWatch(std::wstring(self.nodes_[index].variable.name));
            return 0;
        }
        break;
    }
    case WM_CHAR:
        if (wParam == 3) { // the tree would look for an item and beep
            return 0;
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, TreeProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void DebugView::Notify(int code) const
{
    SendMessageW(GetParent(hwnd_), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(hwnd_), code), reinterpret_cast<LPARAM>(hwnd_));
}

void DebugView::OnCommand(int id, int code)
{
    if (id == kCloseButton) {
        Notify(kClose);
    } else if (id == kThreads && code == CBN_SELCHANGE && !filling_) {
        thread_ = static_cast<size_t>(std::max(0, ComboBox_GetCurSel(threads_)));
        frame_  = 0;
        anyFrame_ = true;
        Notify(kGo);
    } else if (id == kExternalButton) {
        Notify(kExternal);
    } else if (id == kFilter && code == EN_CHANGE) {
        SetTimer(hwnd_, kFilterTimer, kFilterDelay, nullptr);
    } else if (id == kPages && code == TabStrip::kChanged) {
        ShowPage();
        if (pages_.Active() == kStackPage) {
            Notify(kStacks);
        }
    } else if (id == kPicture) {
        thread_   = picture_.SelectedThread();
        frame_    = picture_.SelectedFrame();
        anyFrame_ = false;
        code == ParallelStacks::kGo ? static_cast<void>(PostMessageW(hwnd_, kGoMessage, 0, 0)) : Notify(kSelect);
    }
}

void DebugView::ShowPage()
{
    const int page = pages_.Active();
    ShowWindow(frames_, page == kCallPage ? SW_SHOW : SW_HIDE);
    ShowWindow(picture_.Handle(), page == kStackPage ? SW_SHOW : SW_HIDE);
    ShowWindow(breakpoints_, page == kBreakpointPage ? SW_SHOW : SW_HIDE);
    Layout();
}

bool DebugView::WantsStacks() const
{
    return pages_.Active() == kStackPage && IsWindowVisible(hwnd_);
}

LRESULT DebugView::OnNotify(NMHDR& header)
{
    if (header.hwndFrom == frames_) {
        return OnFrames(header);
    }
    if (header.hwndFrom == breakpoints_) {
        return OnBreakpoints(header);
    }
    if (header.hwndFrom != variables_) {
        return 0;
    }
    switch (header.code) {
    case NM_CUSTOMDRAW:
        return OnDrawTree(reinterpret_cast<const NMTVCUSTOMDRAW&>(header));
    case TVN_ITEMEXPANDINGW: {
        const auto& change = reinterpret_cast<const NMTREEVIEWW&>(header);
        const size_t index = IndexOf(change.itemNew.hItem);
        if (index == kNone || change.action != TVE_EXPAND || filling_) {
            return 0;
        }
        Node& node = nodes_[index];
        if (!node.filled) {
            if (running_) {
                return TRUE; // nobody can tell now
            }
            node.filled = true;
            node.open   = true;
            if (!node.variable.calls) { // that is not done again without a new click
                open_.insert(node.path);
            }
            top_.clear(); // now the user scrolls
            waiting_[node.variable.id] = index;
            PostMessageW(hwnd_, kExpandMessage, node.variable.id, 0);
        }
        return 0;
    }
    case TVN_ITEMEXPANDEDW: {
        const auto& change = reinterpret_cast<const NMTREEVIEWW&>(header);
        const size_t index = IndexOf(change.itemNew.hItem);
        if (index == kNone || filling_ || (change.action != TVE_EXPAND && change.action != TVE_COLLAPSE)) {
            return 0;
        }
        nodes_[index].open = change.action == TVE_EXPAND;
        if (!nodes_[index].open) {
            open_.erase(nodes_[index].path);
        } else if (!nodes_[index].variable.calls) {
            open_.insert(nodes_[index].path);
        }
        return 0;
    }
    default:
        return 0;
    }
}

LRESULT DebugView::OnFrames(NMHDR& header)
{
    switch (header.code) {
    case NM_CUSTOMDRAW:
        return OnDrawFrame(reinterpret_cast<NMLVCUSTOMDRAW&>(header));
    case LVN_ITEMCHANGED: {
        const auto& change = reinterpret_cast<const NMLISTVIEW&>(header);
        if (!filling_ && (change.uNewState & LVIS_SELECTED) && !(change.uOldState & LVIS_SELECTED) &&
            static_cast<size_t>(change.iItem) < rows_.size()) {
            frame_    = rows_[static_cast<size_t>(change.iItem)].first;
            anyFrame_ = false;
            Notify(kSelect);
        }
        return 0;
    }
    case NM_DBLCLK:
    case NM_RETURN:
        if (ListView_GetNextItem(frames_, -1, LVNI_SELECTED) >= 0) {
            anyFrame_ = false;
            PostMessageW(hwnd_, kGoMessage, 0, 0);
        }
        return 0;
    default:
        return 0;
    }
}

LRESULT DebugView::OnBreakpoints(NMHDR& header)
{
    switch (header.code) {
    case NM_CUSTOMDRAW: {
        LRESULT result = 0;
        return Theme::DrawListView(reinterpret_cast<LPARAM>(&header), result) ? result : CDRF_DODEFAULT;
    }
    case NM_DBLCLK:
    case NM_RETURN:
        if (SelectedBreakpoint()) {
            PostMessageW(hwnd_, kGoBreakpointMessage, 0, 0);
        }
        return 0;
    case LVN_KEYDOWN:
        if (reinterpret_cast<const NMLVKEYDOWN&>(header).wVKey == VK_DELETE && SelectedBreakpoint()) {
            Notify(kRemoveBreakpoint);
        }
        return 0;
    default:
        return 0;
    }
}

/// Calls without source are gray.
LRESULT DebugView::OnDrawFrame(NMLVCUSTOMDRAW& draw) const
{
    if (draw.nmcd.dwDrawStage == CDDS_PREPAINT) {
        return CDRF_NOTIFYITEMDRAW;
    }
    if (draw.nmcd.dwDrawStage == CDDS_ITEMPREPAINT && draw.nmcd.dwItemSpec < rows_.size()) {
        const bool plain = running_ || stack_[rows_[draw.nmcd.dwItemSpec].first].external;
        draw.clrText = plain ? Theme::Colors().grayText : Theme::Colors().text;
    }
    return CDRF_DODEFAULT;
}

LRESULT DebugView::OnDrawTree(const NMTVCUSTOMDRAW& draw) const
{
    const auto index = static_cast<size_t>(draw.nmcd.lItemlParam);
    switch (draw.nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT:
        return index < nodes_.size() ? CDRF_NOTIFYPOSTPAINT : CDRF_DODEFAULT;
    case CDDS_ITEMPOSTPAINT: {
        RECT area{};
        const auto item = reinterpret_cast<HTREEITEM>(draw.nmcd.dwItemSpec);
        // The text is drawn anew, unless it lies on the color of the selection or of the mouse.
        if (index >= nodes_.size() || !TreeView_GetItemRect(variables_, item, &area, TRUE) ||
            (TreeView_GetItemState(variables_, item, TVIS_SELECTED) & TVIS_SELECTED) || (draw.nmcd.uItemState & CDIS_HOT)) {
            break;
        }
        const Palette& colors = Theme::Colors();
        const Node& node      = nodes_[index];
        const COLORREF name   = running_ ? colors.grayText : node.variable.watch ? colors.accent : colors.text;
        const COLORREF value  = running_ ? colors.grayText : node.changed ? colors.error : colors.text;
        FillRect(draw.nmcd.hdc, &area, Theme::Brush(colors.window));
        const std::wstring shown = Shortened(node.variable.value);
        const std::wstring type  = kTypeGap + node.variable.type;
        const auto names  = SplitAt(node.variable.name, filterText_);
        const auto values = SplitAt(shown, filterText_);
        const auto types  = SplitAt(type, filterText_);
        DrawTreeText(draw, {{names[0], name}, {names[1], name, true}, {names[2], name}, {L" = ", colors.grayText},
                            {values[0], value}, {values[1], value, true}, {values[2], value},
                            {types[0], colors.grayText}, {types[1], colors.grayText, true}, {types[2], colors.grayText}});
        break;
    }
    default:
        break;
    }
    return CDRF_DODEFAULT;
}

void DebugView::ShowMenu(POINT point)
{
    enum : UINT { kCopy = 1, kCopyValue, kAdd, kRemove, kRemoveAll };
    HTREEITEM item = nullptr;
    if (point.x == -1 && point.y == -1) { // opened with the keyboard
        item = TreeView_GetSelection(variables_);
        RECT area{};
        if (item && TreeView_GetItemRect(variables_, item, &area, TRUE)) {
            point = {area.left, area.bottom};
        } else {
            point = {};
        }
        ClientToScreen(variables_, &point);
    } else {
        TVHITTESTINFO hit{};
        hit.pt = point;
        ScreenToClient(variables_, &hit.pt);
        item = TreeView_HitTest(variables_, &hit);
        if (item) {
            TreeView_SelectItem(variables_, item);
        }
    }
    const size_t index = IndexOf(item);
    const Node node    = index == kNone ? Node{} : nodes_[index]; // the program may go on while the menu is open
    const std::wstring all = index == kNone ? std::wstring() : CopyText(item, 0);
    HMENU menu = CreatePopupMenu();
    const auto add = [menu](UINT id, const wchar_t* text, bool enabled) {
        AppendMenuW(menu, MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED), id, text);
    };
    add(kCopy, L"&Copy\tCtrl+C", index != kNone);
    add(kCopyValue, L"Copy &Value", index != kNone);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    add(kAdd, L"Add as &Watch", !node.expression.empty() && !node.variable.watch);
    add(kRemove, L"&Remove Watch\tDel", node.variable.watch);
    add(kRemoveAll, L"Remove &All Watches", !watches_.empty());
    const auto command = static_cast<UINT>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr));
    DestroyMenu(menu);
    if (command == kCopy) {
        CopyToClipboard(hwnd_, all);
    } else if (command == kCopyValue) {
        CopyToClipboard(hwnd_, node.variable.value);
    } else if (command == kAdd) {
        AddWatch(node.expression);
    } else if (command == kRemove) {
        RemoveWatch(node.variable.name);
    } else if (command == kRemoveAll) {
        watches_.clear();
        Notify(kWatches);
    }
}

void DebugView::ShowBreakpointMenu(POINT point)
{
    enum : UINT { kGoTo = 1, kRemove, kRemoveAll };
    if (point.x == -1 && point.y == -1) { // opened with the keyboard
        RECT area{};
        const int row = ListView_GetNextItem(breakpoints_, -1, LVNI_SELECTED);
        if (row >= 0 && ListView_GetItemRect(breakpoints_, row, &area, LVIR_LABEL)) {
            point = {area.left, area.bottom};
        } else {
            point = {};
        }
        ClientToScreen(breakpoints_, &point);
    }
    const bool selected = SelectedBreakpoint().has_value();
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (selected ? MF_ENABLED : MF_GRAYED), kGoTo, L"&Go to Source\tEnter");
    AppendMenuW(menu, MF_STRING | (selected ? MF_ENABLED : MF_GRAYED), kRemove, L"&Remove\tDel");
    AppendMenuW(menu, MF_STRING | (breakpointRows_.empty() ? MF_GRAYED : MF_ENABLED), kRemoveAll, L"Remove &All");
    const auto command = static_cast<UINT>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr));
    DestroyMenu(menu);
    if (command == kGoTo) {
        Notify(kGoBreakpoint);
    } else if (command == kRemove) {
        Notify(kRemoveBreakpoint);
    } else if (command == kRemoveAll) {
        Notify(kRemoveBreakpoints);
    }
}

/// With what is to be seen below it.
std::wstring DebugView::CopyText(HTREEITEM item, int depth) const
{
    const size_t index = IndexOf(item);
    if (index == kNone) {
        return {};
    }
    const debug::Variable& variable = nodes_[index].variable;
    std::wstring text = std::wstring(static_cast<size_t>(2 * depth), L' ') + variable.name + L" = " + variable.value;
    if ((TreeView_GetItemState(variables_, item, TVIS_EXPANDED) & TVIS_EXPANDED) && depth < kMaxCopyDepth) {
        for (HTREEITEM child = TreeView_GetChild(variables_, item); child; child = TreeView_GetNextSibling(variables_, child)) {
            text += L"\r\n" + CopyText(child, depth + 1);
        }
    }
    return text;
}

void DebugView::AddWatch(const std::wstring& expression)
{
    if (std::ranges::find(watches_, expression) == watches_.end()) {
        watches_.push_back(expression);
        added_ = L"?" + expression;
        Notify(kWatches);
    }
}

void DebugView::RemoveWatch(const std::wstring& expression)
{
    std::erase(watches_, expression);
    Notify(kWatches);
}

bool DebugView::OnEscape()
{
    for (const HWND edit : {GetFocus() == watch_ ? watch_ : filter_, GetFocus() == watch_ ? filter_ : watch_}) {
        if (GetWindowTextLengthW(edit) > 0) {
            SetWindowTextW(edit, L"");
            return true;
        }
    }
    return false;
}

// --- The content ---

size_t DebugView::IndexOf(HTREEITEM item) const
{
    TVITEMW data{};
    data.mask  = TVIF_PARAM;
    data.hItem = item;
    if (!item || !TreeView_GetItem(variables_, &data) || static_cast<size_t>(data.lParam) >= nodes_.size()) {
        return kNone;
    }
    return static_cast<size_t>(data.lParam);
}

void DebugView::ClearVariables()
{
    filling_ = true;
    TreeView_DeleteAllItems(variables_);
    filling_ = false;
    nodes_.clear();
    roots_.clear();
    waiting_.clear();
    topItem_ = nullptr;
}

std::optional<debug::Breakpoint> DebugView::SelectedBreakpoint() const
{
    const int row = ListView_GetNextItem(breakpoints_, -1, LVNI_SELECTED);
    return row >= 0 && static_cast<size_t>(row) < breakpointRows_.size() ? std::optional(breakpointRows_[static_cast<size_t>(row)].place)
                                                                         : std::nullopt;
}

void DebugView::ShowBreakpoints(std::vector<BreakpointRow> breakpoints)
{
    if (breakpoints == breakpointRows_) {
        return;
    }
    const int selected = ListView_GetNextItem(breakpoints_, -1, LVNI_SELECTED);
    breakpointRows_    = std::move(breakpoints);
    SendMessageW(breakpoints_, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(breakpoints_);
    for (size_t i = 0; i < breakpointRows_.size(); ++i) {
        const std::filesystem::path path(breakpointRows_[i].place.file);
        std::wstring place  = std::format(L"{} ({})", path.filename().wstring(), breakpointRows_[i].place.line);
        std::wstring folder = path.parent_path().wstring();
        LVITEMW item{};
        item.mask    = LVIF_TEXT;
        item.iItem   = static_cast<int>(i);
        item.pszText = place.data();
        ListView_InsertItem(breakpoints_, &item);
        ListView_SetItemText(breakpoints_, static_cast<int>(i), 1, folder.data());
        ListView_SetItemText(breakpoints_, static_cast<int>(i), 2, breakpointRows_[i].state.data());
    }
    if (const int row = std::min(selected, static_cast<int>(breakpointRows_.size()) - 1); row >= 0) {
        ListView_SetItemState(breakpoints_, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(breakpoints_, row, FALSE);
    }
    SendMessageW(breakpoints_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(breakpoints_, nullptr, TRUE);
}

void DebugView::ShowStacks(debug::Stacks stacks)
{
    picture_.SetCurrent(thread_, frame_);
    picture_.Show(threadData_, std::move(stacks.frames));
}

void DebugView::ShowExternalCode(bool show)
{
    showExternal_ = show;
    CheckDlgButton(hwnd_, kExternalButton, show ? BST_CHECKED : BST_UNCHECKED);
    picture_.ShowExternalCode(show);
    FillFrames();
}

void DebugView::FillFrames()
{
    rows_.clear();
    filling_ = true;
    SendMessageW(frames_, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(frames_);
    for (size_t i = 0; i < stack_.size(); ++i) {
        size_t last = i;
        while (!showExternal_ && stack_[i].external && last + 1 < stack_.size() && stack_[last + 1].external) {
            ++last;
        }
        const bool hidden  = !showExternal_ && stack_[i].external;
        std::wstring name  = hidden ? L"[External Code]" : stack_[i].function;
        std::wstring place = !hidden ? PlaceText(stack_[i]) : last == i ? L"1 call" : std::format(L"{} calls", last - i + 1);
        const auto row     = static_cast<int>(rows_.size());
        LVITEMW item{};
        item.mask    = LVIF_TEXT;
        item.iItem   = row;
        item.pszText = name.data();
        ListView_InsertItem(frames_, &item);
        ListView_SetItemText(frames_, row, 1, place.data());
        rows_.emplace_back(i, last);
        i = last;
    }
    SelectFrameRow();
    SendMessageW(frames_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(frames_, nullptr, TRUE);
    filling_ = false;
}

void DebugView::SelectFrameRow()
{
    const auto found = std::ranges::find_if(rows_, [this](const auto& row) { return frame_ >= row.first && frame_ <= row.second; });
    if (found != rows_.end()) {
        const auto row = static_cast<int>(found - rows_.begin());
        ListView_SetItemState(frames_, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(frames_, row, FALSE);
    }
}

void DebugView::ShowPaused(const debug::Paused& paused)
{
    running_    = false;
    generation_ = paused.generation;
    stack_      = paused.frames;
    thread_     = paused.thread;
    frame_      = paused.frame;
    anyFrame_   = false;
    threadData_ = paused.threads;
    filling_    = true;
    SendMessageW(threads_, WM_SETREDRAW, FALSE, 0);
    ComboBox_ResetContent(threads_);
    for (const debug::Thread& thread : paused.threads) {
        const std::wstring text = thread.name.empty() ? std::format(L"Thread {}", thread.id) : std::format(L"{} ({})", thread.name, thread.id);
        ComboBox_AddString(threads_, text.c_str());
    }
    ComboBox_SetCurSel(threads_, static_cast<int>(thread_));
    SendMessageW(threads_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(threads_, nullptr, TRUE);
    EnableWindow(threads_, TRUE);

    filling_ = false;
    FillFrames();
    if (paused.moved) {
        picture_.Clear(); // the stacks of this stop come after it
    }
    picture_.SetRunning(false);
    picture_.SetCurrent(thread_, frame_);

    // Red is what has changed in the same function since the last time.
    const std::wstring function = frame_ < stack_.size() ? stack_[frame_].function : std::wstring();
    if (paused.moved) {
        before_ = function == function_ ? std::exchange(values_, {}) : std::map<std::wstring, std::wstring>();
    } else if (function != function_) {
        before_.clear();
    }
    values_.clear();
    function_ = function;

    SetVariables(paused.variables);
    if (paused.moved) {
        SetStatus(paused.reason.empty() ? L"Stopped" : paused.reason, paused.exception);
    }
}

/// Those that were expanded are so again; ShowChildren() goes on with them.
void DebugView::SetVariables(std::vector<debug::Variable> variables)
{
    const size_t selected = IndexOf(TreeView_GetSelection(variables_));
    const std::wstring selectedPath = selected == kNone ? std::wstring() : nodes_[selected].path;
    const size_t first = IndexOf(TreeView_GetFirstVisible(variables_));
    top_ = !added_.empty() ? std::exchange(added_, {}) : first == kNone ? std::wstring() : nodes_[first].path;
    SendMessageW(variables_, WM_SETREDRAW, FALSE, 0);
    ClearVariables();
    roots_ = AddNodes(kNone, std::move(variables));
    FillVariables(false);
    for (const size_t root : roots_) {
        if (nodes_[root].item && nodes_[root].path == selectedPath) {
            TreeView_SelectItem(variables_, nodes_[root].item);
        }
    }
    if (topItem_) {
        TreeView_SelectSetFirstVisible(variables_, topItem_);
    }
}

std::vector<size_t> DebugView::AddNodes(size_t above, std::vector<debug::Variable> variables)
{
    std::vector<size_t> added;
    std::map<std::wstring, int> names; // an inner block can hide a variable
    for (debug::Variable& variable : variables) {
        Node node;
        node.path = (above == kNone ? std::wstring(variable.watch ? L"?" : L"") : nodes_[above].path + kSeparator) + variable.name;
        if (const int same = names[node.path]++; same > 0) {
            node.path += kSeparator + std::to_wstring(same);
        }
        if (above == kNone) {
            node.expression = variable.name;
        } else if (const std::wstring& outer = nodes_[above].expression; variable.name == L"*") {
            node.expression = L"*" + outer;
        } else if (variable.name == L"Properties" || variable.name == L"[Raw View]") { // what is inside has the same expression
            node.expression = outer;
        } else if (!outer.empty() && !nodes_[above].variable.calls) {
            const bool nested = outer.starts_with(L'*');
            const std::wstring base = nested ? L"(" + outer + L")" : outer;
            const std::wstring& type = nodes_[above].variable.type;
            const bool pointer = type.ends_with(L'*') || (type.empty() && nodes_[above].variable.name == L"Properties");
            node.expression = base + (variable.name.starts_with(L'[') ? L"" : pointer ? L"->" : L".") + variable.name;
        }
        const auto before = before_.find(node.path);
        node.changed = before != before_.end() && before->second != variable.value;
        values_[node.path] = variable.value;
        node.open = variable.expandable && open_.contains(node.path);
        // The filter looks into what is at the top, but not further, as that has no end.
        node.filled = node.open || (variable.expandable && !variable.calls && above == kNone && !filterText_.empty() && !running_);
        if (node.filled) {
            waiting_[variable.id] = nodes_.size();
            PostMessageW(hwnd_, kExpandMessage, variable.id, 0);
        }
        node.variable = std::move(variable);
        added.push_back(nodes_.size());
        nodes_.push_back(std::move(node));
    }
    return added;
}

/// Returns whether the node or something in it has the text. What is in a node with the text stays, too.
bool DebugView::FilterNode(size_t index, bool above)
{
    const std::wstring text = nodes_[index].variable.name + L"\n" + nodes_[index].variable.value + L"\n" + nodes_[index].variable.type;
    const bool own = filterText_.empty() || LowerCase(text).find(filterText_) != std::wstring::npos;
    bool inside = false;
    for (const size_t child : std::vector<size_t>(nodes_[index].children)) {
        inside = FilterNode(child, above || own) || inside;
    }
    nodes_[index].found = inside && !filterText_.empty();
    nodes_[index].shown = own || inside || above;
    return own || inside;
}

void DebugView::InsertItems(HTREEITEM parent, const std::vector<size_t>& nodes)
{
    for (const size_t index : nodes) {
        Node& node = nodes_[index];
        node.item  = nullptr;
        if (!node.shown) {
            continue;
        }
        std::wstring text = node.variable.name + L" = " + Shortened(node.variable.value) + kTypeGap + node.variable.type;
        TVINSERTSTRUCTW data{};
        data.hParent        = parent;
        data.hInsertAfter   = TVI_LAST;
        data.item.mask      = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN;
        data.item.pszText   = text.data();
        data.item.cChildren = node.variable.expandable ? 1 : 0;
        data.item.lParam    = static_cast<LPARAM>(index);
        node.item = TreeView_InsertItem(variables_, &data);
        if (node.path == top_) {
            topItem_ = node.item;
        }
        if (!node.children.empty()) {
            InsertItems(node.item, node.children);
            if (node.open || node.found) {
                TreeView_Expand(variables_, node.item, TVE_EXPAND);
            }
        }
    }
}

/// @param keepPlace  The selection and the first visible line stay.
void DebugView::FillVariables(bool keepPlace)
{
    const size_t selected = keepPlace ? IndexOf(TreeView_GetSelection(variables_)) : kNone;
    if (keepPlace) {
        const size_t first = IndexOf(TreeView_GetFirstVisible(variables_));
        top_ = first == kNone ? std::wstring() : nodes_[first].path;
    }
    for (const size_t root : roots_) {
        FilterNode(root, false);
    }
    filling_ = true;
    SendMessageW(variables_, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(variables_);
    topItem_ = nullptr;
    InsertItems(TVI_ROOT, roots_);
    if (selected != kNone && nodes_[selected].item) {
        TreeView_SelectItem(variables_, nodes_[selected].item);
    }
    SendMessageW(variables_, WM_SETREDRAW, TRUE, 0);
    if (topItem_) {
        TreeView_SelectSetFirstVisible(variables_, topItem_);
    }
    filling_ = false;
    InvalidateRect(variables_, nullptr, TRUE);
}

void DebugView::ApplyFilter()
{
    const std::wstring text = LowerCase(TrimmedText(filter_));
    if (text == filterText_) {
        return;
    }
    filterText_ = text;
    for (const size_t root : roots_) {
        Node& node = nodes_[root];
        if (!text.empty() && !running_ && node.variable.expandable && !node.variable.calls && !node.filled) {
            node.filled = true;
            waiting_[node.variable.id] = root;
            PostMessageW(hwnd_, kExpandMessage, node.variable.id, 0);
        }
    }
    FillVariables(true);
}

void DebugView::ShowChildren(const debug::Children& children)
{
    const auto found = waiting_.find(children.parent);
    if (children.generation != generation_ || found == waiting_.end()) {
        return;
    }
    const size_t parent = found->second;
    waiting_.erase(found);
    std::vector<size_t> added = AddNodes(parent, children.variables);
    Node& node = nodes_[parent];
    node.children = std::move(added);
    node.variable.expandable = !node.children.empty();
    if (!filterText_.empty()) {
        FillVariables(true);
        return;
    }
    if (!node.item) {
        return;
    }
    if (node.children.empty()) {
        TVITEMW item{};
        item.mask  = TVIF_CHILDREN;
        item.hItem = node.item;
        TreeView_SetItem(variables_, &item);
        return;
    }
    const HTREEITEM item  = node.item;
    const bool open       = node.open;
    const HTREEITEM first = TreeView_GetFirstVisible(variables_);
    filling_ = true;
    InsertItems(item, std::vector<size_t>(node.children));
    if (open) {
        TreeView_Expand(variables_, item, TVE_EXPAND);
    }
    filling_ = false;
    if (!top_.empty()) { // the user has not expanded it now, so it must not scroll
        TreeView_SelectSetFirstVisible(variables_, topItem_ ? topItem_ : first);
    }
}

void DebugView::ShowRunning()
{
    running_ = true;
    EnableWindow(threads_, FALSE);
    InvalidateRect(frames_, nullptr, FALSE);
    InvalidateRect(variables_, nullptr, FALSE);
    picture_.SetRunning(true);
    SetStatus(L"Running", false);
}

void DebugView::ShowEnded(const std::wstring& text, bool problem)
{
    running_ = true;
    stack_.clear();
    before_.clear();
    values_.clear();
    function_.clear();
    top_.clear();
    added_.clear();
    ComboBox_ResetContent(threads_);
    EnableWindow(threads_, FALSE);
    threadData_.clear();
    FillFrames();
    picture_.Clear();
    ClearVariables();
    std::vector<debug::Variable> variables;
    for (const std::wstring& watch : watches_) {
        debug::Variable variable;
        variable.id    = variables.size();
        variable.name  = watch;
        variable.watch = true;
        variables.push_back(std::move(variable));
    }
    SetVariables(std::move(variables));
    values_.clear();
    SetStatus(text, problem);
}

void DebugView::SetStatus(const std::wstring& text, bool problem)
{
    problem_ = problem;
    SetWindowTextW(status_, text.c_str());
    InvalidateRect(status_, nullptr, TRUE);
}

// --- Appearance ---

void DebugView::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    for (int id = kThreads; id <= kVariables; ++id) {
        SendDlgItemMessageW(hwnd_, id, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    pages_.SetFont(font, dpi);
    picture_.SetFont(font, dpi);
    TreeView_SetItemHeight(variables_, std::max(Scale(kItemHeight), RowHeight() - Scale(4)));
    Layout();
}

void DebugView::ApplyTheme()
{
    for (int id = kThreads; id <= kVariables; ++id) {
        Theme::ApplyToControl(GetDlgItem(hwnd_, id));
    }
    Theme::ApplyToControl(tips_);
    pages_.ApplyTheme();
    picture_.ApplyTheme();
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void DebugView::Move(const RECT& area)
{
    MoveWindow(hwnd_, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top), TRUE);
}

int DebugView::RowHeight() const
{
    TEXTMETRICW metrics{};
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    return metrics.tmHeight + Scale(8);
}

/// Between the calls and the variables, below the row.
RECT DebugView::SplitterRect() const
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int left = MulDiv(client.right, shares_[static_cast<size_t>(pages_.Active())], 100);
    return {left, RowHeight() + 2 * Scale(kPadding), left + Scale(kSplitter), client.bottom};
}

/// One row: threads, external code, status, and above the variables the filter, the field for a watch and close. Below it the
/// calls with the tabs for that side, and the variables.
void DebugView::Layout()
{
    if (!variables_ || !pages_.Handle()) {
        return;
    }
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int pad      = Scale(kPadding);
    const int height   = RowHeight();
    const int close    = client.right - pad - height; // the button is square
    const int watch    = std::min(Scale(kWatchWidth), std::max(0, close / 4));
    const int threads  = std::min(Scale(kThreadWidth), std::max(0, close / 4));
    const int external = std::min(Scale(kExternalWidth), std::max(0, close / 6));
    const RECT splitter = SplitterRect();
    const int watchLeft = std::max(0, close - watch - pad);
    // Where the variables begin, if there is space for it.
    const int filterRight = watchLeft - pad;
    const int buttonRight = 2 * pad + threads + external; // the filter must not cover the button
    const int filterLeft  = std::max(buttonRight + pad, std::min<int>(std::max<int>(splitter.right, filterRight - Scale(kFilterWidth)),
                                                                      filterRight - Scale(kMinFilter)));
    MoveWindow(threads_, pad, pad, threads, 12 * height, TRUE); // with the list that opens
    MoveWindow(external_, 2 * pad + threads, pad, external, height, TRUE);
    const int status = 3 * pad + threads + external + pad;
    MoveWindow(status_, status, pad, std::max(0, filterLeft - pad - status), height, TRUE);
    MoveWindow(filter_, filterLeft, pad, std::max(0, filterRight - filterLeft), height, TRUE);
    MoveWindow(watch_, watchLeft, pad, watch, height, TRUE);
    MoveWindow(GetDlgItem(hwnd_, kCloseButton), close, pad, height, height, TRUE);
    const int below = std::max<int>(0, client.bottom - splitter.top);
    const int tabs  = std::min(pages_.Height(), below);
    for (const HWND page : {frames_, breakpoints_, picture_.Handle()}) {
        MoveWindow(page, 0, splitter.top, splitter.left, below - tabs, TRUE);
    }
    MoveWindow(pages_.Handle(), 0, client.bottom - tabs, splitter.left, tabs, TRUE);
    MoveWindow(variables_, splitter.right, splitter.top, std::max<int>(0, client.right - splitter.right), below, TRUE);
    const int inner = std::max<int>(0, splitter.left - GetSystemMetricsForDpi(SM_CXVSCROLL, dpi_));
    const int place = std::min(Scale(kPlaceWidth), static_cast<int>(splitter.left / 2));
    ListView_SetColumnWidth(frames_, 1, place);
    ListView_SetColumnWidth(frames_, 0, std::max(0, inner - place));
    const int state = std::min(Scale(kStateWidth), inner / 3);
    ListView_SetColumnWidth(breakpoints_, 0, std::min(Scale(kPlaceWidth), inner / 3));
    ListView_SetColumnWidth(breakpoints_, 2, state);
    ListView_SetColumnWidth(breakpoints_, 1, std::max(0, inner - state - std::min(Scale(kPlaceWidth), inner / 3)));
}
