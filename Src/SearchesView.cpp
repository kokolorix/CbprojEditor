#include "SearchesView.h"

#include <windowsx.h>

#include <algorithm>
#include <format>
#include <system_error>
#include <utility>

#include "Icons.h"
#include "Theme.h"
#include "Xml.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorSearchesView";
constexpr wchar_t kTitle[]     = L"Saved Searches";
constexpr UINT kRenameMessage  = WM_APP; // the tree must not be built again while it tells about the new name
constexpr UINT kRunMessage     = WM_APP + 1; // after a double click the tree takes the focus once more
constexpr UINT_PTR kDragTimer  = 1;
constexpr UINT kDragInterval   = 100; // ms; the tree scrolls by one line each time
constexpr int kDetailLines     = 5;

// Sizes at 96 DPI
constexpr int kPadding    = 4;
constexpr int kItemHeight = 20;

std::wstring Now()
{
    SYSTEMTIME time{};
    GetLocalTime(&time);
    return std::format(L"{:04}-{:02}-{:02} {:02}:{:02}:{:02}", time.wYear, time.wMonth, time.wDay, time.wHour,
                       time.wMinute, time.wSecond);
}

Icon IconOf(const SearchParameters* search)
{
    return !search ? Icon::Folder : search->filesystem ? Icon::Find : Icon::Project;
}

} // namespace

bool SearchesView::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

bool SearchesView::Create(HWND parent, int id, std::filesystem::path file, Owner& owner)
{
    owner_ = &owner;
    file_  = std::move(file);
    return CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, nullptr, WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           this) != nullptr;
}

LRESULT CALLBACK SearchesView::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<SearchesView*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<SearchesView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT SearchesView::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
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
        if (LOWORD(wParam) == kSave && HIWORD(wParam) == BN_CLICKED) {
            SaveCurrent();
        }
        return 0;
    case kRenameMessage:
        if (const unsigned id = std::exchange(renamed_, 0)) {
            Change([this, id] { return searches_.Rename(id, newName_); }, id);
        }
        return 0;
    case kRunMessage:
        RunSelected();
        return 0;
    case WM_NOTIFY:
        return OnNotify(*reinterpret_cast<NMHDR*>(lParam));
    case WM_CONTEXTMENU:
        if (reinterpret_cast<HWND>(wParam) == tree_) {
            OnContextMenu({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            return 0;
        }
        break;
    case WM_MOUSEMOVE:
    case WM_TIMER:
        if (dragged_) {
            Drag();
        }
        return 0;
    case WM_LBUTTONUP:
        if (const unsigned id = dragged_) {
            HTREEITEM item = nullptr;
            const std::optional<unsigned> folder = DropFolderAt({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}, item);
            ReleaseCapture();
            if (const RecentSearch* recent = folder ? searches_.FindRecent(id) : nullptr) {
                SearchEntry entry{.name = SearchTitle(recent->search), .search = recent->search};
                const unsigned added = entry.id;
                Change([&] { return searches_.Add(std::move(entry), *folder) != 0; }, added);
            } else if (folder) {
                Change([&] { return searches_.Move(id, *folder); }, id);
            }
        }
        return 0;
    case WM_CAPTURECHANGED:
        FinishDrop();
        return 0;
    case WM_CTLCOLOREDIT: // the name while it is typed
        return Theme::ColorText(wParam);
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        const Palette& colors = Theme::Colors();
        SetTextColor(reinterpret_cast<HDC>(wParam), colors.faceText);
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

bool SearchesView::CreateControls()
{
    const auto control = [this](const wchar_t* className, const wchar_t* text, DWORD style, int id) {
        return CreateWindowExW(0, className, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, hwnd_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    };
    // In the order of the Tab key.
    const HWND save = control(WC_BUTTONW, L"Save Current Search", WS_TABSTOP | WS_DISABLED | BS_PUSHBUTTON, kSave);
    tree_ = control(WC_TREEVIEWW, kTitle,
                    WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS | TVS_FULLROWSELECT |
                        TVS_EDITLABELS | TVS_INFOTIP,
                    kTree);
    const HWND details = control(WC_STATICW, L"", SS_LEFT | SS_NOPREFIX | SS_EDITCONTROL, kDetails);
    if (!save || !tree_ || !details) {
        return false;
    }
    TreeView_SetExtendedStyle(tree_, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    SetWindowSubclass(tree_, TreeProc, 0, reinterpret_cast<DWORD_PTR>(this));
    return true;
}

LRESULT CALLBACK SearchesView::TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR)
{
    switch (msg) {
    case WM_GETDLGCODE:
        if (const auto* message = reinterpret_cast<const MSG*>(lParam); message && message->wParam == VK_RETURN) {
            return DLGC_WANTMESSAGE; // for NM_RETURN
        }
        break;
    case WM_CHAR:
        if (wParam == L'\r') { // the tree would look for an item and beep
            return 0;
        }
        break;
    case WM_CTLCOLOREDIT: // the name while it is typed
        return Theme::ColorText(wParam);
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, TreeProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

/// The field for a name. Otherwise IsDialogMessageW takes Enter and Escape for the buttons of a dialog.
LRESULT CALLBACK SearchesView::LabelProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR)
{
    if (msg == WM_GETDLGCODE) {
        return DLGC_WANTALLKEYS;
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, LabelProc, id);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void SearchesView::Show(bool show)
{
    if (show) {
        Reload();
        const Node* selected = Selected();
        Rebuild(selected ? selected->id : 0); // also since a day may have passed
    }
    ShowWindow(hwnd_, show ? SW_SHOWNA : SW_HIDE);
}

void SearchesView::Move(const RECT& area)
{
    MoveWindow(hwnd_, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top),
               TRUE);
}

void SearchesView::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    for (int id = kSave; id <= kDetails; ++id) {
        SendDlgItemMessageW(hwnd_, id, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    TreeView_SetItemHeight(tree_, Scale(kItemHeight));
    Layout();
}

void SearchesView::SetIcons(HIMAGELIST icons)
{
    TreeView_SetImageList(tree_, icons, TVSIL_NORMAL);
}

void SearchesView::ApplyTheme()
{
    for (int id = kSave; id <= kDetails; ++id) {
        Theme::ApplyToControl(GetDlgItem(hwnd_, id));
    }
    InvalidateRect(hwnd_, nullptr, TRUE);
}

/// The button, the tree and the details.
void SearchesView::Layout()
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    TEXTMETRICW metrics{};
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);

    const int pad     = Scale(kPadding);
    const int button  = metrics.tmHeight + Scale(8);
    const int details = kDetailLines * metrics.tmHeight;
    const auto move = [this](int id, int x, int y, int w, int h) {
        MoveWindow(GetDlgItem(hwnd_, id), x, y, std::max(0, w), std::max(0, h), TRUE);
    };
    move(kSave, pad, pad, client.right - 2 * pad, button);
    const int top    = button + 2 * pad;
    const int bottom = std::max<int>(top, client.bottom - details - 2 * pad);
    move(kTree, 0, top, client.right, bottom - top);
    move(kDetails, pad, bottom + pad, client.right - 2 * pad, details);
}

// --- The file ---

/// If it is another one than the last time.
void SearchesView::Reload()
{
    std::error_code error;
    const auto time = std::filesystem::last_write_time(file_, error);
    if (error || time == fileTime_) { // without a file everything stays, and comes back with the next change
        return;
    }
    fileTime_ = time;
    try {
        SavedSearches searches = SavedSearches::Read(file_);
        searches.KeepIds(searches_); // what the user is working on may be known by its ID only
        searches_ = std::move(searches);
        problem_.clear();
    } catch (const xml::Error& problem) {
        searches_ = {};
        problem_  = problem.Message();
    }
}

bool SearchesView::Save()
{
    const std::wstring problem = searches_.Write(file_);
    std::error_code error;
    const auto time = std::filesystem::last_write_time(file_, error);
    if (!error) {
        fileTime_ = time;
    }
    if (!problem.empty()) {
        Ask(L"Cannot save the searches.\n\n" + problem, MB_OK | MB_ICONERROR);
    }
    return problem.empty();
}

/// Changes what is in the file now, which another window may have changed; an entry that is gone then stays so.
///
/// @param select  The ID of the entry to select afterwards.
bool SearchesView::Change(const std::function<bool()>& change, unsigned select)
{
    Reload();
    if (!problem_.empty()) {
        Ask(L"The saved searches cannot be read, so they are not changed.\n\n" + file_.wstring() + L"\n" + problem_,
            MB_OK | MB_ICONERROR);
        return false;
    }
    const bool changed = change();
    const bool saved   = changed && Save();
    Rebuild(select);
    if (!changed) {
        Ask(L"This is no longer there, since another window has changed the saved searches.", MB_OK | MB_ICONINFORMATION);
    }
    return saved;
}

bool SearchesView::AddRecent(const SearchParameters& search)
{
    if (busy_ || dragged_ || renamed_ || TreeView_GetEditControl(tree_)) {
        return false;
    }
    Reload();
    if (problem_.empty() && searches_.AddRecent(search, Now())) {
        static_cast<void>(searches_.Write(file_)); // without a word, since the user has not asked for it
        std::error_code error;
        if (const auto time = std::filesystem::last_write_time(file_, error); !error) {
            fileTime_ = time;
        }
        if (IsWindowVisible(hwnd_)) {
            const Node* selected = Selected();
            Rebuild(selected ? selected->id : 0);
        }
    }
    return true;
}

// --- The tree ---

const SearchesView::Node* SearchesView::NodeOf(HTREEITEM item) const
{
    TVITEMW data{};
    data.mask  = TVIF_PARAM;
    data.hItem = item;
    return item && TreeView_GetItem(tree_, &data) ? &nodes_[static_cast<size_t>(data.lParam)] : nullptr;
}

/// Of the saved searches and folders and of the automatically saved ones; null if there is none.
HTREEITEM SearchesView::ItemOf(unsigned id) const
{
    const auto find = [this, id](const auto& self, HTREEITEM item) -> HTREEITEM {
        for (; item; item = TreeView_GetNextSibling(tree_, item)) {
            if (NodeOf(item)->id == id) {
                return item;
            }
            if (const HTREEITEM below = self(self, TreeView_GetChild(tree_, item))) {
                return below;
            }
        }
        return nullptr;
    };
    return id ? find(find, TreeView_GetRoot(tree_)) : nullptr;
}

void SearchesView::Rebuild(unsigned select)
{
    const Node* selected   = Selected();
    const std::wstring key = selected && !select ? selected->key : std::wstring(); // of a day, which has no ID
    building_ = true;
    SendMessageW(tree_, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(tree_);
    nodes_.clear();

    if (!problem_.empty()) {
        Insert(TVI_ROOT, Kind::Note, L"The saved searches cannot be read: " + problem_, 0);
    } else {
        const std::vector<RecentSearch>& recent = searches_.Recent();
        const HTREEITEM autoSaved = Insert(TVI_ROOT, Kind::AutoSaved, L"Auto-saved", 0, !recent.empty());
        const std::wstring today  = Now();
        HTREEITEM day = nullptr;
        std::wstring dayName;
        for (const RecentSearch& search : recent) {
            if (std::wstring name = SearchDay(search.time, today); !day || name != dayName) {
                day     = Insert(autoSaved, Kind::Day, name, 0, true);
                dayName = std::move(name);
            }
            Insert(day, Kind::Recent, SearchTitle(search.search), search.id);
        }
        InsertEntries(TVI_ROOT, searches_.Root().children);
    }

    HTREEITEM item = ItemOf(select);
    if (!item && !key.empty()) {
        const auto find = [this, &key](const auto& self, HTREEITEM from) -> HTREEITEM {
            for (; from; from = TreeView_GetNextSibling(tree_, from)) {
                if (NodeOf(from)->key == key) {
                    return from;
                }
                if (const HTREEITEM below = self(self, TreeView_GetChild(tree_, from))) {
                    return below;
                }
            }
            return nullptr;
        };
        item = find(find, TreeView_GetRoot(tree_));
    }
    building_ = false;
    TreeView_SelectItem(tree_, item ? item : TreeView_GetRoot(tree_)); // opens the folders above it
    SendMessageW(tree_, WM_SETREDRAW, TRUE, 0);
    if (item) {
        TreeView_EnsureVisible(tree_, item);
    }
    InvalidateRect(tree_, nullptr, TRUE);
    ShowDetails();
}

HTREEITEM SearchesView::Insert(HTREEITEM parent, Kind kind, const std::wstring& text, unsigned id, bool hasChildren)
{
    const Node* above = parent == TVI_ROOT ? nullptr : NodeOf(parent);
    Node node{kind, id, (above ? above->key : std::wstring()) + L"\n" + std::to_wstring(static_cast<int>(kind)) + text};
    const bool expanded = kind == Kind::Day ? opened_.contains(node.key) : !closed_.contains(node.key);
    const int icon = kind == Kind::Note ? I_IMAGENONE : static_cast<int>(IconOf(SearchOf(&node)));
    nodes_.push_back(std::move(node));

    TVINSERTSTRUCTW insert{};
    insert.hParent      = parent;
    insert.hInsertAfter = TVI_LAST;
    TVITEMEXW& item     = insert.itemex;
    item.mask           = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_STATE | TVIF_CHILDREN;
    item.pszText        = const_cast<wchar_t*>(text.c_str());
    item.lParam         = static_cast<LPARAM>(nodes_.size() - 1);
    item.iImage         = icon;
    item.iSelectedImage = icon;
    item.stateMask      = TVIS_EXPANDED;
    item.state          = hasChildren && expanded ? TVIS_EXPANDED : 0;
    item.cChildren      = hasChildren;
    return TreeView_InsertItem(tree_, &insert);
}

void SearchesView::InsertEntries(HTREEITEM parent, const std::vector<SearchEntry>& entries)
{
    for (const SearchEntry& entry : entries) {
        const HTREEITEM item = Insert(parent, entry.folder ? Kind::Folder : Kind::Search, entry.name, entry.id,
                                      !entry.children.empty());
        InsertEntries(item, entry.children);
    }
}

void SearchesView::ExpandAll(bool expand)
{
    const auto apply = [this, expand](const auto& self, HTREEITEM item) -> void {
        for (; item; item = TreeView_GetNextSibling(tree_, item)) {
            self(self, TreeView_GetChild(tree_, item));
            TreeView_Expand(tree_, item, expand ? TVE_EXPAND : TVE_COLLAPSE);
        }
    };
    apply(apply, TreeView_GetRoot(tree_));
    // The tree tells only about the first time that an item expands.
    closed_.clear();
    opened_.clear();
    for (const Node& node : nodes_) {
        if (expand && node.kind == Kind::Day) {
            opened_.insert(node.key);
        } else if (!expand && (node.kind == Kind::Folder || node.kind == Kind::AutoSaved)) {
            closed_.insert(node.key);
        }
    }
}

/// Of a saved search or an automatically saved one, otherwise null.
const SearchParameters* SearchesView::SearchOf(const Node* node) const
{
    if (!node) {
        return nullptr;
    }
    if (node->kind == Kind::Recent) {
        const RecentSearch* recent = searches_.FindRecent(node->id);
        return recent ? &recent->search : nullptr;
    }
    const SearchEntry* entry = node->kind == Kind::Search ? searches_.Find(node->id) : nullptr;
    return entry ? &entry->search : nullptr;
}

/// Where something new goes.
unsigned SearchesView::SelectedFolder() const
{
    const Node* node = Selected();
    return searches_.FolderOf(node ? node->id : 0).id;
}

void SearchesView::ShowDetails()
{
    const SearchParameters* search = SearchOf(Selected());
    SetDlgItemTextW(hwnd_, kDetails, search ? SearchDetails(*search).c_str() : L"");
}

// --- Commands ---

int SearchesView::Ask(const std::wstring& text, UINT flags)
{
    const bool before = std::exchange(busy_, true);
    const int answer  = MessageBoxW(GetAncestor(hwnd_, GA_ROOT), text.c_str(), kTitle, flags);
    busy_ = before;
    return answer;
}

void SearchesView::SetCurrent(std::optional<SearchParameters> search)
{
    current_ = std::move(search);
    EnableWindow(GetDlgItem(hwnd_, kSave), current_.has_value());
}

void SearchesView::SaveCurrent()
{
    if (current_) {
        AddAndName({.name = SearchTitle(*current_), .search = *current_}, SelectedFolder());
    }
}

/// The user can type another name at once; without one the entry keeps the first.
void SearchesView::AddAndName(SearchEntry entry, unsigned folder)
{
    const unsigned id = entry.id;
    if (Change([&] { return searches_.Add(std::move(entry), folder) != 0; }, id)) {
        SetFocus(tree_); // the tree edits only then
        RenameSelected();
    }
}

void SearchesView::NewFolder()
{
    AddAndName({.name = L"New Folder", .folder = true}, SelectedFolder());
}

/// Takes the selected one of those that were saved automatically over to the others.
void SearchesView::SaveRecent()
{
    if (const SearchParameters* search = SearchOf(Selected())) {
        AddAndName({.name = SearchTitle(*search), .search = *search}, searches_.Root().id);
    }
}

void SearchesView::ReplaceSelected()
{
    const Node* node = Selected();
    if (current_ && node && node->kind == Kind::Search) {
        const unsigned id = node->id;
        Change([this, id] { return searches_.Replace(id, *current_); }, id);
    }
}

void SearchesView::RunSelected()
{
    if (const SearchParameters* search = SearchOf(Selected())) {
        owner_->OnRunSearch(SearchParameters(*search)); // a copy, since the searches may change meanwhile
    }
}

void SearchesView::RenameSelected() const
{
    TreeView_EditLabel(tree_, TreeView_GetSelection(tree_));
}

/// What is saved by itself goes without a question, unless it is all of it.
void SearchesView::DeleteSelected()
{
    const HTREEITEM item = TreeView_GetSelection(tree_);
    const Node* found    = NodeOf(item);
    if (!found || found->kind == Kind::Note) {
        return;
    }
    const Node node = *found; // the tree is built again
    if (node.kind == Kind::AutoSaved) {
        if (!searches_.Recent().empty() &&
            Ask(L"Delete all automatically saved searches?", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) {
            Change([this] {
                searches_.ClearRecent();
                return true;
            });
        }
        return;
    }
    // Then the next one is selected, so that several can go one after the other.
    HTREEITEM next = TreeView_GetNextSibling(tree_, item);
    if (!next) {
        next = TreeView_GetPrevSibling(tree_, item);
    }
    if (!next) {
        next = TreeView_GetParent(tree_, item);
    }
    const Node* neighbor  = NodeOf(next);
    const unsigned select = neighbor ? neighbor->id : 0;
    if (node.kind == Kind::Day) {
        std::vector<unsigned> ids;
        for (HTREEITEM child = TreeView_GetChild(tree_, item); child; child = TreeView_GetNextSibling(tree_, child)) {
            ids.push_back(NodeOf(child)->id);
        }
        Change([this, &ids] {
            return std::ranges::count_if(ids, [this](unsigned id) { return searches_.Remove(id); }) > 0;
        });
        return;
    }
    if (const SearchEntry* entry = searches_.Find(node.id)) {
        const std::wstring question =
            L"Delete " + std::wstring(!entry->folder             ? L"the search"
                                      : entry->children.empty() ? L"the folder"
                                                                : L"the folder and everything in it:") +
            L" \"" + entry->name + L"\"?";
        if (Ask(question, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) {
            return;
        }
    }
    Change([this, &node] { return searches_.Remove(node.id); }, select);
}

void SearchesView::OnContextMenu(POINT point)
{
    HTREEITEM item = TreeView_GetSelection(tree_);
    if (point.x == -1 && point.y == -1) { // opened with the keyboard
        RECT area{};
        if (item) {
            TreeView_GetItemRect(tree_, item, &area, TRUE);
        }
        point = {area.left, area.bottom};
        ClientToScreen(tree_, &point);
    } else {
        TVHITTESTINFO hit{};
        hit.pt = point;
        ScreenToClient(tree_, &hit.pt);
        item = TreeView_HitTest(tree_, &hit);
        TreeView_SelectItem(tree_, item); // none beside the entries, so that something new goes to the top level
    }
    const Node* node  = NodeOf(item);
    const Kind kind   = node ? node->kind : Kind::Note;
    const bool search = kind == Kind::Search || kind == Kind::Recent;
    const bool usable = problem_.empty();

    enum : UINT { kRun = 1, kSaveThis, kReplace, kSaveHere, kNewFolder, kRename, kDelete };
    HMENU menu = CreatePopupMenu();
    const auto add = [menu](UINT id, const wchar_t* text, bool enabled = true) {
        AppendMenuW(menu, MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED), id, text);
    };
    const auto separator = [menu] { AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); };
    if (search) {
        add(kRun, L"&Search\tEnter");
        SetMenuDefaultItem(menu, kRun, FALSE);
        if (kind == Kind::Recent) {
            add(kSaveThis, L"S&ave...");
        } else {
            add(kReplace, L"Rep&lace with the Current Search", current_.has_value());
        }
        separator();
    }
    add(kSaveHere, L"Save &Current Search...", usable && current_.has_value());
    add(kNewFolder, L"New &Folder...", usable);
    separator();
    add(kRename, L"&Rename\tF2", kind == Kind::Search || kind == Kind::Folder);
    add(kDelete, kind == Kind::AutoSaved || kind == Kind::Day ? L"&Delete All\tDel" : L"&Delete\tDel",
        node && kind != Kind::Note);
    busy_ = true;
    const auto command = static_cast<UINT>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, point.x, point.y, 0, hwnd_, nullptr));
    busy_ = false;
    DestroyMenu(menu);
    switch (command) {
    case kRun:
        RunSelected();
        break;
    case kSaveThis:
        SaveRecent();
        break;
    case kReplace:
        ReplaceSelected();
        break;
    case kSaveHere:
        SaveCurrent();
        break;
    case kNewFolder:
        NewFolder();
        break;
    case kRename:
        RenameSelected();
        break;
    case kDelete:
        DeleteSelected();
        break;
    default:
        break;
    }
}

LRESULT SearchesView::OnNotify(NMHDR& header)
{
    if (header.hwndFrom != tree_) {
        return 0;
    }
    switch (header.code) {
    case TVN_SELCHANGEDW:
        if (!building_) {
            ShowDetails();
        }
        return 0;
    case TVN_ITEMEXPANDEDW:
        if (const auto& change = reinterpret_cast<const NMTREEVIEWW&>(header); !building_) {
            const Node& node = nodes_[static_cast<size_t>(change.itemNew.lParam)];
            const bool open  = change.action & TVE_EXPAND;
            std::set<std::wstring>& keys = node.kind == Kind::Day ? opened_ : closed_;
            if (open == (node.kind == Kind::Day)) {
                keys.insert(node.key);
            } else {
                keys.erase(node.key);
            }
        }
        return 0;
    case TVN_GETINFOTIPW: {
        auto& tip = reinterpret_cast<NMTVGETINFOTIPW&>(header);
        const Node& node = nodes_[static_cast<size_t>(tip.lParam)];
        if (const SearchParameters* search = SearchOf(&node); search && tip.cchTextMax > 0) {
            std::wstring text = SearchDetails(*search);
            if (const RecentSearch* recent = searches_.FindRecent(node.id)) {
                text += L"\r\n" + recent->time;
            }
            wcsncpy_s(tip.pszText, static_cast<size_t>(tip.cchTextMax), text.c_str(), _TRUNCATE);
        }
        return 0;
    }
    case TVN_BEGINLABELEDITW: {
        const Node* node = NodeOf(reinterpret_cast<const NMTVDISPINFOW&>(header).item.hItem);
        if (!node || (node->kind != Kind::Folder && node->kind != Kind::Search)) {
            return TRUE; // not possible
        }
        if (const HWND edit = TreeView_GetEditControl(tree_)) {
            SetWindowSubclass(edit, LabelProc, 0, 0);
            Theme::ApplyToControl(edit);
        }
        return FALSE;
    }
    case TVN_ENDLABELEDITW: {
        const TVITEMW& item = reinterpret_cast<const NMTVDISPINFOW&>(header).item;
        const Node* node    = NodeOf(item.hItem);
        const std::wstring text = item.pszText ? item.pszText : L"";
        const size_t first      = text.find_first_not_of(L" \t");
        if (node && first != std::wstring::npos) {
            renamed_ = node->id;
            newName_ = text.substr(first, text.find_last_not_of(L" \t") - first + 1);
            PostMessageW(hwnd_, kRenameMessage, 0, 0);
        }
        return FALSE; // the tree is built again with it
    }
    case TVN_BEGINDRAGW:
        StartDrop(reinterpret_cast<const NMTREEVIEWW&>(header).itemNew.hItem);
        return 0;
    case TVN_KEYDOWN:
        if (const WORD key = reinterpret_cast<const NMTVKEYDOWN&>(header).wVKey; key == VK_F2) {
            RenameSelected();
        } else if (key == VK_DELETE) {
            DeleteSelected();
        }
        return 0;
    case NM_DBLCLK: {
        TVHITTESTINFO hit{};
        hit.pt = {GET_X_LPARAM(GetMessagePos()), GET_Y_LPARAM(GetMessagePos())};
        ScreenToClient(tree_, &hit.pt);
        if (!SearchOf(NodeOf(TreeView_HitTest(tree_, &hit)))) {
            return 0; // a folder opens or closes
        }
        PostMessageW(hwnd_, kRunMessage, 0, 0);
        return TRUE;
    }
    case NM_RETURN:
        if (SearchOf(Selected())) {
            RunSelected();
        } else {
            TreeView_Expand(tree_, TreeView_GetSelection(tree_), TVE_TOGGLE);
        }
        return TRUE; // no sound
    default:
        return 0;
    }
}

// --- Dragging ---

void SearchesView::StartDrop(HTREEITEM item)
{
    const Node* node = NodeOf(item);
    if (!node || node->id == 0) {
        return;
    }
    TreeView_SelectItem(tree_, item);
    dragged_ = node->id;
    SendMessageW(TreeView_GetToolTips(tree_), TTM_ACTIVATE, FALSE, 0);
    SetCapture(hwnd_);
    SetTimer(hwnd_, kDragTimer, kDragInterval, nullptr);
}

/// The ID of the folder where the entry would go: the one under the mouse or that of the search there, and the root
/// below the last entry. Nothing if it cannot go there or is there already.
///
/// @param point  In this window.
/// @param item   Set to the item under the mouse if it is to be marked, otherwise to null.
std::optional<unsigned> SearchesView::DropFolderAt(POINT point, HTREEITEM& item) const
{
    item = nullptr;
    MapWindowPoints(hwnd_, tree_, &point, 1);
    RECT client{};
    GetClientRect(tree_, &client);
    if (!PtInRect(&client, point)) {
        return std::nullopt;
    }
    TVHITTESTINFO hit{};
    hit.pt = point;
    const HTREEITEM under = TreeView_HitTest(tree_, &hit);
    const Node* node      = NodeOf(under);
    if (node && node->kind != Kind::Folder && node->kind != Kind::Search) {
        return std::nullopt;
    }
    const unsigned folder = searches_.FolderOf(node ? node->id : 0).id;
    if (!searches_.FindRecent(dragged_) && !searches_.CanMove(dragged_, folder)) {
        return std::nullopt;
    }
    item = under;
    return folder;
}

/// Marks where the entry would go. Near the edges the tree scrolls.
void SearchesView::Drag()
{
    POINT point{};
    GetCursorPos(&point);
    ScreenToClient(tree_, &point);
    RECT client{};
    GetClientRect(tree_, &client);
    const int edge = TreeView_GetItemHeight(tree_) / 2;
    if (point.y < edge) {
        SendMessageW(tree_, WM_VSCROLL, SB_LINEUP, 0);
    } else if (point.y >= client.bottom - edge) {
        SendMessageW(tree_, WM_VSCROLL, SB_LINEDOWN, 0);
    }
    MapWindowPoints(tree_, hwnd_, &point, 1);
    HTREEITEM item = nullptr;
    const bool possible = DropFolderAt(point, item).has_value();
    if (TreeView_GetDropHilight(tree_) != item) {
        TreeView_SelectDropTarget(tree_, item);
    }
    SetCursor(LoadCursorW(nullptr, possible ? IDC_ARROW : IDC_NO));
}

bool SearchesView::CancelDrop()
{
    if (!dragged_) {
        return false;
    }
    ReleaseCapture();
    return true;
}

/// After the mouse is released or belongs to another window.
void SearchesView::FinishDrop()
{
    if (std::exchange(dragged_, 0)) {
        KillTimer(hwnd_, kDragTimer);
        TreeView_SelectDropTarget(tree_, nullptr);
        SendMessageW(TreeView_GetToolTips(tree_), TTM_ACTIVATE, TRUE, 0);
    }
}
