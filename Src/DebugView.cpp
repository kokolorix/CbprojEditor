#include "DebugView.h"

#include <windowsx.h>

#include <algorithm>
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

/// Between the value and the type.
constexpr wchar_t kTypeGap[] = L"   ";

std::wstring Shortened(const std::wstring& text)
{
    return text.size() > kMaxShown ? text.substr(0, kMaxShown) + L"..." : text;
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
    case kExpandMessage:
        expanding_ = static_cast<size_t>(wParam);
        Notify(kExpand);
        return 0;
    case WM_NOTIFY:
        return OnNotify(*reinterpret_cast<NMHDR*>(lParam));
    case WM_CONTEXTMENU:
        if (reinterpret_cast<HWND>(wParam) == variables_) {
            ShowMenu({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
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
            share_ = std::clamp(MulDiv(GET_X_LPARAM(lParam), 100, std::max<int>(1, client.right)), 10, 90);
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
    watch_     = control(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, kWatch, WS_EX_CLIENTEDGE);
    const HWND close = control(WC_BUTTONW, L"\u00D7", WS_TABSTOP | BS_PUSHBUTTON, kCloseButton);
    frames_    = control(WC_LISTVIEWW, L"Call Stack", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, kFrames);
    variables_ = control(WC_TREEVIEWW, L"Variables",
                         WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS | TVS_FULLROWSELECT, kVariables);
    if (!tips_ || !threads_ || !status_ || !watch_ || !close || !frames_ || !variables_) {
        return false;
    }
    for (const auto& [window, tip] : {std::pair{threads_, L"Threads of the program"},
                                      {watch_, L"Enter adds an expression to the variables, such as list->Count, items[2].name or *pointer"},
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
    LVCOLUMNW column{};
    column.mask    = LVCF_TEXT;
    column.pszText = const_cast<wchar_t*>(L"Function");
    ListView_InsertColumn(frames_, 0, &column);
    column.pszText = const_cast<wchar_t*>(L"Place");
    ListView_InsertColumn(frames_, 1, &column);
    TreeView_SetExtendedStyle(variables_, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    SendMessageW(watch_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Add a watch"));
    SetWindowSubclass(watch_, EditProc, 0, reinterpret_cast<DWORD_PTR>(this));
    SetWindowSubclass(variables_, TreeProc, 0, reinterpret_cast<DWORD_PTR>(this));
    AddClearButton(watch_);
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
        Notify(kGo);
    }
}

LRESULT DebugView::OnNotify(NMHDR& header)
{
    if (header.hwndFrom == frames_) {
        switch (header.code) {
        case NM_CUSTOMDRAW:
            return OnDrawFrame(reinterpret_cast<NMLVCUSTOMDRAW&>(header));
        case LVN_ITEMCHANGED: {
            const auto& change = reinterpret_cast<const NMLISTVIEW&>(header);
            if (!filling_ && (change.uNewState & LVIS_SELECTED) && !(change.uOldState & LVIS_SELECTED)) {
                frame_ = static_cast<size_t>(change.iItem);
                Notify(kSelect);
            }
            return 0;
        }
        case NM_DBLCLK:
        case NM_RETURN:
            if (ListView_GetNextItem(frames_, -1, LVNI_SELECTED) >= 0) {
                PostMessageW(hwnd_, kGoMessage, 0, 0);
            }
            return 0;
        default:
            return 0;
        }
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
        if (index == kNone || change.action != TVE_EXPAND) {
            return 0;
        }
        Node& node = nodes_[index];
        if (!node.filled) {
            if (running_) {
                return TRUE; // nobody can tell now
            }
            node.filled = true;
            top_.clear(); // now the user scrolls
            PostMessageW(hwnd_, kExpandMessage, node.variable.id, 0);
        }
        return 0;
    }
    case TVN_ITEMEXPANDEDW: {
        const auto& change = reinterpret_cast<const NMTREEVIEWW&>(header);
        const size_t index = IndexOf(change.itemNew.hItem);
        if (index != kNone && change.action == TVE_EXPAND) {
            open_.insert(nodes_[index].path);
        } else if (index != kNone && change.action == TVE_COLLAPSE) {
            open_.erase(nodes_[index].path);
        }
        return 0;
    }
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
    if (draw.nmcd.dwDrawStage == CDDS_ITEMPREPAINT && draw.nmcd.dwItemSpec < stack_.size()) {
        const bool plain = running_ || stack_[draw.nmcd.dwItemSpec].line == 0;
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
        DrawTreeText(draw, {{node.variable.name, name}, {L" = ", colors.grayText}, {shown, value}, {type, colors.grayText}});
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
    if (GetWindowTextLengthW(watch_) == 0) {
        return false;
    }
    SetWindowTextW(watch_, L"");
    return true;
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
    items_.clear();
    topItem_ = nullptr;
}

void DebugView::ShowPaused(const debug::Paused& paused)
{
    running_    = false;
    generation_ = paused.generation;
    stack_      = paused.frames;
    thread_     = paused.thread;
    frame_      = paused.frame;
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

    SendMessageW(frames_, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(frames_);
    for (size_t i = 0; i < stack_.size(); ++i) {
        std::wstring place = PlaceText(stack_[i]);
        LVITEMW item{};
        item.mask    = LVIF_TEXT;
        item.iItem   = static_cast<int>(i);
        item.pszText = stack_[i].function.data();
        ListView_InsertItem(frames_, &item);
        ListView_SetItemText(frames_, static_cast<int>(i), 1, place.data());
    }
    const auto row = static_cast<int>(frame_);
    ListView_SetItemState(frames_, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_EnsureVisible(frames_, row, FALSE);
    SendMessageW(frames_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(frames_, nullptr, TRUE);
    filling_ = false;

    // Red is what has changed in the same function since the last time.
    const std::wstring function = frame_ < stack_.size() ? stack_[frame_].function : std::wstring();
    if (paused.moved) {
        before_ = function == function_ ? std::exchange(values_, {}) : std::map<std::wstring, std::wstring>();
    } else if (function != function_) {
        before_.clear();
    }
    values_.clear();
    function_ = function;

    const size_t selected = IndexOf(TreeView_GetSelection(variables_));
    const std::wstring selectedPath = selected == kNone ? std::wstring() : nodes_[selected].path;
    const size_t first = IndexOf(TreeView_GetFirstVisible(variables_));
    top_ = !added_.empty() ? std::exchange(added_, {}) : first == kNone ? std::wstring() : nodes_[first].path;
    SendMessageW(variables_, WM_SETREDRAW, FALSE, 0);
    ClearVariables();
    Insert(TVI_ROOT, paused.variables);
    for (HTREEITEM item = TreeView_GetRoot(variables_); item && !selectedPath.empty(); item = TreeView_GetNextSibling(variables_, item)) {
        if (nodes_[IndexOf(item)].path == selectedPath) {
            TreeView_SelectItem(variables_, item);
        }
    }
    SendMessageW(variables_, WM_SETREDRAW, TRUE, 0);
    if (topItem_) {
        TreeView_SelectSetFirstVisible(variables_, topItem_);
    }
    InvalidateRect(variables_, nullptr, TRUE);
    if (paused.moved) {
        SetStatus(paused.reason.empty() ? L"Stopped" : paused.reason, paused.exception);
    }
}

/// Those that were expanded are so again; ShowChildren() goes on with them.
void DebugView::Insert(HTREEITEM parent, std::vector<debug::Variable> variables)
{
    const size_t above = parent == TVI_ROOT ? kNone : IndexOf(parent);
    std::vector<HTREEITEM> open;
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
        } else {
            const bool nested = outer.starts_with(L'*');
            const std::wstring base = nested ? L"(" + outer + L")" : outer;
            const bool pointer = nodes_[above].variable.type.ends_with(L'*');
            node.expression = base + (variable.name.starts_with(L'[') ? L"" : pointer ? L"->" : L".") + variable.name;
        }
        const auto before = before_.find(node.path);
        node.changed = before != before_.end() && before->second != variable.value;
        values_[node.path] = variable.value;

        std::wstring text = variable.name + L" = " + Shortened(variable.value) + kTypeGap + variable.type;
        TVINSERTSTRUCTW data{};
        data.hParent        = parent;
        data.hInsertAfter   = TVI_LAST;
        data.item.mask      = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN;
        data.item.pszText   = text.data();
        data.item.cChildren = variable.expandable ? 1 : 0;
        data.item.lParam    = static_cast<LPARAM>(nodes_.size());
        const bool wanted   = variable.expandable && open_.contains(node.path);
        const size_t id     = variable.id;
        node.variable       = std::move(variable);
        node.filled         = wanted;
        nodes_.push_back(std::move(node));
        const HTREEITEM item = TreeView_InsertItem(variables_, &data);
        items_[id] = item;
        if (nodes_.back().path == top_) {
            topItem_ = item;
        }
        if (wanted) {
            PostMessageW(hwnd_, kExpandMessage, id, 0);
        }
    }
}

void DebugView::ShowChildren(const debug::Children& children)
{
    const auto found = items_.find(children.parent);
    if (children.generation != generation_ || found == items_.end()) {
        return;
    }
    const HTREEITEM parent = found->second;
    items_.erase(found);
    if (children.variables.empty()) {
        TVITEMW item{};
        item.mask  = TVIF_CHILDREN;
        item.hItem = parent;
        TreeView_SetItem(variables_, &item);
        return;
    }
    const HTREEITEM first = TreeView_GetFirstVisible(variables_);
    Insert(parent, children.variables);
    TreeView_Expand(variables_, parent, TVE_EXPAND);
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
    ListView_DeleteAllItems(frames_);
    ClearVariables();
    std::vector<debug::Variable> variables;
    for (const std::wstring& watch : watches_) {
        debug::Variable variable;
        variable.id    = variables.size();
        variable.name  = watch;
        variable.watch = true;
        variables.push_back(std::move(variable));
    }
    Insert(TVI_ROOT, std::move(variables));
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
    TreeView_SetItemHeight(variables_, std::max(Scale(kItemHeight), RowHeight() - Scale(4)));
    Layout();
}

void DebugView::ApplyTheme()
{
    for (int id = kThreads; id <= kVariables; ++id) {
        Theme::ApplyToControl(GetDlgItem(hwnd_, id));
    }
    Theme::ApplyToControl(tips_);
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
    const int left = MulDiv(client.right, share_, 100);
    return {left, RowHeight() + 2 * Scale(kPadding), left + Scale(kSplitter), client.bottom};
}

/// One row: threads, status, field for a watch, close; below it the calls and the variables.
void DebugView::Layout()
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int pad     = Scale(kPadding);
    const int height  = RowHeight();
    const int close   = client.right - pad - height; // the button is square
    const int watch   = std::min(Scale(kWatchWidth), std::max(0, close / 3));
    const int threads = std::min(Scale(kThreadWidth), std::max(0, close / 3));
    MoveWindow(threads_, pad, pad, threads, 12 * height, TRUE); // with the list that opens
    const int status = 2 * pad + threads + pad;
    MoveWindow(status_, status, pad, std::max(0, close - watch - 2 * pad - status), height, TRUE);
    MoveWindow(watch_, std::max(0, close - watch - pad), pad, watch, height, TRUE);
    MoveWindow(GetDlgItem(hwnd_, kCloseButton), close, pad, height, height, TRUE);
    const RECT splitter = SplitterRect();
    const int below     = std::max<int>(0, client.bottom - splitter.top);
    MoveWindow(frames_, 0, splitter.top, splitter.left, below, TRUE);
    MoveWindow(variables_, splitter.right, splitter.top, std::max<int>(0, client.right - splitter.right), below, TRUE);
    const int place = std::min(Scale(kPlaceWidth), static_cast<int>(splitter.left / 2));
    ListView_SetColumnWidth(frames_, 1, place);
    ListView_SetColumnWidth(frames_, 0, std::max<int>(0, splitter.left - place - GetSystemMetricsForDpi(SM_CXVSCROLL, dpi_)));
}
