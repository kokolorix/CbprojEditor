#include "OutlineView.h"

#include <windowsx.h>

#include <algorithm>
#include <utility>

#include "ClearButton.h"
#include "DialogText.h"
#include "Icons.h"
#include "NamePattern.h"
#include "TextFile.h"
#include "Theme.h"
#include "TreeText.h"

using outline::kNone;

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorOutline";
constexpr int kPadding      = 4;  // at 96 DPI
constexpr int kItemHeight   = 20; // at 96 DPI
constexpr size_t kMaxLength = 250; // a tree shows no more than 259 characters
constexpr UINT_PTR kDragTimer = 1;
constexpr UINT kDragInterval  = 100; // ms; the tree scrolls by one line each time

enum Command : UINT { kGoTo = 1, kSelect, kMoveUp, kMoveDown, kExpandAll, kCollapseAll, kComments };

int IconOf(const outline::Item& item)
{
    switch (item.kind) {
    case outline::Kind::Namespace:
        return static_cast<int>(Icon::Symbols);
    case outline::Kind::Class:
        return static_cast<int>(Icon::SymbolClass);
    case outline::Kind::Enum:
        return static_cast<int>(Icon::SymbolEnum);
    case outline::Kind::Function:
        return static_cast<int>(Icon::SymbolFunction);
    case outline::Kind::Variable:
        return static_cast<int>(Icon::SymbolVariable);
    case outline::Kind::Type:
    case outline::Kind::Other:
        return static_cast<int>(Icon::SymbolType);
    case outline::Kind::Directive:
        return static_cast<int>(item.text.starts_with("#include") ? Icon::Header : Icon::SymbolMacro);
    case outline::Kind::Access:
    case outline::Kind::Comment:
        break;
    }
    return I_IMAGENONE;
}

bool IsInclude(const outline::Item& item)
{
    return item.kind == outline::Kind::Directive && item.text.starts_with("#include");
}

/// Of a comment the first line.
std::wstring FirstLine(const std::string& text)
{
    return FromUtf8(text.substr(0, text.find('\n')));
}

std::wstring Cut(std::wstring text, size_t length)
{
    return text.size() <= length ? text : text.substr(0, length) + L"...";
}

} // namespace

bool OutlineView::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

OutlineView::~OutlineView()
{
    if (bold_) {
        DeleteObject(bold_);
    }
}

bool OutlineView::Create(HWND parent, int id, Owner& owner)
{
    owner_ = &owner;
    return CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, nullptr, WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           this) != nullptr;
}

bool OutlineView::CreateControls()
{
    const auto control = [this](const wchar_t* className, const wchar_t* text, DWORD style, int id, DWORD exStyle) {
        return CreateWindowExW(exStyle, className, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, 0, 0, 0, 0, hwnd_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    };
    edit_ = control(WC_EDITW, L"", ES_AUTOHSCROLL, kFilter, WS_EX_CLIENTEDGE);
    tree_ = control(WC_TREEVIEWW, L"Outline",
                    TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS | TVS_FULLROWSELECT | TVS_INFOTIP | TVS_NOHSCROLL,
                    kTree, 0);
    if (!edit_ || !tree_) {
        return false;
    }
    SendMessageW(edit_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Search outline"));
    SetWindowSubclass(edit_, EditProc, 0, reinterpret_cast<DWORD_PTR>(this));
    AddClearButton(edit_);
    TreeView_SetExtendedStyle(tree_, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    SetWindowSubclass(tree_, TreeProc, 0, reinterpret_cast<DWORD_PTR>(this));
    return true;
}

LRESULT CALLBACK OutlineView::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<OutlineView*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<OutlineView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT OutlineView::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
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
            CancelDrop();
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
    case WM_MOUSEMOVE:
    case WM_TIMER:
        if (dragged_ != kNone) {
            Drag();
        }
        return 0;
    case WM_LBUTTONUP:
        if (dragged_ != kNone) {
            const size_t item = dragged_;
            const Drop drop   = DropAt({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            ReleaseCapture();
            if (drop.target != kNone && drop.problem.empty()) {
                owner_->OnMoveOutlineItem(item, drop.target, drop.after);
            }
        }
        return 0;
    case WM_CAPTURECHANGED:
        FinishDrop();
        return 0;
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

LRESULT CALLBACK OutlineView::EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<OutlineView*>(data);
    switch (msg) {
    case WM_GETDLGCODE:
        // Otherwise IsDialogMessageW takes Enter for a default button. Escape stays with the main window.
        if (const auto* message = reinterpret_cast<const MSG*>(lParam); message && message->wParam == VK_RETURN) {
            return DLGC_WANTMESSAGE;
        }
        break;
    case WM_KEYDOWN:
        if (wParam == VK_RETURN) { // the first one that matches
            const NamePattern pattern(TrimmedText(hwnd));
            const auto found = std::ranges::find_if(self.rows_, [&pattern](const Row& row) {
                return row.handle && !row.heading && (pattern.Empty() || pattern.Find(row.text));
            });
            if (found != self.rows_.end()) {
                self.owner_->OnOutlineItem(found->item, true);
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

LRESULT CALLBACK OutlineView::TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<OutlineView*>(data);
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
    case WM_SYSKEYDOWN:
        if (wParam == VK_UP || wParam == VK_DOWN) {
            self.MoveSelected(wParam == VK_DOWN);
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

LRESULT OutlineView::OnNotify(NMHDR& header)
{
    if (header.hwndFrom != tree_) {
        return 0;
    }
    switch (header.code) {
    case TVN_GETINFOTIPW: {
        auto& tip = reinterpret_cast<NMTVGETINFOTIPW&>(header);
        const Row* row = RowOf(tip.hItem);
        if (row && tip.cchTextMax > 0) {
            lstrcpynW(tip.pszText, TipOf(*row).c_str(), tip.cchTextMax);
        }
        return 0;
    }
    case NM_CUSTOMDRAW:
        return OnCustomDraw(reinterpret_cast<const NMTVCUSTOMDRAW&>(header));
    case TVN_ITEMEXPANDEDW:
        if (const auto& change = reinterpret_cast<const NMTREEVIEWW&>(header); !building_) {
            if (const Row* row = RowOf(change.itemNew.hItem)) {
                open_[row->key] = (change.action & TVE_EXPAND) != 0;
            }
        }
        return 0;
    case TVN_BEGINDRAGW:
        StartDrop(reinterpret_cast<const NMTREEVIEWW&>(header).itemNew.hItem);
        return 0;
    case NM_CLICK:
    case NM_DBLCLK: {
        POINT point{GET_X_LPARAM(GetMessagePos()), GET_Y_LPARAM(GetMessagePos())};
        ScreenToClient(tree_, &point);
        const Row* row = RowAt(point);
        if (!row || row->heading) {
            return 0; // a heading opens or closes
        }
        owner_->OnOutlineItem(row->item, header.code == NM_DBLCLK);
        return header.code == NM_DBLCLK;
    }
    case NM_RETURN:
        if (const Row* row = Selected(); row && !row->heading) {
            owner_->OnOutlineItem(row->item, true);
        } else if (row) {
            TreeView_Expand(tree_, row->handle, TVE_TOGGLE);
        }
        return TRUE; // no sound
    default:
        return 0;
    }
}

/// The comments are gray, and so are directives and the words for the access.
LRESULT OutlineView::OnCustomDraw(const NMTVCUSTOMDRAW& draw) const
{
    const Palette& colors = Theme::Colors();
    const auto item = reinterpret_cast<HTREEITEM>(draw.nmcd.dwItemSpec);
    switch (draw.nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT:
        return CDRF_NOTIFYPOSTPAINT;
    case CDDS_ITEMPOSTPAINT: {
        const Row* row = RowOf(item);
        RECT area{};
        // The text is drawn anew, unless it lies on the color of the selection or of the mouse.
        if (!row || (TreeView_GetItemState(tree_, item, TVIS_SELECTED) & TVIS_SELECTED) ||
            (draw.nmcd.uItemState & CDIS_HOT) || !TreeView_GetItemRect(tree_, item, &area, TRUE)) {
            break;
        }
        const outline::Kind kind = outline_.items[row->item].kind;
        const bool gray = !row->heading && (kind == outline::Kind::Comment || kind == outline::Kind::Directive ||
                                            kind == outline::Kind::Access);
        FillRect(draw.nmcd.hdc, &area, Theme::Brush(colors.window));
        const bool current = current_ != kNone && row == &rows_[current_];
        const HGDIOBJ previous = SelectObject(draw.nmcd.hdc, current && bold_ ? bold_ : font_);
        DrawTreeText(draw, {{row->text, gray ? colors.grayText : colors.text}, {row->comment, colors.grayText}});
        SelectObject(draw.nmcd.hdc, previous);
        break;
    }
    default:
        break;
    }
    return CDRF_DODEFAULT;
}

std::wstring OutlineView::TipOf(const Row& row) const
{
    if (row.heading) {
        return {};
    }
    const outline::Item& item = outline_.items[row.item];
    std::wstring tip = FromUtf8(item.kind == outline::Kind::Comment ? item.comment : item.declaration);
    if (item.kind != outline::Kind::Comment && !item.comment.empty()) {
        tip += L"\n\n" + FromUtf8(item.comment);
    }
    return tip;
}

void OutlineView::OnContextMenu(POINT point)
{
    const Row* row = nullptr;
    if (point.x == -1 && point.y == -1) { // opened with the keyboard
        row = Selected();
        RECT area{};
        if (row && TreeView_GetItemRect(tree_, row->handle, &area, TRUE)) {
            point = {area.left, area.bottom};
        } else {
            point = {};
        }
        ClientToScreen(tree_, &point);
    } else {
        POINT inside = point;
        ScreenToClient(tree_, &inside);
        row = RowAt(inside);
        if (row) {
            TreeView_SelectItem(tree_, row->handle);
        }
    }
    const size_t item = row && !row->heading ? row->item : kNone;
    HMENU menu = CreatePopupMenu();
    const auto add = [menu](Command id, const wchar_t* text, bool enabled) {
        AppendMenuW(menu, MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED), id, text);
    };
    const auto movable = [&](bool down) { return item != kNone && outline::Neighbor(outline_, item, down) != kNone; };
    add(kGoTo, L"&Go to\tEnter", item != kNone);
    add(kSelect, L"&Select in Editor", item != kNone);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    add(kMoveUp, L"Move &Up\tAlt+Up", movable(false));
    add(kMoveDown, L"Move &Down\tAlt+Down", movable(true));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    add(kExpandAll, L"&Expand All", !rows_.empty());
    add(kCollapseAll, L"&Collapse All", !rows_.empty());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (comments_ ? MF_CHECKED : 0), kComments, L"Show Co&mments");
    SetMenuDefaultItem(menu, kGoTo, FALSE);
    const auto chosen = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr));
    DestroyMenu(menu);
    if (item != kNone && item >= outline_.items.size()) { // the file was changed meanwhile
        return;
    }
    switch (chosen) {
    case kGoTo:
        owner_->OnOutlineItem(item, true);
        break;
    case kSelect:
        owner_->OnSelectOutlineItem(item);
        break;
    case kMoveUp:
    case kMoveDown:
        MoveSelected(chosen == kMoveDown);
        break;
    case kExpandAll:
    case kCollapseAll:
        ExpandAll(chosen == kExpandAll);
        break;
    case kComments:
        ShowComments(!comments_);
        owner_->OnOutlineComments(comments_);
        break;
    default:
        break;
    }
}

void OutlineView::Show(bool show)
{
    if (!show) {
        CancelDrop();
    }
    ShowWindow(hwnd_, show ? SW_SHOWNA : SW_HIDE);
}

void OutlineView::Move(const RECT& area)
{
    MoveWindow(hwnd_, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top),
               TRUE);
}

void OutlineView::Layout()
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

// --- The rows ---

void OutlineView::Set(const std::wstring& file, outline::Outline outline)
{
    const bool same = file == file_ && outline::SameItems(outline, outline_);
    if (!same) {
        CancelDrop();
    }
    if (file != file_) {
        open_.clear();
        file_ = file;
    }
    outline_ = std::move(outline);
    if (!same) { // otherwise only the places are others
        Rebuild();
    }
}

void OutlineView::AddRow(Row row, size_t parent, const std::wstring& key)
{
    row.parent = parent;
    row.key    = key + L"/" + row.text;
    row.text   = Cut(std::move(row.text), kMaxLength);
    if (!row.heading) {
        rowOfItem_[row.item] = rows_.size();
    }
    rows_.push_back(std::move(row));
}

void OutlineView::ReadRows()
{
    rows_.clear();
    rowOfItem_.assign(outline_.items.size(), kNone);
    std::vector<std::vector<size_t>> children(outline_.items.size() + 1); // those of the file at the end
    for (size_t i = 0; i < outline_.items.size(); ++i) {
        const outline::Item& item = outline_.items[i];
        if (!item.separator && (comments_ || item.kind != outline::Kind::Comment)) {
            children[item.parent == kNone ? outline_.items.size() : item.parent].push_back(i);
        }
    }
    ReadRows(outline_.items.size(), kNone, {}, children);
}

/// @param parent  The item, or the number of items for the file.
/// @param row     That of the parent.
void OutlineView::ReadRows(size_t parent, size_t row, const std::wstring& key, const std::vector<std::vector<size_t>>& children)
{
    const std::vector<size_t>& own = children[parent];
    const auto add = [&](size_t item, size_t above, const std::wstring& aboveKey, bool owner) {
        const outline::Item& source = outline_.items[item];
        Row added{.item = item, .last = item};
        added.text = FromUtf8((owner && !source.owner.empty() ? source.owner + "::" : std::string()) + source.text);
        if (comments_ && source.kind != outline::Kind::Comment && !source.comment.empty()) {
            added.comment = L"  // " + FirstLine(source.comment);
        }
        const size_t index = rows_.size();
        AddRow(std::move(added), above, aboveKey);
        const std::wstring ownKey = rows_[index].key;
        ReadRows(item, index, ownKey, children);
    };
    for (size_t i = 0; i < own.size();) {
        const outline::Item& first = outline_.items[own[i]];
        const bool methods  = first.kind == outline::Kind::Function && !first.owner.empty();
        const bool includes = IsInclude(first);
        // Those that follow, also with comments and directives between them
        size_t end   = i + 1;
        size_t count = 1;
        for (size_t k = i + 1; (methods || includes) && k < own.size(); ++k) {
            const outline::Item& other = outline_.items[own[k]];
            if (methods ? other.kind == outline::Kind::Function && other.owner == first.owner : IsInclude(other)) {
                end = k + 1;
                ++count;
            } else if (other.kind != outline::Kind::Comment && !(methods && other.kind == outline::Kind::Directive)) {
                break;
            }
        }
        if (!methods && count == 1) {
            add(own[i], row, key, true);
            ++i;
            continue;
        }
        const size_t heading = rows_.size();
        AddRow({.item = own[i], .last = own[end - 1], .heading = true,
                .text = methods ? FromUtf8(first.owner) + L" methods" : std::wstring(L"#includes")},
               row, key);
        const std::wstring ownKey = rows_[heading].key;
        for (; i < end; ++i) {
            add(own[i], heading, ownKey, false);
        }
    }
}

bool OutlineView::OpenAtFirst(const Row& row) const
{
    return !(row.heading && IsInclude(outline_.items[row.item]));
}

void OutlineView::Rebuild()
{
    const Row* selected = Selected();
    const std::wstring before = selected && GetFocus() == tree_ ? selected->key : std::wstring();
    const NamePattern pattern(TrimmedText(edit_));
    ReadRows();
    for (size_t i = 0; i < rows_.size(); ++i) {
        if (pattern.Empty() || (!rows_[i].heading && pattern.Find(rows_[i].text))) {
            for (size_t k = i; k != kNone && !rows_[k].shown; k = rows_[k].parent) {
                rows_[k].shown = true;
            }
        }
    }

    building_ = true;
    current_  = kNone;
    const HTREEITEM top = TreeView_GetFirstVisible(tree_);
    const Row* topRow   = RowOf(top);
    const size_t topIndex = topRow ? static_cast<size_t>(topRow - rows_.data()) : kNone;
    SendMessageW(tree_, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(tree_);
    for (size_t i = 0; i < rows_.size(); ++i) {
        Row& row = rows_[i];
        if (!row.shown) {
            continue;
        }
        std::wstring text = row.text + row.comment;
        row.comment = text.size() > kMaxLength ? Cut(row.comment, kMaxLength - std::min(kMaxLength, row.text.size())) : row.comment;
        text = row.text + row.comment;
        TVINSERTSTRUCTW item{};
        item.hParent             = row.parent == kNone ? TVI_ROOT : rows_[row.parent].handle;
        item.hInsertAfter        = TVI_LAST;
        item.item.mask           = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_PARAM;
        item.item.pszText        = text.data();
        item.item.iImage         = row.heading && !IsInclude(outline_.items[row.item]) ? static_cast<int>(Icon::SymbolClass)
                                                                                      : IconOf(outline_.items[row.item]);
        item.item.iSelectedImage = item.item.iImage;
        item.item.lParam         = static_cast<LPARAM>(i);
        row.handle = TreeView_InsertItem(tree_, &item);
    }
    for (const Row& row : rows_) {
        const auto known = open_.find(row.key);
        if (row.handle && (!pattern.Empty() || (known == open_.end() ? OpenAtFirst(row) : known->second))) {
            TreeView_Expand(tree_, row.handle, TVE_EXPAND);
        }
    }
    if (topIndex < rows_.size() && rows_[topIndex].handle) { // about where it was
        TreeView_SelectSetFirstVisible(tree_, rows_[topIndex].handle);
    }
    building_ = false;
    ShowCurrent(before.empty());
    if (!before.empty()) { // where the keyboard was
        const auto found = std::ranges::find(rows_, before, &Row::key);
        if (found != rows_.end() && found->handle) {
            TreeView_SelectItem(tree_, found->handle);
        }
    }
    SendMessageW(tree_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(tree_, nullptr, TRUE);
}

void OutlineView::SetCaret(size_t position, bool select)
{
    caret_ = position;
    if (dragged_ == kNone) {
        ShowCurrent(select || GetFocus() != tree_);
    }
}

/// Of what is closed or not shown, the next one around it.
void OutlineView::ShowCurrent(bool select)
{
    size_t item = outline::ItemAt(outline_, caret_);
    while (item != kNone && (rowOfItem_[item] == kNone || !rows_[rowOfItem_[item]].handle)) {
        item = outline_.items[item].parent;
    }
    size_t row = item == kNone ? kNone : rowOfItem_[item];
    for (size_t above = row; above != kNone; above = rows_[above].parent) {
        const size_t parent = rows_[above].parent;
        if (parent != kNone && !(TreeView_GetItemState(tree_, rows_[parent].handle, TVIS_EXPANDED) & TVIS_EXPANDED)) {
            row = parent;
        }
    }
    const size_t before = std::exchange(current_, row);
    if (before != row) {
        for (const size_t index : {before, row}) {
            if (index < rows_.size() && rows_[index].handle) {
                TreeView_SetItemState(tree_, rows_[index].handle, index == row ? TVIS_BOLD : 0, TVIS_BOLD);
            }
        }
    }
    const HTREEITEM handle = row == kNone ? nullptr : rows_[row].handle;
    if (select && TreeView_GetSelection(tree_) != handle) {
        TreeView_SelectItem(tree_, handle);
        if (handle) {
            TreeView_EnsureVisible(tree_, handle);
        }
    }
}

void OutlineView::ShowComments(bool show)
{
    if (show != comments_) {
        comments_ = show;
        Rebuild();
    }
}

void OutlineView::ExpandAll(bool expand)
{
    for (const Row& row : rows_) {
        if (row.handle && TreeView_GetChild(tree_, row.handle)) {
            TreeView_Expand(tree_, row.handle, expand ? TVE_EXPAND : TVE_COLLAPSE);
            open_[row.key] = expand; // the tree tells it only the first time
        }
    }
    if (const HTREEITEM selected = TreeView_GetSelection(tree_)) {
        TreeView_EnsureVisible(tree_, selected);
    }
}

const OutlineView::Row* OutlineView::RowOf(HTREEITEM item) const
{
    TVITEMW data{};
    data.mask  = TVIF_PARAM;
    data.hItem = item;
    if (!item || !TreeView_GetItem(tree_, &data) || data.lParam < 0 || static_cast<size_t>(data.lParam) >= rows_.size()) {
        return nullptr;
    }
    return &rows_[static_cast<size_t>(data.lParam)];
}

/// Anywhere in the row but on its button, in client coordinates of the tree.
const OutlineView::Row* OutlineView::RowAt(POINT point) const
{
    TVHITTESTINFO hit{point};
    const HTREEITEM item = TreeView_HitTest(tree_, &hit);
    return item && (hit.flags & (TVHT_ONITEM | TVHT_ONITEMRIGHT | TVHT_ONITEMINDENT)) ? RowOf(item) : nullptr;
}

void OutlineView::FocusFilter() const
{
    SetFocus(edit_);
    SendMessageW(edit_, EM_SETSEL, 0, -1);
}

bool OutlineView::OnEscape()
{
    if (GetWindowTextLengthW(edit_) == 0) {
        return false;
    }
    SetWindowTextW(edit_, L""); // which comes back as EN_CHANGE
    return true;
}

// --- Moving ---

void OutlineView::MoveSelected(bool down)
{
    const Row* row = Selected();
    if (!row || row->heading) {
        return;
    }
    const size_t item = row->item;
    if (const size_t target = outline::Neighbor(outline_, item, down); target != kNone) {
        owner_->OnMoveOutlineItem(item, target, down);
        return;
    }
    const std::wstring problem = outline_.items[item].movable ? std::wstring() : outline::Problem(outline_, item, item, false);
    owner_->OnOutlineNote(!problem.empty() ? problem : down ? L"It cannot go further down" : L"It cannot go further up");
    MessageBeep(MB_OK);
}

void OutlineView::StartDrop(HTREEITEM item)
{
    const Row* row = RowOf(item);
    if (!row || row->heading) {
        return;
    }
    TreeView_SelectItem(tree_, item);
    if (!outline_.items[row->item].movable) {
        owner_->OnOutlineNote(outline::Problem(outline_, row->item, row->item, false));
        return;
    }
    dragged_ = row->item;
    note_.clear();
    SendMessageW(TreeView_GetToolTips(tree_), TTM_ACTIVATE, FALSE, 0);
    SetCapture(hwnd_);
    SetTimer(hwnd_, kDragTimer, kDragInterval, nullptr);
}

/// Before the row under the mouse or behind it, whichever edge is nearer. Below the last row that is the end of the
/// namespace or the class that the item is in.
///
/// @param point  In this window.
OutlineView::Drop OutlineView::DropAt(POINT point) const
{
    Drop drop;
    MapWindowPoints(hwnd_, tree_, &point, 1);
    RECT client{};
    GetClientRect(tree_, &client);
    if (!PtInRect(&client, point)) {
        return drop;
    }
    TVHITTESTINFO hit{};
    hit.pt = point;
    const Row* row = RowOf(TreeView_HitTest(tree_, &hit));
    if (!row) {
        for (size_t i = 0; i < outline_.items.size(); ++i) {
            if (outline_.items[i].parent == outline_.items[dragged_].parent) {
                drop.target = i;
            }
        }
        drop.after     = true;
        drop.markAfter = true;
        for (const Row& other : rows_) {
            if (other.handle && !other.heading && outline_.items[other.item].parent == outline_.items[dragged_].parent) {
                drop.mark = other.handle;
            }
        }
    } else {
        RECT area{};
        TreeView_GetItemRect(tree_, row->handle, &area, FALSE);
        drop.after     = point.y >= (area.top + area.bottom) / 2;
        drop.mark      = row->handle;
        drop.markAfter = drop.after;
        drop.target    = drop.after ? row->last : row->item;
        const HTREEITEM child = TreeView_GetChild(tree_, row->handle);
        if (drop.after && child && (TreeView_GetItemState(tree_, row->handle, TVIS_EXPANDED) & TVIS_EXPANDED)) {
            // Between it and the first one in it
            const Row* first = RowOf(child);
            drop.target    = first ? first->item : drop.target;
            drop.mark      = child;
            drop.after     = false;
            drop.markAfter = false;
        }
    }
    if (drop.target != kNone) {
        drop.problem = outline::Problem(outline_, dragged_, drop.target, drop.after);
    }
    return drop;
}

/// Draws a line where the item would go. Near the edges the tree scrolls.
void OutlineView::Drag()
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
    const Drop drop = DropAt(point);
    const bool possible = drop.target != kNone && drop.problem.empty();
    TreeView_SetInsertMark(tree_, possible ? drop.mark : nullptr, drop.markAfter);
    SetCursor(LoadCursorW(nullptr, possible ? IDC_ARROW : IDC_NO));
    if (drop.problem != note_) {
        note_ = drop.problem;
        owner_->OnOutlineNote(note_);
    }
}

bool OutlineView::CancelDrop()
{
    if (dragged_ == kNone) {
        return false;
    }
    ReleaseCapture();
    return true;
}

/// After the mouse is released or belongs to another window.
void OutlineView::FinishDrop()
{
    if (std::exchange(dragged_, kNone) != kNone) {
        KillTimer(hwnd_, kDragTimer);
        TreeView_SetInsertMark(tree_, nullptr, FALSE);
        SendMessageW(TreeView_GetToolTips(tree_), TTM_ACTIVATE, TRUE, 0);
        if (!std::exchange(note_, {}).empty()) {
            owner_->OnOutlineNote({});
        }
    }
}

// --- Appearance ---

void OutlineView::SetFont(HFONT font, UINT dpi)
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

void OutlineView::SetIcons(HIMAGELIST icons)
{
    TreeView_SetImageList(tree_, icons, TVSIL_NORMAL);
}

void OutlineView::ApplyTheme()
{
    for (const HWND control : {edit_, tree_}) {
        Theme::ApplyToControl(control);
    }
    TreeView_SetInsertMarkColor(tree_, Theme::Colors().text);
    InvalidateRect(hwnd_, nullptr, TRUE);
}
