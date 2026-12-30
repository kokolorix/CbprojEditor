#include "ReferencesView.h"

#include <windowsx.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <string_view>
#include <utility>

#include "ClearButton.h"
#include "Icons.h"
#include "NamePattern.h"
#include "SymbolList.h"
#include "TextFile.h"
#include "Theme.h"
#include "TreeText.h"

namespace {

using symbols::Reference;

constexpr wchar_t kClassName[] = L"CbprojEditorReferences";
constexpr UINT kGoMessage = WM_APP; // after a double click the tree takes the focus once more
constexpr UINT_PTR kFilterTimer = 1;
constexpr UINT kFilterDelay     = 200; // ms after the last key
constexpr UINT kMenuGo     = 1;
constexpr UINT kMenuCopy   = 2;
constexpr UINT kMenuExpand = 3;
constexpr UINT kMenuCollapse = 4;

// Sizes at 96 DPI
constexpr int kPadding        = 4; // around the row
constexpr int kGap            = 2; // between the buttons
constexpr int kMinFilterWidth = 90;
constexpr int kMaxFilterWidth = 280;
constexpr int kItemHeight     = 20;

/// The words of the filter; a line or its file has to contain all of them.
std::vector<std::wstring> Words(std::wstring_view text)
{
    std::vector<std::wstring> words;
    for (size_t at = text.find_first_not_of(L' '); at != text.npos; at = text.find_first_not_of(L' ', at)) {
        const size_t end = std::min(text.find(L' ', at), text.size());
        words.push_back(ToLower(text.substr(at, end - at)));
        at = end;
    }
    return words;
}

bool SameFile(const ReferenceSearch::File& a, const ReferenceSearch::File& b)
{
    return a.path == b.path && a.project == b.project &&
           std::ranges::equal(a.references, b.references, [](const Reference& x, const Reference& y) {
               return x.at == y.at && x.kind == y.kind && x.certain == y.certain && x.line == y.line;
           });
}

std::wstring Count(size_t count, const wchar_t* one)
{
    return std::format(L"{} {}{}", count, one, count == 1 ? L"" : L"s");
}

/// Of the line in the tree, before its text.
std::wstring Number(const Reference& reference)
{
    return std::format(L"({}): ", reference.position.line + 1) + (reference.certain ? L"" : L"? ");
}

} // namespace

bool ReferencesView::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

bool ReferencesView::Create(HWND parent, int id, const ReferenceOptions& options)
{
    options_ = options;
    return CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, nullptr, WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           this) != nullptr;
}

LRESULT CALLBACK ReferencesView::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<ReferencesView*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<ReferencesView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT ReferencesView::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_CREATE:
        return CreateControls() ? 0 : -1;
    case WM_SIZE:
        Layout();
        return 0;
    case WM_SETFOCUS:
        SetFocus(tree_);
        return 0;
    case WM_COMMAND:
        OnCommand(LOWORD(wParam), HIWORD(wParam));
        return 0;
    case WM_TIMER:
        KillTimer(hwnd_, wParam);
        Fill();
        return 0;
    case kGoMessage:
        Notify(kGo);
        return 0;
    case WM_NOTIFY:
        return OnNotify(*reinterpret_cast<NMHDR*>(lParam));
    case WM_CONTEXTMENU:
        if (reinterpret_cast<HWND>(wParam) == tree_) {
            ShowMenu({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            return 0;
        }
        break;
    case WM_CTLCOLOREDIT:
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

bool ReferencesView::CreateControls()
{
    const auto control = [this](const wchar_t* className, const wchar_t* text, DWORD style, int id, DWORD exStyle = 0) {
        return CreateWindowExW(exStyle, className, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, hwnd_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    };
    tips_ = CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT,
                            CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hwnd_, nullptr, GetModuleHandleW(nullptr),
                            nullptr);
    if (!tips_) {
        return false;
    }
    SendMessageW(tips_, TTM_SETMAXTIPWIDTH, 0, 400);
    constexpr DWORD option = WS_TABSTOP | BS_AUTOCHECKBOX | BS_PUSHLIKE;
    constexpr DWORD button = WS_TABSTOP | BS_PUSHBUTTON;
    const struct {
        int id;
        const wchar_t* className;
        DWORD style;
        const wchar_t* text;
        const wchar_t* tip;
    } controls[]{ // in the order of the Tab key
        {kPrevious, WC_BUTTONW, button, L"\u25B2", L"Previous reference (Shift+F8)"},
        {kNext, WC_BUTTONW, button, L"\u25BC", L"Next reference (F8)"},
        {kAgain, WC_BUTTONW, button, L"\u21BB", L"Search again"},
        {kFilter, WC_EDITW, WS_TABSTOP | ES_AUTOHSCROLL, L"",
         L"Shows only the lines that contain all these words, in their text or in the name of their file"},
        {kUncertain, WC_BUTTONW, option, L"Uncertain",
         L"Also lines with a question mark: they have the name, but the type of the object before it is not known"},
        {kTexts, WC_BUTTONW, option, L"Comments", L"Also the name in comments and strings"},
        {kStatus, WC_STATICW, SS_LEFTNOWORDWRAP | SS_CENTERIMAGE | SS_NOPREFIX | SS_ENDELLIPSIS, L"", nullptr},
        {kCloseButton, WC_BUTTONW, button, L"\u00D7", L"Close (Escape)"},
    };
    for (const auto& [id, className, style, text, tip] : controls) {
        const HWND created = control(className, text, style, id, id == kFilter ? WS_EX_CLIENTEDGE : 0);
        if (!created) {
            return false;
        }
        if (tip) {
            TTTOOLINFOW info{};
            info.cbSize   = sizeof(info);
            info.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
            info.hwnd     = hwnd_;
            info.uId      = reinterpret_cast<UINT_PTR>(created);
            info.lpszText = const_cast<LPWSTR>(tip);
            SendMessageW(tips_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
        }
    }
    edit_   = GetDlgItem(hwnd_, kFilter);
    status_ = GetDlgItem(hwnd_, kStatus);
    tree_   = control(WC_TREEVIEWW, L"References",
                      WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS | TVS_FULLROWSELECT, kTree);
    if (!tree_) {
        return false;
    }
    TreeView_SetExtendedStyle(tree_, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    SendMessageW(edit_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Filter"));
    SetWindowSubclass(edit_, EditProc, 0, reinterpret_cast<DWORD_PTR>(this));
    SetWindowSubclass(tree_, TreeProc, 0, reinterpret_cast<DWORD_PTR>(this));
    AddClearButton(edit_);
    CheckDlgButton(hwnd_, kUncertain, options_.uncertain ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(hwnd_, kTexts, options_.texts ? BST_CHECKED : BST_UNCHECKED);
    SetStatus(L"Shift+Alt+F in a C++ file lists the references to the name at the caret", false);
    return true;
}

LRESULT CALLBACK ReferencesView::EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<ReferencesView*>(data);
    switch (msg) {
    case WM_GETDLGCODE:
        // Otherwise IsDialogMessageW takes Enter for a default button. Escape stays with the main window.
        if (const auto* message = reinterpret_cast<const MSG*>(lParam); message && message->wParam == VK_RETURN) {
            return DLGC_WANTMESSAGE;
        }
        break;
    case WM_KEYDOWN:
        if (wParam == VK_RETURN || wParam == VK_DOWN) {
            if (KillTimer(self.hwnd_, kFilterTimer)) {
                self.Fill();
            }
            if (wParam == VK_RETURN) {
                self.Next(true);
            } else {
                SetFocus(self.tree_);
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

LRESULT CALLBACK ReferencesView::TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    switch (msg) {
    case WM_GETDLGCODE:
        if (const auto* message = reinterpret_cast<const MSG*>(lParam); message && message->wParam == VK_RETURN) {
            return DLGC_WANTMESSAGE; // for NM_RETURN
        }
        break;
    case WM_KEYDOWN:
        if (wParam == 'C' && GetKeyState(VK_CONTROL) < 0) {
            reinterpret_cast<ReferencesView*>(data)->Copy();
            return 0;
        }
        break;
    case WM_CHAR:
        if (wParam == L'\r' || wParam == 3) { // the tree would look for an item and beep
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

void ReferencesView::Notify(int code) const
{
    SendMessageW(GetParent(hwnd_), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(hwnd_), code), reinterpret_cast<LPARAM>(hwnd_));
}

void ReferencesView::OnCommand(int id, int code)
{
    switch (id) {
    case kFilter:
        if (code == EN_CHANGE) {
            SetTimer(hwnd_, kFilterTimer, GetWindowTextLengthW(edit_) > 0 ? kFilterDelay : USER_TIMER_MINIMUM, nullptr);
        }
        break;
    case kPrevious:
    case kNext:
        Next(id == kNext);
        break;
    case kAgain:
        Notify(kRefresh);
        break;
    case kUncertain:
    case kTexts:
        options_.uncertain = IsDlgButtonChecked(hwnd_, kUncertain) == BST_CHECKED;
        options_.texts     = IsDlgButtonChecked(hwnd_, kTexts) == BST_CHECKED;
        Fill();
        Notify(kOptions);
        break;
    case kCloseButton:
        Notify(kClose);
        break;
    default:
        break;
    }
}

LRESULT ReferencesView::OnNotify(NMHDR& header)
{
    if (header.hwndFrom != tree_) {
        return 0;
    }
    switch (header.code) {
    case NM_CUSTOMDRAW:
        return OnCustomDraw(reinterpret_cast<const NMTVCUSTOMDRAW&>(header));
    case NM_DBLCLK: {
        TVHITTESTINFO hit{};
        hit.pt = {GET_X_LPARAM(GetMessagePos()), GET_Y_LPARAM(GetMessagePos())};
        ScreenToClient(tree_, &hit.pt);
        const HTREEITEM item = TreeView_HitTest(tree_, &hit);
        if (!item || std::ranges::find(lines_, item) == lines_.end()) {
            return 0; // a file opens or closes
        }
        PostMessageW(hwnd_, kGoMessage, 0, 0);
        return TRUE;
    }
    case NM_RETURN:
        if (Selected()) {
            Notify(kGo);
        } else {
            TreeView_Expand(tree_, TreeView_GetSelection(tree_), TVE_TOGGLE);
        }
        return TRUE; // no sound
    default:
        return 0;
    }
}

LRESULT ReferencesView::OnCustomDraw(const NMTVCUSTOMDRAW& draw) const
{
    const auto index = static_cast<size_t>(draw.nmcd.lItemlParam);
    switch (draw.nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT:
        return index < nodes_.size() && nodes_[index].reference ? CDRF_NOTIFYPOSTPAINT : CDRF_DODEFAULT;
    case CDDS_ITEMPOSTPAINT: {
        RECT area{};
        const auto item = reinterpret_cast<HTREEITEM>(draw.nmcd.dwItemSpec);
        if (index >= nodes_.size() || !nodes_[index].reference || !TreeView_GetItemRect(tree_, item, &area, TRUE)) {
            break;
        }
        // The text is drawn anew, unless it lies on the color of the selection or of the mouse.
        const bool plain = !(TreeView_GetItemState(tree_, item, TVIS_SELECTED) & TVIS_SELECTED) &&
                           !(draw.nmcd.uItemState & CDIS_HOT);
        const Palette& colors = Theme::Colors();
        const Reference& reference = *nodes_[index].reference;
        const bool faint    = !reference.certain || reference.kind == Reference::Kind::Text;
        const COLORREF gray = plain ? colors.grayText : CLR_NONE;
        const COLORREF text = plain && !faint ? colors.text : gray;
        if (plain) {
            FillRect(draw.nmcd.hdc, &area, Theme::Brush(colors.window));
        }
        SelectObject(draw.nmcd.hdc, reinterpret_cast<HFONT>(SendMessageW(tree_, WM_GETFONT, 0, 0))); // not the bold one of a file
        const std::wstring number = Number(reference);
        const std::wstring_view line(reference.line);
        const std::wstring_view before = line.substr(0, reference.start);
        const std::wstring_view name   = line.substr(before.size(), reference.position.length);
        DrawTreeText(draw, {{number, gray}, {before, text}, {name, RGB(0, 0, 0), true}, {line.substr(before.size() + name.size()), text}});
        break;
    }
    default:
        break;
    }
    return CDRF_DODEFAULT;
}

void ReferencesView::ShowMenu(POINT point)
{
    HTREEITEM item = nullptr;
    if (point.x == -1 && point.y == -1) { // opened with the keyboard
        item = TreeView_GetSelection(tree_);
        RECT area{};
        if (item && TreeView_GetItemRect(tree_, item, &area, TRUE)) {
            point = {area.left, area.bottom};
        } else {
            point = {};
        }
        ClientToScreen(tree_, &point);
    } else {
        TVHITTESTINFO hit{};
        hit.pt = point;
        ScreenToClient(tree_, &hit.pt);
        item = TreeView_HitTest(tree_, &hit);
        if (item) {
            TreeView_SelectItem(tree_, item);
        }
    }
    HMENU menu = CreatePopupMenu();
    const auto add = [menu](UINT id, const wchar_t* text, bool enabled) {
        AppendMenuW(menu, MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED), id, text);
    };
    add(kMenuGo, L"&Go to\tEnter", item && Selected());
    add(kMenuCopy, L"&Copy\tCtrl+C", item);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    add(kMenuExpand, L"&Expand All", !nodes_.empty());
    add(kMenuCollapse, L"C&ollapse All", !nodes_.empty());
    const auto command = static_cast<UINT>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr));
    DestroyMenu(menu);
    if (command == kMenuGo) {
        Notify(kGo);
    } else if (command == kMenuCopy) {
        Copy();
    } else if (command == kMenuExpand || command == kMenuCollapse) {
        // Of the files; the projects stay open.
        for (HTREEITEM project = TreeView_GetRoot(tree_); project; project = TreeView_GetNextSibling(tree_, project)) {
            for (HTREEITEM file = TreeView_GetChild(tree_, project); file; file = TreeView_GetNextSibling(tree_, file)) {
                TreeView_Expand(tree_, file, command == kMenuExpand ? TVE_EXPAND : TVE_COLLAPSE);
            }
        }
        if (const HTREEITEM selected = TreeView_GetSelection(tree_)) {
            TreeView_EnsureVisible(tree_, selected);
        }
    }
}

/// The selected line, or all lines of the selected file or project, each with its path.
void ReferencesView::Copy() const
{
    const HTREEITEM selected = TreeView_GetSelection(tree_);
    std::wstring text;
    for (const HTREEITEM line : lines_) {
        const HTREEITEM file = TreeView_GetParent(tree_, line);
        if (line != selected && file != selected && TreeView_GetParent(tree_, file) != selected) {
            continue;
        }
        TVITEMW item{};
        item.mask  = TVIF_PARAM;
        item.hItem = line;
        TreeView_GetItem(tree_, &item);
        const Node& node = nodes_[static_cast<size_t>(item.lParam)];
        text += std::format(L"{}({}): {}\r\n", node.file->path.wstring(), node.reference->position.line + 1, node.reference->line);
    }
    if (text.empty() || !OpenClipboard(hwnd_)) {
        return;
    }
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* target = GlobalLock(memory)) {
            CopyMemory(target, text.c_str(), bytes);
            GlobalUnlock(memory);
        }
        if (!SetClipboardData(CF_UNICODETEXT, memory)) {
            GlobalFree(memory);
        }
    }
    CloseClipboard();
}

// --- The content ---

void ReferencesView::ShowSearching(const symbols::Subject& subject, bool keep)
{
    if (!keep) {
        Clear();
        files_.clear();
        searched_ = false;
        SetWindowTextW(edit_, L"");
        KillTimer(hwnd_, kFilterTimer);
    }
    subject_ = subject;
    SetStatus(L"Searching for " + FromUtf8(subject.label) + L"...", false);
}

void ReferencesView::ShowProblem(const std::wstring& text)
{
    Clear();
    files_.clear();
    searched_ = false;
    SetStatus(text, true);
}

void ReferencesView::Show(std::vector<ReferenceSearch::File> files, bool complete)
{
    const bool same = searched_ && std::ranges::equal(files, files_, SameFile);
    complete_ = complete;
    searched_ = true;
    if (same) { // so the list does not move
        ShowCount();
        return;
    }
    std::vector<ReferenceSearch::File> before = std::exchange(files_, std::move(files));
    Fill(); // still looks into what was there
}

void ReferencesView::Clear()
{
    lines_.clear();
    SendMessageW(tree_, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(tree_);
    SendMessageW(tree_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(tree_, nullptr, TRUE);
    nodes_.clear();
}

/// Shows what the options and the filter let through. The selected line stays selected if it is still there.
void ReferencesView::Fill()
{
    if (!searched_) {
        return;
    }
    const std::optional<Selection> before = Selected();
    const std::optional<size_t> place = before ? std::optional(before->reference->at) : std::nullopt;
    Clear();
    SendMessageW(tree_, WM_SETREDRAW, FALSE, 0);
    const std::vector<std::wstring> words = Words(FilterText());
    const auto insert = [this](HTREEITEM parent, const std::wstring& text, Icon icon, Node node) {
        TVINSERTSTRUCTW data{};
        data.hParent             = parent;
        data.hInsertAfter        = TVI_LAST;
        data.item.mask           = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_PARAM | TVIF_STATE;
        data.item.stateMask      = TVIS_BOLD;
        data.item.state          = node.reference ? 0 : TVIS_BOLD;
        data.item.pszText        = const_cast<wchar_t*>(text.c_str());
        data.item.iImage         = static_cast<int>(icon);
        data.item.iSelectedImage = data.item.iImage;
        data.item.lParam         = static_cast<LPARAM>(nodes_.size());
        nodes_.push_back(node);
        return TreeView_InsertItem(tree_, &data);
    };
    symbols::Symbol kind;
    kind.kind = subject_.kind;
    const Icon symbol = symbols::IconOf(kind);

    all_ = shown_ = shownFiles_ = 0;
    HTREEITEM project = nullptr;
    const std::wstring* projectName = nullptr;
    HTREEITEM selected = nullptr;
    std::vector<HTREEITEM> parents;
    for (const ReferenceSearch::File& file : files_) {
        const std::wstring path = ToLower(file.path.native());
        HTREEITEM parent = nullptr;
        for (const Reference& reference : file.references) {
            ++all_;
            const std::wstring line = words.empty() ? std::wstring() : ToLower(reference.line);
            if ((!options_.uncertain && !reference.certain) || (!options_.texts && reference.kind == Reference::Kind::Text) ||
                !std::ranges::all_of(words, [&](const std::wstring& word) {
                    return line.find(word) != line.npos || path.find(word) != path.npos;
                })) {
                continue;
            }
            if (!parent) {
                if (!projectName || *projectName != file.project) {
                    projectName = &file.project;
                    project     = insert(TVI_ROOT, file.project.empty() ? L"Other Files" : file.project,
                                         file.project.empty() ? Icon::Folder : Icon::Project, {});
                    parents.push_back(project);
                }
                const std::wstring extension = ToLower(file.path.extension().native());
                const Icon icon = symbols::IsFormFile(file.path) ? Icon::Form : extension.starts_with(L".h") ? Icon::Header
                                                                                                             : Icon::Cpp;
                parent = insert(project, file.path.wstring(), icon, {&file, nullptr});
                parents.push_back(parent);
                ++shownFiles_;
            }
            const bool declares = reference.kind == Reference::Kind::Declaration || reference.kind == Reference::Kind::Definition;
            const HTREEITEM item = insert(parent, Number(reference) + reference.line, declares ? symbol : Icon::Reference,
                                          {&file, &reference});
            lines_.push_back(item);
            ++shown_;
            if (before && place == reference.at && before->path == file.path) {
                selected = item;
            }
        }
    }
    for (const HTREEITEM item : parents) {
        TreeView_Expand(tree_, item, TVE_EXPAND);
    }
    SendMessageW(tree_, WM_SETREDRAW, TRUE, 0);
    if (selected) {
        TreeView_SelectItem(tree_, selected);
    } else if (!parents.empty()) {
        TreeView_EnsureVisible(tree_, parents.front());
    }
    InvalidateRect(tree_, nullptr, TRUE);
    ShowCount();
}

void ReferencesView::ShowCount()
{
    std::wstring status = all_ == 0 ? std::wstring(L"No references") : Count(shown_, L"reference");
    if (all_ > shown_) {
        status += std::format(L" (+{} hidden)", all_ - shown_);
    }
    if (shownFiles_ > 0) {
        status += L" in " + Count(shownFiles_, L"file");
    }
    status += L" to " + FromUtf8(subject_.label);
    if (!complete_) { // at the front, as the end may be cut off
        status = L"Still reading files, so far: " + status;
    }
    SetStatus(status, shown_ == 0);
}

std::optional<ReferencesView::Selection> ReferencesView::Selected() const
{
    TVITEMW item{};
    item.mask  = TVIF_PARAM;
    item.hItem = TreeView_GetSelection(tree_);
    if (!item.hItem || !TreeView_GetItem(tree_, &item) || static_cast<size_t>(item.lParam) >= nodes_.size()) {
        return std::nullopt;
    }
    const Node& node = nodes_[static_cast<size_t>(item.lParam)];
    return node.reference ? std::optional(Selection{node.file->path, node.reference}) : std::nullopt;
}

void ReferencesView::Next(bool forward)
{
    if (lines_.empty()) {
        MessageBeep(MB_OK);
        return;
    }
    const HTREEITEM selected = TreeView_GetSelection(tree_);
    const auto it = std::ranges::find(lines_, selected);
    size_t next = 0;
    if (it != lines_.end()) {
        const auto place = static_cast<size_t>(it - lines_.begin());
        next = (place + (forward ? 1 : lines_.size() - 1)) % lines_.size();
    } else if (selected) { // the first line below a file or a project, or the last one before it
        const auto below = std::ranges::find_if(lines_, [&](HTREEITEM line) {
            const HTREEITEM file = TreeView_GetParent(tree_, line);
            return file == selected || TreeView_GetParent(tree_, file) == selected;
        });
        const auto place = static_cast<size_t>(below - lines_.begin()) % lines_.size();
        next = forward ? place : (place + lines_.size() - 1) % lines_.size();
    } else {
        next = forward ? 0 : lines_.size() - 1;
    }
    TreeView_SelectItem(tree_, lines_[next]);
    Notify(kGo);
}

bool ReferencesView::OnEscape()
{
    if (GetWindowTextLengthW(edit_) == 0) {
        return false;
    }
    SetWindowTextW(edit_, L"");
    return true;
}

std::wstring ReferencesView::FilterText() const
{
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(edit_)) + 1, L'\0');
    text.resize(static_cast<size_t>(GetWindowTextW(edit_, text.data(), static_cast<int>(text.size()))));
    return text;
}

void ReferencesView::SetStatus(const std::wstring& text, bool problem)
{
    problem_ = problem;
    SetWindowTextW(status_, text.c_str());
    InvalidateRect(status_, nullptr, TRUE);
}

// --- Appearance ---

void ReferencesView::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    for (int id = kPrevious; id <= kTree; ++id) {
        SendDlgItemMessageW(hwnd_, id, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    TreeView_SetItemHeight(tree_, std::max(Scale(kItemHeight), RowHeight() - Scale(4)));
    Layout();
}

void ReferencesView::SetIcons(HIMAGELIST icons)
{
    TreeView_SetImageList(tree_, icons, TVSIL_NORMAL);
}

void ReferencesView::ApplyTheme()
{
    for (int id = kPrevious; id <= kTree; ++id) {
        Theme::ApplyToControl(GetDlgItem(hwnd_, id));
    }
    Theme::ApplyToControl(tips_);
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void ReferencesView::Move(const RECT& area)
{
    MoveWindow(hwnd_, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top),
               TRUE);
}

int ReferencesView::RowHeight() const
{
    TEXTMETRICW metrics{};
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    return metrics.tmHeight + Scale(8);
}

/// Of the caption of a button.
int ReferencesView::TextWidth(int id) const
{
    wchar_t text[40]{};
    const int length = GetDlgItemTextW(hwnd_, id, text, ARRAYSIZE(text));
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    SIZE size{};
    GetTextExtentPoint32W(dc, text, length, &size);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    return size.cx;
}

/// One row: previous and next, again, filter, options, status, close; below it the tree.
void ReferencesView::Layout()
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int pad    = Scale(kPadding);
    const int gap    = Scale(kGap);
    const int height = RowHeight(); // the buttons are square
    int x = pad;
    const auto place = [&](int id, int width) {
        MoveWindow(GetDlgItem(hwnd_, id), x, pad, std::max(0, width), height, TRUE);
        x += width + gap;
    };
    place(kPrevious, height);
    place(kNext, height);
    place(kAgain, height);
    x += gap;
    const int options = TextWidth(kUncertain) + TextWidth(kTexts) + 2 * Scale(16) + 3 * gap;
    const int rest    = client.right - x - pad - options - height;
    place(kFilter, std::clamp(rest / 3, Scale(kMinFilterWidth), Scale(kMaxFilterWidth)));
    x += gap;
    place(kUncertain, TextWidth(kUncertain) + Scale(16));
    place(kTexts, TextWidth(kTexts) + Scale(16));
    x += 3 * gap;
    const int close = std::max<int>(x, client.right - pad - height);
    place(kStatus, close - x - 2 * gap);
    x = close;
    place(kCloseButton, height);
    const int top = height + 2 * pad;
    MoveWindow(tree_, 0, top, client.right, std::max<int>(0, client.bottom - top), TRUE);
}
