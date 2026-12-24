#include "FormDesigner.h"

#include <windowsx.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <utility>

#include "DfmEdit.h"
#include "Project.h"
#include "StringsDialog.h"
#include "Theme.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorFormPanel";
constexpr int kTreeId     = 1;
constexpr int kGridId     = 2;
constexpr int kTabsId     = 3;
constexpr int kSplitter   = 5;   // at 96 DPI
constexpr size_t kMaxOpen = 400; // rows; a larger structure opens with the form alone

/// What stands for an item in the structure besides its number.
std::wstring ItemText(const dfm::Owner& item, const std::wstring& standard)
{
    for (const wchar_t* name : {L"Caption", L"Title.Caption", L"Text", L"DisplayName", L"FieldName", L"Name"}) {
        const dfm::Property* property = item.Find(name);
        if (property && property->value.kind == dfm::Value::Kind::String && !property->value.text.empty()) {
            return property->value.text;
        }
    }
    return standard;
}

} // namespace

bool FormDesigner::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = PanelProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0 && FormView::Register(instance) && PropertyGrid::Register(instance);
}

bool FormDesigner::Create(HWND parent, int viewId, int panelId, Owner& owner)
{
    owner_ = &owner;
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!view_.Create(parent, viewId, *this) ||
        !CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, nullptr, WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(panelId)), instance, this)) {
        return false;
    }
    tree_ = CreateWindowExW(0, WC_TREEVIEWW, nullptr,
                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS |
                                TVS_FULLROWSELECT,
                            0, 0, 0, 0, panel_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kTreeId)), instance, nullptr);
    if (!tree_) {
        return false;
    }
    TreeView_SetExtendedStyle(tree_, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    return grid_.Create(panel_, kGridId, *this) && tabs_.Create(panel_, kTabsId, {L"Properties", L"Events"});
}

LRESULT CALLBACK FormDesigner::PanelProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<FormDesigner*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->panel_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<FormDesigner*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT FormDesigner::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_SIZE:
        LayoutPanel();
        return 0;
    case WM_ERASEBKGND: {
        RECT client{};
        GetClientRect(panel_, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client, Theme::Brush(Theme::Colors().face));
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == kTabsId) {
            ShowRows();
        }
        return 0;
    case WM_NOTIFY: {
        const auto* header = reinterpret_cast<const NMHDR*>(lParam);
        if (header->hwndFrom != tree_) {
            break;
        }
        if (header->code == TVN_SELCHANGEDW && !updating_) {
            const auto index = static_cast<size_t>(reinterpret_cast<const NMTREEVIEWW*>(lParam)->itemNew.lParam);
            if (index < nodes_.size()) {
                const Node node = nodes_[index];
                updating_ = true; // the tree stays where the user is
                Select(node.selection);
                if (!node.collection.empty()) {
                    tabs_.SetActive(0);
                    ShowRows();
                    grid_.Select(node.collection);
                }
                updating_ = false;
            }
            return 0;
        }
        if (header->code == NM_RETURN) {
            SetFocus(grid_.Handle());
            return TRUE;
        }
        break;
    }
    case WM_CONTEXTMENU:
        if (reinterpret_cast<HWND>(wParam) == tree_) {
            POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (point.x == -1 && point.y == -1) { // opened with the keyboard
                RECT item{};
                if (const HTREEITEM selected = TreeView_GetSelection(tree_)) {
                    TreeView_GetItemRect(tree_, selected, &item, TRUE);
                }
                point = {item.left, item.bottom};
                ClientToScreen(tree_, &point);
            } else {
                TVHITTESTINFO hit{point};
                ScreenToClient(tree_, &hit.pt);
                if (const HTREEITEM item = TreeView_HitTest(tree_, &hit)) {
                    TreeView_SelectItem(tree_, item);
                }
            }
            ShowMenu(point, false);
            return 0;
        }
        break;
    case WM_SETCURSOR: {
        POINT point{};
        GetCursorPos(&point);
        ScreenToClient(panel_, &point);
        const RECT splitter = SplitterRect();
        if (LOWORD(lParam) == HTCLIENT && PtInRect(&splitter, point)) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
            return TRUE;
        }
        break;
    }
    case WM_LBUTTONDOWN: {
        const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        const RECT splitter = SplitterRect();
        if (PtInRect(&splitter, point)) {
            SetCapture(panel_);
            dividing_   = true;
            dragOffset_ = point.y - splitter.top;
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (dividing_) {
            RECT client{};
            GetClientRect(panel_, &client);
            structureHeight_ = std::clamp(MulDiv(GET_Y_LPARAM(lParam) - dragOffset_, 100, std::max(1L, client.bottom)),
                                          kMinStructure, kMaxStructure);
            LayoutPanel();
        }
        return 0;
    case WM_LBUTTONUP:
        if (dividing_) {
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        dividing_ = false;
        return 0;
    default:
        break;
    }
    return DefWindowProcW(panel_, msg, wParam, lParam);
}

// --- Content ---

void FormDesigner::Show(const std::filesystem::path& path, const std::string& bytes, bool editable)
{
    const bool same = EqualNoCase(path.native(), path_.native());
    if (same && bytes == bytes_ && editable == editable_ && (model_ || !problem_.empty())) {
        return;
    }
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    path_     = path;
    bytes_    = bytes;
    editable_ = editable;
    std::optional<form::Model> model;
    problem_.clear();
    try {
        model = form::Load(
            path, bytes,
            [this](const std::filesystem::path& from, const std::wstring& include) {
                return owner_->OnFindHeader(from, include);
            },
            [this](const std::filesystem::path& file, std::string& content) { return owner_->OnReadForm(file, content); });
        if (EncodeTextFile(model->document->file.text, model->document->file) != bytes) {
            editable_ = false; // a change would alter other places as well
        }
    } catch (const xml::Error& error) {
        problem_ = error.Message();
    }
    if (model) {
        view_.SetEditable(editable_);
        view_.Show(*model, same); // before the old one goes
        model_ = std::move(model);
        view_.Show(*model_, true);
    } else {
        if (dfm::IsBinary(bytes)) {
            problem_ = L"This form is stored in the binary format. To make it a text, open it in C++Builder and choose "
                       L"Text DFM in the context menu of the form.";
        } else {
            problem_ += L"\n\nThe tab Text below shows the file.";
        }
        view_.ShowProblem(L"\n" + path.wstring() + L"\n\n" + problem_);
        model_.reset();
    }
    if (!same) {
        selection_ = {};
    }
    // What does not exist any more gives way to what it was in.
    while (model_ && !form::Resolve(*model_, selection_).component) {
        if (!selection_.items.empty()) {
            selection_.items.pop_back();
        } else if (!selection_.path.empty()) {
            selection_.path.pop_back();
        }
        if (selection_.path.empty()) {
            selection_ = {form::Model::PathOf(*model_->root), {}};
            break;
        }
    }
    ShowStructure();
    if (model_) {
        view_.Select(model_->FindPath(selection_.path));
    }
    ShowRows();
    SetCursor(previous);
    owner_->OnFormStatus();
}

void FormDesigner::Clear()
{
    if (path_.empty()) {
        return;
    }
    grid_.FinishEdit();
    view_.Clear();
    model_.reset();
    path_.clear();
    bytes_.clear();
    problem_.clear();
    selection_ = {};
    ShowStructure();
    ShowRows();
}

void FormDesigner::Select(form::Selection selection)
{
    if (!model_ || selection == selection_) {
        return;
    }
    const form::Component* component = model_->FindPath(selection.path);
    if (!component) {
        return;
    }
    selection_ = std::move(selection);
    view_.Select(component);
    SelectNode();
    ShowRows();
    owner_->OnFormStatus();
}

void FormDesigner::ShowRows()
{
    if (!model_) {
        grid_.Show({}, {}, false);
        return;
    }
    const form::Target target = form::Resolve(*model_, selection_);
    std::wstring title = target.component ? target.component->name : L"";
    for (const auto& [collection, index] : selection_.items) {
        title += std::format(L".{}[{}]", collection, index);
    }
    if (!target.className.empty()) {
        title += L": " + target.className;
    }
    // An item of an ancestor can only be changed there.
    const bool editable = editable_ && (!target.shown || target.own);
    grid_.Show(title, form::Rows(*model_, target, tabs_.Active() == 1, expanded_), editable);
}

// --- Structure ---

void FormDesigner::AppendItems(const form::Selection& owner, const std::vector<const dfm::Owner*>& layers, int depth,
                               std::vector<Node>& nodes) const
{
    std::set<std::wstring> seen;
    for (const dfm::Owner* layer : layers) {
        for (const dfm::Property& property : layer->properties) {
            if (property.value.kind != dfm::Value::Kind::Collection || !seen.insert(property.name).second ||
                property.value.items.empty()) {
                continue;
            }
            nodes.push_back({owner, property.name, property.name, depth});
            for (size_t i = 0; i < property.value.items.size(); ++i) {
                form::Selection item = owner;
                item.items.emplace_back(property.name, i);
                const std::wstring text = ItemText(property.value.items[i], form::Resolve(*model_, item).className);
                nodes.push_back({item, L"", std::format(L"{} - {}", i, text), depth + 1});
                AppendItems(item, {&property.value.items[i]}, depth + 2, nodes);
            }
        }
    }
}

void FormDesigner::AppendNodes(const form::Component& component, int depth, std::vector<Node>& nodes) const
{
    const form::Selection selection{form::Model::PathOf(component), {}};
    nodes.push_back({selection, L"",
                     component.name.empty() ? component.className : component.name + L": " + component.className, depth});
    AppendItems(selection, {component.layers.begin(), component.layers.end()}, depth + 1, nodes);
    for (const auto& child : component.children) {
        AppendNodes(*child, depth + 1, nodes);
    }
}

void FormDesigner::ShowStructure()
{
    std::vector<Node> nodes;
    if (model_) {
        AppendNodes(*model_->root, 0, nodes);
    }
    if (nodes == nodes_) {
        SelectNode();
        return;
    }
    // The user may have opened or closed some of them.
    std::set<std::pair<std::vector<std::wstring>, std::wstring>> closed;
    std::set<std::pair<std::vector<std::wstring>, std::wstring>> open;
    for (size_t i = 0; i < nodes_.size() && i < items_.size(); ++i) {
        if (!TreeView_GetChild(tree_, items_[i])) {
            continue;
        }
        const bool expanded = TreeView_GetItemState(tree_, items_[i], TVIS_EXPANDED) & TVIS_EXPANDED;
        (expanded ? open : closed).insert({nodes_[i].selection.path, nodes_[i].collection});
    }
    const bool changed = !nodes_.empty() && !nodes.empty() &&
                         nodes_.front().selection.path == nodes.front().selection.path;
    const bool before = std::exchange(updating_, true);
    SendMessageW(tree_, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(tree_);
    nodes_ = std::move(nodes);
    items_.clear();
    std::vector<HTREEITEM> parents;
    for (size_t i = 0; i < nodes_.size(); ++i) {
        const Node& node = nodes_[i];
        parents.resize(static_cast<size_t>(node.depth));
        TVINSERTSTRUCTW insert{};
        insert.hParent      = parents.empty() ? TVI_ROOT : parents.back();
        insert.hInsertAfter = TVI_LAST;
        insert.item.mask    = TVIF_TEXT | TVIF_PARAM;
        insert.item.pszText = const_cast<wchar_t*>(node.text.c_str());
        insert.item.lParam  = static_cast<LPARAM>(i);
        items_.push_back(TreeView_InsertItem(tree_, &insert));
        parents.push_back(items_.back());
    }
    for (size_t i = 0; i < nodes_.size(); ++i) {
        const Node& node = nodes_[i];
        const std::pair key{node.selection.path, node.collection};
        const bool standard = node.collection.empty() && node.selection.items.empty() &&
                              (nodes_.size() <= kMaxOpen || node.depth == 0);
        if (changed && node.selection.items.empty() ? open.contains(key) || (standard && !closed.contains(key)) : standard) {
            TreeView_Expand(tree_, items_[i], TVE_EXPAND);
        }
    }
    SendMessageW(tree_, WM_SETREDRAW, TRUE, 0);
    updating_ = before;
    InvalidateRect(tree_, nullptr, TRUE);
    SelectNode();
    if (!changed && !items_.empty()) {
        TreeView_SelectSetFirstVisible(tree_, items_.front());
    }
}

void FormDesigner::SelectNode()
{
    if (updating_) {
        return;
    }
    const auto node = std::ranges::find_if(nodes_, [this](const Node& other) {
        return other.collection.empty() && other.selection == selection_;
    });
    if (node == nodes_.end()) {
        return;
    }
    const HTREEITEM item = items_[static_cast<size_t>(node - nodes_.begin())];
    if (TreeView_GetSelection(tree_) != item) {
        updating_ = true;
        TreeView_SelectItem(tree_, item);
        updating_ = false;
    }
}

// --- What the user does ---

void FormDesigner::OnViewSelect(const form::Component& component)
{
    Select({form::Model::PathOf(component), {}});
}

void FormDesigner::OnViewPlace(const form::Component& component, const RECT& from, const RECT& to)
{
    if (selection_.path != form::Model::PathOf(component)) {
        return;
    }
    selection_.items.clear();
    std::vector<form::Assignment> assignments;
    // The stored value changes by as much as the shown one, which can differ because of anchors.
    const auto change = [&](const wchar_t* name, LONG before, LONG after) {
        if (before != after) {
            const long long value = component.Integer(name, before) + after - before;
            assignments.push_back({name, dfm::Text(std::to_string(value))});
        }
    };
    if (component.parent) {
        change(L"Left", from.left, to.left);
        change(L"Top", from.top, to.top);
        change(L"Width", from.right - from.left, to.right - to.left);
        change(L"Height", from.bottom - from.top, to.bottom - to.top);
    } else {
        const auto name = [&component](const wchar_t* client, const wchar_t* outer) {
            return component.Find(client) || (!component.Find(outer) && component.Is(L"TCustomForm")) ? client : outer;
        };
        change(name(L"ClientWidth", L"Width"), from.right, to.right);
        change(name(L"ClientHeight", L"Height"), from.bottom, to.bottom);
    }
    Change(assignments);
}

void FormDesigner::OnViewEnter()
{
    if (IsWindowVisible(grid_.Handle())) {
        SetFocus(grid_.Handle());
    }
}

std::wstring FormDesigner::OnGridValue(const form::Row& row, const std::wstring& value)
{
    if (!model_) {
        return {};
    }
    try {
        Change(form::Enter(*model_, form::Resolve(*model_, selection_), row, value));
    } catch (const xml::Error& error) {
        return error.Message();
    }
    return {};
}

void FormDesigner::OnGridExpand(const form::Row& row, bool expand)
{
    if (expand) {
        expanded_.insert(row.path);
    } else {
        expanded_.erase(row.path);
    }
    ShowRows();
}

void FormDesigner::OnGridReset(const form::Row& row)
{
    if (!model_ || !row.own) {
        owner_->OnFormMessage(row.inherited ? L"This value comes from an ancestor." : L"");
        return;
    }
    Change(form::Reset(form::Resolve(*model_, selection_), row));
}

void FormDesigner::OnGridDialog(const form::Row& row)
{
    if (!model_) {
        return;
    }
    const form::Target target = form::Resolve(*model_, selection_);
    const std::vector<std::wstring> before = form::StringsOf(target, row);
    const std::optional<std::vector<std::wstring>> after =
        EditStrings(GetAncestor(panel_, GA_ROOT), target.component->name + L"." + row.name, before, false);
    if (after && *after != before) {
        Change(form::EnterStrings(target, row, *after));
    }
}

/// Changes the text for the selection. Returns false if nothing has changed.
bool FormDesigner::Change(const std::vector<form::Assignment>& assignments)
{
    if (!model_ || !editable_ || assignments.empty()) {
        return false;
    }
    std::string after;
    try {
        after = EncodeTextFile(form::Apply(*model_, selection_, assignments), model_->document->file);
    } catch (const xml::Error& error) {
        MessageBeep(MB_ICONERROR);
        owner_->OnFormMessage(error.Message());
        return false;
    }
    return after != bytes_ && owner_->OnFormEdit(path_, std::string(bytes_), after);
}

/// For the selection or, with the property, for the selected row.
void FormDesigner::ShowMenu(POINT point, bool property)
{
    if (!model_) {
        return;
    }
    enum : UINT { kText = 1, kParent, kEdit, kReset };
    const form::Component* component = model_->FindPath(selection_.path);
    const form::Row* row = property ? grid_.Selected() : nullptr;
    HMENU menu = CreatePopupMenu();
    if (row) {
        AppendMenuW(menu, MF_STRING | (row->own && editable_ && !row->readOnly ? 0u : MF_GRAYED), kReset,
                    row->own && component && component->Inherited(row->path) && selection_.items.empty()
                        ? L"&Reset to Inherited\tDel"
                        : L"&Reset to Default\tDel");
    } else {
        AppendMenuW(menu, MF_STRING | (component && component->parent ? 0u : MF_GRAYED), kParent, L"Select &Parent\tEsc");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (SelectedPosition() ? 0u : MF_GRAYED), kText, L"View as &Text\tAlt+F12");
    const auto command = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x,
                                                          point.y, 0, panel_, nullptr));
    DestroyMenu(menu);
    if (command == kText) {
        owner_->OnShowFormText();
    } else if (command == kParent && component && component->parent) {
        OnViewSelect(*component->parent);
    } else if (command == kReset && grid_.Selected()) {
        OnGridReset(form::Row(*grid_.Selected()));
    }
}

// --- Places in the text ---

void FormDesigner::Reveal(const TextPosition& position)
{
    if (!model_) {
        return;
    }
    const std::string& text = model_->document->file.text;
    size_t offset = 0;
    for (size_t line = 0; line < position.line && offset != std::string::npos; ++line) {
        offset = text.find('\n', offset);
        offset += offset != std::string::npos;
    }
    if (offset != std::string::npos) {
        Reveal(offset + position.column); // the names before it have no other characters than ASCII mostly
    }
}

void FormDesigner::Reveal(size_t offset)
{
    if (model_) { // the spaces before a component belong to it
        offset = std::min(model_->document->file.text.find_first_not_of(" \t", offset), model_->document->file.text.size());
    }
    if (const form::Component* component = model_ ? model_->At(offset) : nullptr) {
        OnViewSelect(*component);
    }
}

std::optional<TextPosition> FormDesigner::SelectedPosition() const
{
    const form::Target target = model_ ? form::Resolve(*model_, selection_) : form::Target();
    if (!target.component || !target.component->own) {
        return std::nullopt;
    }
    const std::string& text = model_->document->file.text;
    const size_t at    = target.own ? target.own->span.begin : target.component->own->span.begin;
    const size_t line  = at == 0 ? 0 : text.rfind('\n', at - 1) + 1; // npos + 1 is 0
    const size_t begin = std::min(text.find_first_not_of(" \t", line), text.size());
    const size_t end   = std::min(text.find_first_of("\r\n", begin), text.size());
    return TextPosition{static_cast<size_t>(std::ranges::count(text.substr(0, line), '\n')), begin - line,
                        FromUtf8(text.substr(begin, end - begin)).size()};
}

// --- Status bar ---

std::wstring FormDesigner::SelectionText() const
{
    const form::Component* component = model_ ? model_->FindPath(selection_.path) : nullptr;
    if (!component) {
        return {};
    }
    std::wstring text = component->name;
    if (const std::optional<RECT> bounds = view_.BoundsOf(*component)) {
        const bool icon = component->parent && !component->control;
        text += component->parent ? std::format(L"  {}, {}", bounds->left, bounds->top) : L"";
        text += icon ? L"" : std::format(L"  {} \u00D7 {}", bounds->right - bounds->left, bounds->bottom - bounds->top);
    }
    return text;
}

std::wstring FormDesigner::Description() const
{
    if (!model_) {
        return {};
    }
    if (!model_->missing.empty()) {
        return L"The form of " + model_->missing + L" was not found";
    }
    return model_->ancestorNames.empty() ? L"" : L"Derived from " + model_->ancestorNames.front();
}

void FormDesigner::ShowZoomMenu(POINT point)
{
    constexpr int kPercents[]{50, 75, 100, 125, 150, 200, 300, 400};
    HMENU menu = CreatePopupMenu();
    for (const int percent : kPercents) {
        const std::wstring text = std::format(L"{}%{}", percent, percent == 100 ? L"\tCtrl+0" : L"");
        AppendMenuW(menu, MF_STRING | (percent == Zoom() ? MF_CHECKED : 0u), static_cast<UINT_PTR>(percent), text.c_str());
    }
    const int percent = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_BOTTOMALIGN, point.x, point.y, 0, panel_,
                                       nullptr);
    DestroyMenu(menu);
    if (percent > 0) {
        SetZoom(percent);
    }
}

// --- Windows ---

void FormDesigner::SetVisible(bool view, bool panel)
{
    view_.SetVisible(view);
    ShowWindow(panel_, panel ? SW_SHOWNA : SW_HIDE);
}

void FormDesigner::MovePanel(const RECT& area)
{
    MoveWindow(panel_, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top),
               TRUE);
}

RECT FormDesigner::SplitterRect() const
{
    RECT client{};
    GetClientRect(panel_, &client);
    const int top = MulDiv(client.bottom, std::clamp(structureHeight_, kMinStructure, kMaxStructure), 100);
    return {0, top, client.right, top + Scale(kSplitter)};
}

void FormDesigner::LayoutPanel()
{
    if (!tabs_.Handle()) {
        return;
    }
    RECT client{};
    GetClientRect(panel_, &client);
    const RECT splitter = SplitterRect();
    const int bottom = std::max<int>(splitter.bottom, client.bottom - tabs_.Height());
    MoveWindow(tree_, 0, 0, client.right, splitter.top, TRUE);
    MoveWindow(grid_.Handle(), 0, splitter.bottom, client.right, bottom - splitter.bottom, TRUE);
    MoveWindow(tabs_.Handle(), 0, bottom, client.right, client.bottom - bottom, TRUE);
    InvalidateRect(panel_, nullptr, TRUE);
}

void FormDesigner::SetFont(HFONT font, UINT dpi)
{
    dpi_ = dpi;
    SendMessageW(tree_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    TreeView_SetItemHeight(tree_, Scale(20));
    view_.SetFont(font, dpi);
    grid_.SetFont(font, dpi);
    tabs_.SetFont(font, dpi);
    LayoutPanel();
}

void FormDesigner::ApplyTheme()
{
    view_.ApplyTheme();
    Theme::ApplyToControl(tree_);
    grid_.ApplyTheme();
    tabs_.ApplyTheme();
}
