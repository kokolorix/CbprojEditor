#include "WorkingFilesView.h"

#include <windowsx.h>

#include <algorithm>
#include <tuple>
#include <utility>

#include "ClearButton.h"
#include "DialogText.h"
#include "Icons.h"
#include "NamePattern.h"
#include "Project.h"
#include "ProjectTree.h"
#include "Theme.h"
#include "TreeText.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorWorkingFiles";
constexpr wchar_t kOthers[]    = L"Other Files";
constexpr int kPadding    = 4;  // at 96 DPI
constexpr int kItemHeight = 20; // at 96 DPI

bool Less(std::wstring_view a, std::wstring_view b)
{
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) ==
           CSTR_LESS_THAN;
}

/// The text of the item up to the folder.
std::wstring NameOf(const WorkingFilesView::Entry& entry)
{
    const size_t slash = entry.title.find_last_of(L"\\/");
    return entry.title.substr(slash == std::wstring::npos ? 0 : slash + 1) + (entry.modified ? L"*" : L"");
}

} // namespace

bool WorkingFilesView::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

WorkingFilesView::~WorkingFilesView()
{
    if (bold_) {
        DeleteObject(bold_);
    }
}

bool WorkingFilesView::Create(HWND parent, int id, Owner& owner)
{
    owner_ = &owner;
    return CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, nullptr, WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           this) != nullptr;
}

bool WorkingFilesView::CreateControls()
{
    const auto control = [this](const wchar_t* className, const wchar_t* text, DWORD style, int id, DWORD exStyle) {
        return CreateWindowExW(exStyle, className, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, 0, 0, 0, 0, hwnd_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    };
    edit_ = control(WC_EDITW, L"", ES_AUTOHSCROLL, kFilter, WS_EX_CLIENTEDGE);
    tree_ = control(WC_TREEVIEWW, L"Working Files",
                    TVS_SHOWSELALWAYS | TVS_FULLROWSELECT | TVS_INFOTIP | TVS_DISABLEDRAGDROP | TVS_NOHSCROLL, kTree, 0);
    if (!edit_ || !tree_) {
        return false;
    }
    SendMessageW(edit_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Search working files"));
    SetWindowSubclass(edit_, EditProc, 0, reinterpret_cast<DWORD_PTR>(this));
    AddClearButton(edit_);
    TreeView_SetExtendedStyle(tree_, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    SetWindowSubclass(tree_, TreeProc, 0, reinterpret_cast<DWORD_PTR>(this));
    return true;
}

LRESULT CALLBACK WorkingFilesView::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<WorkingFilesView*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<WorkingFilesView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT WorkingFilesView::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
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
        if (LOWORD(wParam) == kFilter && HIWORD(wParam) == EN_CHANGE) {
            Rebuild();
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
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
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

LRESULT CALLBACK WorkingFilesView::EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<WorkingFilesView*>(data);
    switch (msg) {
    case WM_GETDLGCODE:
        // Otherwise IsDialogMessageW takes Enter for a default button. Escape stays with the main window.
        if (const auto* message = reinterpret_cast<const MSG*>(lParam); message && message->wParam == VK_RETURN) {
            return DLGC_WANTMESSAGE;
        }
        break;
    case WM_KEYDOWN:
        if (wParam == VK_RETURN) { // the first one that is left
            const auto found = std::ranges::find_if(self.items_, [](HTREEITEM item) { return item != nullptr; });
            if (found != self.items_.end()) {
                self.Choose(self.EntryOf(*found), true);
            }
            return 0;
        }
        if (wParam == VK_DOWN) {
            SetFocus(self.tree_);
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

LRESULT CALLBACK WorkingFilesView::TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<WorkingFilesView*>(data);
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
    case WM_MBUTTONDOWN: {
        const Entry* entry = self.EntryAt({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        self.pressed_ = entry ? entry->path : std::filesystem::path();
        return 0;
    }
    case WM_MBUTTONUP: {
        const std::filesystem::path pressed = std::exchange(self.pressed_, {});
        const Entry* entry = self.EntryAt({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        if (entry && entry->open && entry->path == pressed) {
            self.owner_->OnCloseWorkingFile(pressed);
        }
        return 0;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, TreeProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT WorkingFilesView::OnNotify(NMHDR& header)
{
    if (header.hwndFrom != tree_) {
        return 0;
    }
    switch (header.code) {
    case TVN_GETINFOTIPW: {
        auto& tip = reinterpret_cast<NMTVGETINFOTIPW&>(header);
        const Entry* entry = EntryOf(tip.hItem);
        if (entry && tip.cchTextMax > 0) {
            lstrcpynW(tip.pszText, (entry->title + (entry->open ? L"" : L"\nChanged, but not open")).c_str(), tip.cchTextMax);
        }
        return 0;
    }
    case NM_CUSTOMDRAW:
        return OnCustomDraw(reinterpret_cast<const NMTVCUSTOMDRAW&>(header));
    case TVN_ITEMEXPANDINGW:
        return reinterpret_cast<const NMTREEVIEWW&>(header).action & TVE_COLLAPSE ? TRUE : FALSE; // the headings stay open
    case NM_CLICK:
    case NM_DBLCLK: {
        POINT point{GET_X_LPARAM(GetMessagePos()), GET_Y_LPARAM(GetMessagePos())};
        ScreenToClient(tree_, &point);
        Choose(EntryAt(point), header.code == NM_DBLCLK);
        return header.code == NM_DBLCLK;
    }
    case NM_RETURN:
        Choose(EntryOf(TreeView_GetSelection(tree_)), true);
        return TRUE; // no sound
    case TVN_KEYDOWN:
        if (reinterpret_cast<const NMTVKEYDOWN&>(header).wVKey == VK_DELETE) {
            if (const Entry* entry = EntryOf(TreeView_GetSelection(tree_)); entry && entry->open) {
                owner_->OnCloseWorkingFile(std::filesystem::path(entry->path));
            }
        }
        return 0;
    default:
        return 0;
    }
}

/// The folder is gray, as are the headings.
LRESULT WorkingFilesView::OnCustomDraw(const NMTVCUSTOMDRAW& draw) const
{
    const Palette& colors = Theme::Colors();
    const auto item = reinterpret_cast<HTREEITEM>(draw.nmcd.dwItemSpec);
    switch (draw.nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT:
        if (!EntryOf(item)) {
            const_cast<NMTVCUSTOMDRAW&>(draw).clrText = colors.grayText;
            return CDRF_NEWFONT;
        }
        return CDRF_NOTIFYPOSTPAINT;
    case CDDS_ITEMPOSTPAINT: {
        const Entry* entry = EntryOf(item);
        RECT area{};
        // The text is drawn anew, unless it lies on the color of the selection or of the mouse.
        if (!entry || (TreeView_GetItemState(tree_, item, TVIS_SELECTED) & TVIS_SELECTED) ||
            (draw.nmcd.uItemState & CDIS_HOT) || !TreeView_GetItemRect(tree_, item, &area, TRUE)) {
            break;
        }
        FillRect(draw.nmcd.hdc, &area, Theme::Brush(colors.window));
        const std::wstring name = NameOf(*entry);
        const HGDIOBJ previous = SelectObject(draw.nmcd.hdc, entry->active && bold_ ? bold_ : font_);
        DrawTreeText(draw, {{name, entry->open ? colors.text : colors.grayText},
                            {folders_[static_cast<size_t>(entry - entries_.data())], colors.grayText}});
        SelectObject(draw.nmcd.hdc, previous);
        break;
    }
    default:
        break;
    }
    return CDRF_DODEFAULT;
}

void WorkingFilesView::OnContextMenu(POINT point)
{
    const Entry* entry = nullptr;
    if (point.x == -1 && point.y == -1) { // opened with the keyboard
        const HTREEITEM item = TreeView_GetSelection(tree_);
        entry = EntryOf(item);
        RECT area{};
        if (entry && TreeView_GetItemRect(tree_, item, &area, TRUE)) {
            point = {area.left, area.bottom};
            ClientToScreen(tree_, &point);
        }
    } else {
        POINT inside = point;
        ScreenToClient(tree_, &inside);
        entry = EntryAt(inside);
    }
    if (entry) {
        owner_->OnWorkingFileMenu(std::filesystem::path(entry->path), point);
    }
}

void WorkingFilesView::Move(const RECT& area)
{
    MoveWindow(hwnd_, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top),
               TRUE);
}

void WorkingFilesView::Layout()
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    TEXTMETRICW metrics{};
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    const int pad    = Scale(kPadding);
    const int height = metrics.tmHeight + Scale(8);
    const int top    = height + 2 * pad;
    MoveWindow(edit_, pad, pad, std::max<int>(0, client.right - 2 * pad), height, TRUE);
    MoveWindow(tree_, 0, top, client.right, std::max<int>(0, client.bottom - top), TRUE);
}

void WorkingFilesView::Set(std::vector<Entry> entries)
{
    std::ranges::sort(entries, [](const Entry& a, const Entry& b) {
        if (a.project.empty() != b.project.empty()) { // the others at the end
            return b.project.empty();
        }
        if (!EqualNoCase(a.project, b.project)) {
            return Less(a.project, b.project);
        }
        const std::wstring first  = std::filesystem::path(a.title).filename().wstring();
        const std::wstring second = std::filesystem::path(b.title).filename().wstring();
        return EqualNoCase(first, second) ? Less(a.title, b.title) : Less(first, second);
    });
    if (entries == entries_) {
        return;
    }
    const bool same = std::ranges::equal(entries, entries_, [](const Entry& a, const Entry& b) {
        return std::tie(a.path, a.title, a.project, a.modified, a.open) ==
               std::tie(b.path, b.title, b.project, b.modified, b.open);
    });
    entries_ = std::move(entries);
    if (same) { // only another one is shown
        SelectActive();
    } else {
        Rebuild();
    }
}

void WorkingFilesView::Rebuild()
{
    const Entry* selected = EntryOf(TreeView_GetSelection(tree_));
    const bool focused = GetFocus() == tree_;
    const std::filesystem::path before = selected && focused ? selected->path : std::filesystem::path();
    const NamePattern pattern(TrimmedText(edit_));

    SendMessageW(tree_, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(tree_);
    items_.assign(entries_.size(), nullptr);
    folders_.clear();
    const auto insert = [this](HTREEITEM parent, std::wstring text, Icon icon, LPARAM data) {
        TVINSERTSTRUCTW item{};
        item.hParent             = parent;
        item.hInsertAfter        = TVI_LAST;
        item.item.mask           = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_PARAM;
        item.item.pszText        = text.data();
        item.item.iImage         = static_cast<int>(icon);
        item.item.iSelectedImage = item.item.iImage;
        item.item.lParam         = data;
        return TreeView_InsertItem(tree_, &item);
    };
    HTREEITEM heading = nullptr;
    const std::wstring* project = nullptr;
    for (size_t i = 0; i < entries_.size(); ++i) {
        const Entry& entry = entries_[i];
        const std::wstring name = NameOf(entry);
        const std::wstring folder = std::filesystem::path(entry.title).parent_path().filename().wstring();
        folders_.push_back(folder.empty() ? L"" : L"  " + folder);
        if (!pattern.Empty() && !pattern.Find(std::filesystem::path(entry.title).filename().wstring())) {
            continue;
        }
        if (!project || !EqualNoCase(*project, entry.project)) {
            heading = insert(TVI_ROOT, entry.project.empty() ? kOthers : entry.project,
                             entry.project.empty() ? Icon::Folder : Icon::Project, -1);
            project = &entry.project;
        }
        items_[i] = insert(heading, name + folders_[i], FileIcon(entry.title), static_cast<LPARAM>(i));
        TreeView_Expand(tree_, heading, TVE_EXPAND);
    }
    SelectActive();
    if (!before.empty()) { // where the keyboard was
        const auto found = std::ranges::find(entries_, before, &Entry::path);
        if (found != entries_.end() && items_[static_cast<size_t>(found - entries_.begin())]) {
            TreeView_SelectItem(tree_, items_[static_cast<size_t>(found - entries_.begin())]);
        }
    }
    SendMessageW(tree_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(tree_, nullptr, TRUE);
}

void WorkingFilesView::SelectActive()
{
    const auto active = std::ranges::find_if(entries_, &Entry::active);
    const HTREEITEM item = active == entries_.end() ? nullptr : items_[static_cast<size_t>(active - entries_.begin())];
    for (const HTREEITEM other : items_) {
        if (other) {
            TreeView_SetItemState(tree_, other, other == item ? TVIS_BOLD : 0, TVIS_BOLD);
        }
    }
    TreeView_SelectItem(tree_, item);
    if (item) {
        TreeView_EnsureVisible(tree_, item);
    }
}

const WorkingFilesView::Entry* WorkingFilesView::EntryOf(HTREEITEM item) const
{
    TVITEMW data{};
    data.mask  = TVIF_PARAM;
    data.hItem = item;
    if (!item || !TreeView_GetItem(tree_, &data) || data.lParam < 0 || static_cast<size_t>(data.lParam) >= entries_.size()) {
        return nullptr;
    }
    return &entries_[static_cast<size_t>(data.lParam)];
}

/// Anywhere in the row of the item, in client coordinates.
const WorkingFilesView::Entry* WorkingFilesView::EntryAt(POINT point) const
{
    TVHITTESTINFO hit{point};
    const HTREEITEM item = TreeView_HitTest(tree_, &hit);
    return item && (hit.flags & (TVHT_ONITEM | TVHT_ONITEMRIGHT | TVHT_ONITEMINDENT)) ? EntryOf(item) : nullptr;
}

/// A copy of the path, as the entries may be others afterwards.
void WorkingFilesView::Choose(const Entry* entry, bool focus)
{
    if (entry) {
        owner_->OnWorkingFile(std::filesystem::path(entry->path), focus);
    }
}

void WorkingFilesView::FocusFilter() const
{
    SetFocus(edit_);
    SendMessageW(edit_, EM_SETSEL, 0, -1);
}

bool WorkingFilesView::OnEscape()
{
    if (GetWindowTextLengthW(edit_) == 0) {
        return false;
    }
    SetWindowTextW(edit_, L""); // which comes back as EN_CHANGE
    return true;
}

void WorkingFilesView::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    if (bold_) {
        DeleteObject(bold_);
    }
    LOGFONTW logical{};
    GetObjectW(font, sizeof(logical), &logical);
    logical.lfWeight = FW_BOLD;
    bold_ = CreateFontIndirectW(&logical);
    for (const HWND control : {edit_, tree_}) {
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    TreeView_SetItemHeight(tree_, Scale(kItemHeight));
    Layout();
}

void WorkingFilesView::SetIcons(HIMAGELIST icons)
{
    TreeView_SetImageList(tree_, icons, TVSIL_NORMAL);
}

void WorkingFilesView::ApplyTheme()
{
    for (const HWND control : {edit_, tree_}) {
        Theme::ApplyToControl(control);
    }
    InvalidateRect(hwnd_, nullptr, TRUE);
}
