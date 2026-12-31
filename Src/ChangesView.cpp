#include "ChangesView.h"

#include <windowsx.h>

#include <algorithm>
#include <map>
#include <utility>

#include "Icons.h"
#include "ProjectTree.h"
#include "Theme.h"
#include "resource.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorChanges";
constexpr int kItemHeight = 20; // at 96 DPI

struct Button {
    int id; ///< 0 for a separator.
    Icon icon;
    const wchar_t* text;
    bool check = false; ///< It stays pressed.
};

constexpr Button kButtons[]{
    {IDM_SVN_REFRESH, Icon::Reload, L"Refresh"},
    {0, Icon::Count, nullptr},
    {IDM_SVN_COMMIT, Icon::Commit, L"Commit the working copy"},
    {IDM_SVN_UPDATE, Icon::UpdateCopy, L"Update the working copy"},
    {0, Icon::Count, nullptr},
    {IDM_SVN_ITEM_DIFF, Icon::Differences, L"Show the differences (double-click)"},
    {IDM_SVN_ITEM_LOG, Icon::History, L"Show the log"},
    {IDM_SVN_ITEM_REVERT, Icon::Revert, L"Revert the selection"},
    {0, Icon::Count, nullptr},
    {IDM_SVN_CHECK, Icon::Find, L"Check for modifications, also on the server"},
    {0, Icon::Count, nullptr},
    {IDM_SVN_UNVERSIONED, Icon::Unversioned, L"Show the files that are not versioned", true},
    {IDM_SVN_IGNORED, Icon::Ignored, L"Show the ignored files", true},
};

struct Less {
    bool operator()(const std::wstring& a, const std::wstring& b) const { return _wcsicmp(a.c_str(), b.c_str()) < 0; }
};

} // namespace

bool ChangesView::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

bool ChangesView::Create(HWND parent, int id, Owner& owner)
{
    owner_ = &owner;
    return CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, nullptr, WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           this) != nullptr;
}

bool ChangesView::CreateControls()
{
    const auto control = [this](const wchar_t* className, const wchar_t* text, DWORD style, int id) {
        return CreateWindowExW(0, className, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, hwnd_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    };
    toolbar_ = control(TOOLBARCLASSNAMEW, nullptr,
                       TBSTYLE_FLAT | TBSTYLE_LIST | TBSTYLE_TOOLTIPS | CCS_NODIVIDER | CCS_NOPARENTALIGN | CCS_NORESIZE,
                       kToolbar);
    tree_ = control(WC_TREEVIEWW, L"Pending Changes",
                    WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS | TVS_FULLROWSELECT | TVS_INFOTIP |
                        TVS_DISABLEDRAGDROP,
                    kTree);
    if (!toolbar_ || !tree_) {
        return false;
    }
    TreeView_SetExtendedStyle(tree_, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    SetWindowSubclass(tree_, TreeProc, 0, reinterpret_cast<DWORD_PTR>(this));

    SendMessageW(toolbar_, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    SendMessageW(toolbar_, TB_SETEXTENDEDSTYLE, 0, TBSTYLE_EX_MIXEDBUTTONS); // the texts are the tooltips
    TBBUTTON buttons[ARRAYSIZE(kButtons)]{};
    for (size_t i = 0; i < ARRAYSIZE(kButtons); ++i) {
        const bool separator = kButtons[i].id == 0;
        buttons[i].iBitmap   = separator ? 0 : static_cast<int>(kButtons[i].icon);
        buttons[i].idCommand = kButtons[i].id;
        buttons[i].fsStyle   = separator ? BTNS_SEP : static_cast<BYTE>(BTNS_AUTOSIZE | (kButtons[i].check ? BTNS_CHECK : 0));
        buttons[i].iString   = reinterpret_cast<INT_PTR>(kButtons[i].text);
    }
    return SendMessageW(toolbar_, TB_ADDBUTTONSW, ARRAYSIZE(buttons), reinterpret_cast<LPARAM>(buttons)) != FALSE;
}

LRESULT CALLBACK ChangesView::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<ChangesView*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<ChangesView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT ChangesView::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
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
        if (reinterpret_cast<HWND>(lParam) == toolbar_) {
            owner_->OnChangesCommand(LOWORD(wParam));
        }
        return 0;
    case WM_NOTIFY:
        return OnNotify(*reinterpret_cast<NMHDR*>(lParam));
    case WM_CONTEXTMENU:
        if (reinterpret_cast<HWND>(wParam) == tree_) {
            OnContextMenu({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            return 0;
        }
        break;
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

LRESULT CALLBACK ChangesView::TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR)
{
    switch (msg) {
    case WM_GETDLGCODE:
        if (const auto* message = reinterpret_cast<const MSG*>(lParam); message && message->wParam == VK_RETURN) {
            return DLGC_WANTMESSAGE; // for NM_RETURN
        }
        break;
    case WM_CHAR:
        if (wParam == L'\r' || wParam == L'\x04') { // Ctrl+D // the tree would look for an item and beep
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

LRESULT ChangesView::OnNotify(NMHDR& header)
{
    if (header.hwndFrom == toolbar_ && header.code == NM_CUSTOMDRAW) {
        LRESULT result = 0;
        return Theme::DrawToolbar(reinterpret_cast<LPARAM>(&header), result) ? result : CDRF_DODEFAULT;
    }
    if (header.hwndFrom != tree_) {
        return 0;
    }
    switch (header.code) {
    case TVN_SELCHANGEDW:
        if (!building_) {
            UpdateButtons();
        }
        return 0;
    case TVN_GETINFOTIPW: {
        auto& tip = reinterpret_cast<NMTVGETINFOTIPW&>(header);
        if (const Node* node = NodeOf(tip.hItem); node && node->copy != kNone && tip.cchTextMax > 0) {
            std::wstring text = PathOf(*node).native();
            if (node->state != vc::State::Normal) {
                text += std::wstring(L"\r\n") + vc::Text(node->state);
            }
            lstrcpynW(tip.pszText, text.c_str(), tip.cchTextMax);
        }
        return 0;
    }
    case TVN_ITEMEXPANDEDW: {
        const auto& change = reinterpret_cast<const NMTREEVIEWW&>(header);
        if (const Node* node = building_ ? nullptr : NodeOf(change.itemNew.hItem)) {
            if (change.action & TVE_COLLAPSE) {
                closed_.insert(KeyOf(*node));
            } else {
                closed_.erase(KeyOf(*node));
            }
        }
        return 0;
    }
    case NM_CUSTOMDRAW: {
        auto& draw = reinterpret_cast<NMTVCUSTOMDRAW&>(header);
        if (draw.nmcd.dwDrawStage == CDDS_PREPAINT) {
            return CDRF_NOTIFYITEMDRAW;
        }
        const auto index = static_cast<size_t>(draw.nmcd.lItemlParam);
        if (draw.nmcd.dwDrawStage == CDDS_ITEMPREPAINT && index < nodes_.size() && nodes_[index].copy == kNone) {
            draw.clrText = Theme::Colors().grayText;
            return CDRF_NEWFONT;
        }
        return CDRF_DODEFAULT;
    }
    case NM_CLICK:
    case NM_DBLCLK: {
        TVHITTESTINFO hit{{GET_X_LPARAM(GetMessagePos()), GET_Y_LPARAM(GetMessagePos())}};
        ScreenToClient(tree_, &hit.pt);
        const HTREEITEM item = TreeView_HitTest(tree_, &hit);
        const Node* node     = item && (hit.flags & (TVHT_ONITEM | TVHT_ONITEMRIGHT)) ? NodeOf(item) : nullptr;
        if (!node || node->copy == kNone || node->folder) {
            return 0;
        }
        if (header.code == NM_DBLCLK) {
            owner_->OnChangesCommand(IDM_SVN_ITEM_DIFF);
            return TRUE;
        }
        const std::filesystem::path path = PathOf(*node); // the nodes may be others afterwards
        TreeView_SelectItem(tree_, item);
        owner_->OnChange(path);
        return 0;
    }
    case TVN_KEYDOWN:
        if (reinterpret_cast<const NMTVKEYDOWN&>(header).wVKey == VK_DELETE) {
            owner_->OnChangesCommand(IDM_SVN_ITEM_DELETE);
        } else if (reinterpret_cast<const NMTVKEYDOWN&>(header).wVKey == L'D' && GetKeyState(VK_CONTROL) < 0) {
            owner_->OnChangesCommand(IDM_SVN_ITEM_DIFF);
        }
        return 0;
    case NM_RETURN:
        owner_->OnChangesCommand(IDM_SVN_ITEM_DIFF);
        return TRUE; // no sound
    default:
        return 0;
    }
}

void ChangesView::OnContextMenu(POINT point)
{
    if (point.x == -1 && point.y == -1) { // opened with the keyboard
        RECT area{};
        if (const HTREEITEM item = TreeView_GetSelection(tree_)) {
            TreeView_GetItemRect(tree_, item, &area, TRUE);
        }
        point = {area.left, area.bottom};
        ClientToScreen(tree_, &point);
    } else {
        TVHITTESTINFO hit{point};
        ScreenToClient(tree_, &hit.pt);
        if (const HTREEITEM item = TreeView_HitTest(tree_, &hit)) {
            TreeView_SelectItem(tree_, item);
        }
    }
    SetFocus(tree_);
    owner_->OnChangesMenu(point);
}

void ChangesView::Move(const RECT& area)
{
    MoveWindow(hwnd_, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top),
               TRUE);
}

void ChangesView::Layout()
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const auto size  = static_cast<DWORD>(SendMessageW(toolbar_, TB_GETBUTTONSIZE, 0, 0));
    const int height = HIWORD(size) + Scale(4);
    MoveWindow(toolbar_, 0, 0, client.right, height, TRUE);
    MoveWindow(tree_, 0, height, client.right, std::max<int>(0, client.bottom - height), TRUE);
}

void ChangesView::Set(const std::vector<vc::WorkingCopy>& copies, bool open)
{
    if (copies == copies_ && open == open_ && TreeView_GetRoot(tree_)) {
        return;
    }
    const std::wstring selected = SelectedKey(); // the nodes refer to the present copies
    copies_ = copies;
    open_   = open;
    Rebuild(selected);
}

void ChangesView::ShowOthers(bool unversioned, bool ignored)
{
    for (const auto& [id, shown] : {std::pair{IDM_SVN_UNVERSIONED, unversioned}, {IDM_SVN_IGNORED, ignored}}) {
        SendMessageW(toolbar_, TB_CHECKBUTTON, static_cast<WPARAM>(id), MAKELPARAM(shown, 0));
    }
    if (unversioned != unversioned_ || ignored != ignored_) {
        unversioned_ = unversioned;
        ignored_     = ignored;
        Rebuild(SelectedKey());
    }
}

HTREEITEM ChangesView::Insert(HTREEITEM parent, const std::wstring& text, int icon, Node node)
{
    TVINSERTSTRUCTW item{};
    item.hParent             = parent;
    item.hInsertAfter        = TVI_LAST;
    item.item.mask           = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_PARAM | TVIF_STATE;
    item.item.pszText        = const_cast<wchar_t*>(text.c_str());
    item.item.iImage         = icon;
    item.item.iSelectedImage = icon;
    item.item.stateMask      = TVIS_STATEIMAGEMASK;
    item.item.state          = node.copy == kNone ? 0 : StatePicture(node.state);
    item.item.lParam         = static_cast<LPARAM>(nodes_.size());
    nodes_.push_back(std::move(node));
    return TreeView_InsertItem(tree_, &item);
}

void ChangesView::Rebuild(const std::wstring& selected)
{
    const int scroll = GetScrollPos(tree_, SB_VERT);

    building_ = true;
    SendMessageW(tree_, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(tree_);
    nodes_.clear();
    const auto note = [this](HTREEITEM parent, const std::wstring& text) { Insert(parent, text, I_IMAGENONE, {}); };
    const auto expand = [this](HTREEITEM item) {
        if (!closed_.contains(KeyOf(*NodeOf(item)))) {
            TreeView_Expand(tree_, item, TVE_EXPAND);
        }
    };
    if (copies_.empty() && open_) {
        note(TVI_ROOT, L"No working copy of Subversion");
    }
    for (size_t i = 0; i < copies_.size(); ++i) {
        const vc::WorkingCopy& copy = copies_[i];
        const HTREEITEM root = Insert(TVI_ROOT, copy.root.filename().wstring() + L" (" + copy.root.wstring() + L")",
                                      static_cast<int>(Icon::Folder), {i});
        std::map<std::wstring, std::vector<const vc::Change*>, Less> folders;
        for (const vc::Change& change : copy.changes) {
            if ((change.state == vc::State::Unversioned && !unversioned_) || (change.state == vc::State::Ignored && !ignored_)) {
                continue;
            }
            folders[std::filesystem::path(change.path).parent_path().wstring()].push_back(&change);
        }
        if (!copy.error.empty()) {
            note(root, copy.error);
        } else if (folders.empty()) {
            note(root, L"No changes");
        }
        for (const auto& [folder, changes] : folders) { // at first those in the root itself
            const HTREEITEM parent = folder.empty() ? root : Insert(root, folder, static_cast<int>(Icon::Folder), {i, folder});
            for (const vc::Change* change : changes) {
                const std::wstring name = change->path.empty() ? L"." : std::filesystem::path(change->path).filename().wstring();
                Insert(parent, name + (change->properties ? L" (properties)" : L""),
                       static_cast<int>(change->folder ? Icon::Folder : FileIcon(change->path)),
                       {i, change->path, change->state, change->folder});
            }
            if (parent != root) {
                expand(parent);
            }
        }
        expand(root);
    }
    if (!selected.empty()) {
        const auto find = [&](const auto& self, HTREEITEM first) -> HTREEITEM {
            for (HTREEITEM item = first; item; item = TreeView_GetNextSibling(tree_, item)) {
                if (KeyOf(*NodeOf(item)) == selected) {
                    return item;
                }
                if (const HTREEITEM below = self(self, TreeView_GetChild(tree_, item))) {
                    return below;
                }
            }
            return nullptr;
        };
        TreeView_SelectItem(tree_, find(find, TreeView_GetRoot(tree_)));
    }
    SendMessageW(tree_, WM_SETREDRAW, TRUE, 0);
    SendMessageW(tree_, WM_VSCROLL, MAKEWPARAM(SB_THUMBPOSITION, scroll), 0);
    InvalidateRect(tree_, nullptr, TRUE);
    building_ = false;
    UpdateButtons();
}

const ChangesView::Node* ChangesView::NodeOf(HTREEITEM item) const
{
    TVITEMW data{};
    data.mask  = TVIF_PARAM;
    data.hItem = item;
    if (!item || !TreeView_GetItem(tree_, &data) || static_cast<size_t>(data.lParam) >= nodes_.size()) {
        return nullptr;
    }
    return &nodes_[static_cast<size_t>(data.lParam)];
}

std::wstring ChangesView::SelectedKey() const
{
    const Node* node = NodeOf(TreeView_GetSelection(tree_));
    return node ? KeyOf(*node) : std::wstring();
}

/// A folder and a change of its properties have the same path, but different states.
std::wstring ChangesView::KeyOf(const Node& node) const
{
    return node.copy == kNone ? L"" : vc::Snapshot::KeyOf(PathOf(node)) + (node.state == vc::State::Normal ? L"\\" : L"");
}

std::filesystem::path ChangesView::PathOf(const Node& node) const
{
    const std::filesystem::path& root = copies_[node.copy].root;
    return node.path.empty() ? root : root / node.path;
}

std::optional<ChangesView::Selection> ChangesView::Selected() const
{
    const Node* node = NodeOf(TreeView_GetSelection(tree_));
    if (!node || node->copy == kNone) {
        return std::nullopt;
    }
    return Selection{copies_[node->copy].root, node->path, node->state, node->folder};
}

void ChangesView::UpdateButtons()
{
    for (const Button& button : kButtons) {
        if (button.id != 0) {
            SendMessageW(toolbar_, TB_ENABLEBUTTON, static_cast<WPARAM>(button.id),
                         MAKELPARAM(owner_->CanRunChangesCommand(button.id), 0));
        }
    }
}

void ChangesView::SetFont(HFONT font, UINT dpi)
{
    dpi_ = dpi;
    SendMessageW(tree_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    TreeView_SetItemHeight(tree_, Scale(kItemHeight));
    SendMessageW(toolbar_, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
    SendMessageW(toolbar_, TB_SETPADDING, 0, MAKELPARAM(Scale(8), Scale(8)));
    SendMessageW(toolbar_, TB_AUTOSIZE, 0, 0);
    Layout();
}

void ChangesView::SetIcons(HIMAGELIST icons, HIMAGELIST states)
{
    SendMessageW(toolbar_, TB_SETIMAGELIST, 0, reinterpret_cast<LPARAM>(icons));
    TreeView_SetImageList(tree_, icons, TVSIL_NORMAL);
    TreeView_SetImageList(tree_, states, TVSIL_STATE);
    Layout();
}

void ChangesView::ApplyTheme()
{
    for (const HWND control : {toolbar_, tree_}) {
        Theme::ApplyToControl(control);
    }
    InvalidateRect(hwnd_, nullptr, TRUE);
}
