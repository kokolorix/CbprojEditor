#include "PaletteView.h"

#include <windowsx.h>

#include <algorithm>
#include <cwctype>
#include <map>

#include "ClearButton.h"
#include "ComponentIcon.h"
#include "Theme.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorPalette";
constexpr int kSpace = 6; // at 96 DPI

std::wstring Lower(std::wstring text)
{
    std::ranges::transform(text, text.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return text;
}

} // namespace

bool PaletteView::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

bool PaletteView::Create(HWND parent, int id, Owner& owner)
{
    owner_ = &owner;
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, nullptr, WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, this)) {
        return false;
    }
    edit_ = CreateWindowExW(WS_EX_CLIENTEDGE, WC_EDITW, nullptr, WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 0,
                            0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEdit)), instance, nullptr);
    tree_ = CreateWindowExW(0, WC_TREEVIEWW, nullptr,
                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS |
                                TVS_FULLROWSELECT | TVS_DISABLEDRAGDROP,
                            0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kTree)), instance, nullptr);
    if (!edit_ || !tree_) {
        return false;
    }
    SendMessageW(edit_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Search components"));
    TreeView_SetExtendedStyle(tree_, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    SetWindowSubclass(edit_, ChildProc, 0, reinterpret_cast<DWORD_PTR>(this));
    AddClearButton(edit_);
    SetWindowSubclass(tree_, ChildProc, 0, reinterpret_cast<DWORD_PTR>(this));
    return true;
}

LRESULT CALLBACK PaletteView::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<PaletteView*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<PaletteView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK PaletteView::ChildProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self)
{
    auto* view = reinterpret_cast<PaletteView*>(self);
    if (msg == WM_GETDLGCODE) { // IsDialogMessageW would take Escape and Enter
        const auto* message = reinterpret_cast<const MSG*>(lParam);
        const bool wanted = message && (message->wParam == VK_ESCAPE || message->wParam == VK_RETURN);
        return DefSubclassProc(hwnd, msg, wParam, lParam) | (wanted ? DLGC_WANTMESSAGE : 0);
    }
    if (msg == WM_KEYDOWN && view->OnKey(hwnd, wParam)) {
        return 0;
    }
    if (msg == WM_CHAR && (wParam == VK_ESCAPE || wParam == VK_RETURN)) {
        return 0; // no beep
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, ChildProc, id);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT PaletteView::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_SIZE:
        Layout();
        return 0;
    case WM_ERASEBKGND: {
        RECT client{};
        GetClientRect(hwnd_, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client, Theme::Brush(Theme::Colors().face));
        return TRUE;
    }
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case WM_SHOWWINDOW:
        if (wParam && !TreeView_GetRoot(tree_)) { // reading the pages takes a moment
            Fill();
        }
        break;
    case WM_COMMAND:
        if (LOWORD(wParam) == kEdit && HIWORD(wParam) == EN_CHANGE) {
            Fill();
        }
        return 0;
    case WM_NOTIFY: {
        const auto* header = reinterpret_cast<const NMHDR*>(lParam);
        if (header->hwndFrom != tree_ || updating_) {
            break;
        }
        if (header->code == TVN_SELCHANGEDW) {
            if (const vcl::Creation* component = Selected()) {
                owner_->OnPaletteChoose(*component);
            }
            return 0;
        }
        if (header->code == NM_DBLCLK) {
            if (const vcl::Creation* component = Selected()) {
                owner_->OnPaletteAdd(*component);
                return TRUE;
            }
        }
        break;
    }
    case WM_NCDESTROY:
        if (icons_) {
            ImageList_Destroy(icons_);
            icons_ = nullptr;
        }
        break;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

bool PaletteView::OnKey(HWND from, WPARAM key)
{
    switch (key) {
    case VK_ESCAPE:
        if (from == edit_ && GetWindowTextLengthW(edit_) > 0) {
            SetWindowTextW(edit_, L"");
        } else {
            owner_->OnPaletteLeave();
        }
        return true;
    case VK_DOWN:
        if (from == edit_) {
            SetFocus(tree_);
            return true;
        }
        return false;
    case VK_RETURN:
        if (from == edit_) { // the first one that was found
            const HTREEITEM page = TreeView_GetRoot(tree_);
            if (const HTREEITEM first = page && GetWindowTextLengthW(edit_) > 0 ? TreeView_GetChild(tree_, page) : nullptr) {
                TreeView_SelectItem(tree_, first);
                SetFocus(tree_);
            }
        } else if (const vcl::Creation* component = Selected()) {
            owner_->OnPaletteAdd(*component);
        }
        return true;
    default:
        return false;
    }
}

const vcl::Creation* PaletteView::Selected() const
{
    TVITEMW item{};
    item.mask  = TVIF_PARAM;
    item.hItem = TreeView_GetSelection(tree_);
    return item.hItem && TreeView_GetItem(tree_, &item) ? reinterpret_cast<const vcl::Creation*>(item.lParam) : nullptr;
}

void PaletteView::Release()
{
    updating_ = true;
    TreeView_SelectItem(tree_, nullptr);
    updating_ = false;
}

/// Without a text to search all pages, closed but for the first one.
void PaletteView::Fill()
{
    std::wstring wanted(static_cast<size_t>(GetWindowTextLengthW(edit_)) + 1, L'\0');
    wanted.resize(static_cast<size_t>(GetWindowTextW(edit_, wanted.data(), static_cast<int>(wanted.size()))));
    wanted = Lower(wanted);
    if (!icons_) {
        UpdateIcons();
    }
    std::map<const vcl::Creation*, int> pictures;
    for (size_t i = 0; i < classes_.size(); ++i) {
        pictures[classes_[i]] = static_cast<int>(i) + 1;
    }
    updating_ = true;
    SendMessageW(tree_, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(tree_);
    const auto insert = [this](HTREEITEM parent, const std::wstring& text, int picture, const vcl::Creation* component) {
        TVINSERTSTRUCTW item{};
        item.hParent             = parent;
        item.hInsertAfter        = TVI_LAST;
        item.item.mask           = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
        item.item.pszText        = const_cast<wchar_t*>(text.c_str());
        item.item.iImage         = picture;
        item.item.iSelectedImage = picture;
        item.item.lParam         = reinterpret_cast<LPARAM>(component);
        return TreeView_InsertItem(tree_, &item);
    };
    bool first = true;
    for (const vcl::PalettePage& page : vcl::PalettePages()) {
        const bool all = Lower(page.name).find(wanted) != std::wstring::npos;
        HTREEITEM parent = nullptr;
        for (const vcl::Creation* component : page.classes) {
            if (!all && Lower(component->className).find(wanted) == std::wstring::npos) {
                continue;
            }
            if (!parent) {
                parent = insert(TVI_ROOT, page.name, 0, nullptr);
            }
            insert(parent, component->className, pictures[component], component);
        }
        if (parent && (first || !wanted.empty())) {
            TreeView_Expand(tree_, parent, TVE_EXPAND);
            first = false;
        }
    }
    if (const HTREEITEM root = TreeView_GetRoot(tree_)) {
        TreeView_SelectSetFirstVisible(tree_, root);
    }
    SendMessageW(tree_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(tree_, nullptr, TRUE);
    updating_ = false;
}

void PaletteView::UpdateIcons()
{
    classes_.clear();
    std::vector<const vcl::Class*> types{vcl::FindClass(L"TCustomPanel")}; // for the pages
    for (const vcl::PalettePage& page : vcl::PalettePages()) {
        for (const vcl::Creation* component : page.classes) {
            classes_.push_back(component);
            types.push_back(vcl::FindClass(component->className));
        }
    }
    const HIMAGELIST previous = icons_;
    icons_ = form::CreateComponentIcons(types, Scale(16), Theme::IsDark());
    TreeView_SetImageList(tree_, icons_, TVSIL_NORMAL);
    if (previous) {
        ImageList_Destroy(previous);
    }
}

void PaletteView::Layout()
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    const int space  = Scale(kSpace);
    const int height = metrics.tmHeight + Scale(8);
    MoveWindow(edit_, space, space, std::max(0L, client.right - 2 * space), height, TRUE);
    const int top = height + 2 * space;
    MoveWindow(tree_, 0, top, client.right, std::max(0L, client.bottom - top), TRUE);
}

void PaletteView::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    SendMessageW(tree_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    TreeView_SetItemHeight(tree_, Scale(20));
    if (icons_) {
        UpdateIcons();
    }
    Layout();
}

void PaletteView::ApplyTheme()
{
    Theme::ApplyToControl(edit_);
    Theme::ApplyToControl(tree_);
    if (icons_) {
        UpdateIcons();
    }
    InvalidateRect(hwnd_, nullptr, TRUE);
}
