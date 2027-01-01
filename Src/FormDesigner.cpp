#include "FormDesigner.h"

#include <windowsx.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <utility>

#include "ClearButton.h"
#include "DfmEdit.h"
#include "Project.h"
#include "StringsDialog.h"
#include "Theme.h"
#include "resource.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorFormPanel";
constexpr int kTreeId     = 1;
constexpr int kGridId     = 2;
constexpr int kTabsId     = 3;
constexpr int kPaletteId  = 4;
constexpr int kFilterId   = 5;
constexpr int kMinFilter  = 110; // at 96 DPI; with less room it goes below the tabs
constexpr int kSplitter   = 5;   // at 96 DPI
constexpr size_t kMaxOpen = 400; // rows; a larger structure opens with the form alone

/// What stands for an item in the structure besides its number.
std::wstring ItemText(const form::Model& model, const dfm::Owner& item, const std::wstring& standard)
{
    const auto nameIn = [&item](std::wstring_view name) {
        const dfm::Property* property = item.Find(name);
        return property && property->value.kind == dfm::Value::Kind::Name ? property->value.text : std::wstring();
    };
    if (standard == L"TActionBarItem") { // as C++Builder shows it
        const std::wstring bar = nameIn(L"ActionBar");
        return bar.empty() ? L"ActionBar" : L"ActionBar ->" + bar;
    }
    if (standard == L"TActionClientItem") {
        const dfm::Property* caption = item.Find(L"Caption");
        if (EqualNoCase(nameIn(L"CommandStyle"), L"csSeparator") || (caption && caption->value.text == L"-")) {
            return L"Separator";
        }
    }
    for (const wchar_t* name : {L"Caption", L"Title.Caption", L"Text", L"DisplayName", L"FieldName", L"Name"}) {
        const dfm::Property* property = item.Find(name);
        if (property && property->value.kind == dfm::Value::Kind::String && !property->value.text.empty()) {
            return property->value.text;
        }
    }
    // What has no text goes by what it is for.
    if (const std::wstring action = nameIn(L"Action"); !action.empty()) {
        std::wstring text = action;
        form::ForEach(*model.root, [&](const form::Component& component) {
            if (EqualNoCase(component.name, action) && !component.Text(L"Caption").empty()) {
                text = component.Text(L"Caption");
            }
        });
        return text;
    }
    for (const wchar_t* name : {L"CommandProperties.ContainedControl", L"Page"}) {
        if (std::wstring text = nameIn(name); !text.empty()) {
            return text;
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
    return RegisterClassExW(&wc) != 0 && FormView::Register(instance) && PropertyGrid::Register(instance) &&
           PaletteView::Register(instance);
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
    SetWindowSubclass(tree_, TreeProc, 0, reinterpret_cast<DWORD_PTR>(this));
    filter_ = CreateWindowExW(WS_EX_CLIENTEDGE, WC_EDITW, nullptr, WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 0,
                              0, panel_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kFilterId)), instance, nullptr);
    if (!filter_) {
        return false;
    }
    SendMessageW(filter_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Filter"));
    SetWindowSubclass(filter_, FilterProc, 0, reinterpret_cast<DWORD_PTR>(this));
    AddClearButton(filter_);
    tabs_.PlaceAbove();
    if (!grid_.Create(panel_, kGridId, *this) || !palette_.Create(panel_, kPaletteId, *this) ||
        !tabs_.Create(panel_, kTabsId, {L"Properties", L"Events", L"Palette"})) {
        return false;
    }
    ShowPage();
    return true;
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

LRESULT CALLBACK FormDesigner::FilterProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self)
{
    auto* designer = reinterpret_cast<FormDesigner*>(self);
    const bool leaves = wParam == VK_ESCAPE || wParam == VK_RETURN;
    if (msg == WM_GETDLGCODE) { // IsDialogMessageW would take Escape and Enter
        const auto* message = reinterpret_cast<const MSG*>(lParam);
        const bool wanted = message && (message->wParam == VK_ESCAPE || message->wParam == VK_RETURN);
        return DefSubclassProc(hwnd, msg, wParam, lParam) | (wanted ? DLGC_WANTMESSAGE : 0);
    }
    if (msg == WM_KEYDOWN && (leaves || wParam == VK_DOWN)) {
        if (wParam != VK_ESCAPE) {
            SetFocus(designer->grid_.Handle());
        } else if (GetWindowTextLengthW(hwnd) > 0) {
            SetWindowTextW(hwnd, L"");
        } else {
            designer->OnGridLeave();
        }
        return 0;
    }
    if (msg == WM_CHAR && leaves) {
        return 0; // no beep
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, FilterProc, id);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

/// A tree view has only one selected item. The others are drawn by OnTreeDraw().
LRESULT CALLBACK FormDesigner::TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self)
{
    auto* designer = reinterpret_cast<FormDesigner*>(self);
    if (msg == WM_GETDLGCODE) { // IsDialogMessageW would take Enter
        const auto* message = reinterpret_cast<const MSG*>(lParam);
        return DefSubclassProc(hwnd, msg, wParam, lParam) |
               (message && message->wParam == VK_RETURN ? DLGC_WANTMESSAGE : 0);
    }
    if (msg == WM_KEYDOWN) {
        using enum FormView::Command;
        const bool control = GetKeyState(VK_CONTROL) < 0;
        if (wParam == VK_INSERT && !control && GetKeyState(VK_SHIFT) >= 0) {
            if (const std::vector<ItemCommand> commands = designer->AddCommands(); !commands.empty()) {
                designer->Try(commands.front().run);
                return 0;
            }
        }
        if (control && (wParam == VK_UP || wParam == VK_DOWN) && designer->CanMoveItems(wParam == VK_UP)) {
            designer->Try([&] { designer->MoveItems(wParam == VK_UP); });
            return 0;
        }
        const std::optional<FormView::Command> command = wParam == VK_DELETE && !control ? std::optional(Delete)
                                                         : wParam == VK_F2               ? std::optional(Rename)
                                                         : !control                      ? std::nullopt
                                                         : wParam == 'X'                 ? std::optional(Cut)
                                                         : wParam == 'C'                 ? std::optional(Copy)
                                                         : wParam == 'V'                 ? std::optional(Paste)
                                                         : wParam == 'H'                 ? std::optional(ToggleIcons)
                                                                                         : std::nullopt;
        if (command) {
            designer->OnViewCommand(*command);
            return 0;
        }
    }
    if (msg == WM_LBUTTONDOWN && (wParam & (MK_CONTROL | MK_SHIFT))) {
        TVHITTESTINFO hit{{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}};
        TreeView_HitTest(hwnd, &hit);
        if (hit.hItem && !(hit.flags & TVHT_ONITEMBUTTON)) {
            SetFocus(hwnd);
            designer->ExtendSelection(hit.hItem, wParam & MK_SHIFT);
            return 0;
        }
    }
    if (msg == WM_LBUTTONDBLCLK) { // on what cannot be expanded
        TVHITTESTINFO hit{{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}};
        const HTREEITEM item = TreeView_HitTest(hwnd, &hit);
        const Node* node = item && (hit.flags & TVHT_ONITEM) && !TreeView_GetChild(hwnd, item) ? designer->NodeOf(item) : nullptr;
        if (node && node->collection.empty() && node->selection == designer->selection_ && !designer->Several()) {
            designer->OpenDefaultEvent();
            return 0;
        }
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, TreeProc, id);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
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
            ShowPage();
        } else if (LOWORD(wParam) == kFilterId && HIWORD(wParam) == EN_CHANGE) {
            ShowRows();
        }
        return 0;
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case kJumpMessage:
        owner_->OnShowCode(jump_.first, jump_.second);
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
                    tabs_.SetActive(kPropertiesTab);
                    ShowPage();
                    NeedRow(node.collection);
                    grid_.Select(node.collection);
                }
                updating_ = false;
            }
            return 0;
        }
        if (header->code == TVN_BEGINDRAGW) {
            const Node* node = NodeOf(reinterpret_cast<const NMTREEVIEWW*>(lParam)->itemNew.hItem);
            if (node && editable_ && node->collection.empty() && node->selection.items.empty() && node->depth > 0) {
                const bool among = node->selection == selection_ ||
                                   std::ranges::find(others_, node->selection.path) != others_.end();
                if (!among) {
                    Select(node->selection);
                }
                dropping_ = true;
                SetCapture(panel_);
            }
            return 0;
        }
        if (header->code == NM_CUSTOMDRAW) {
            return OnTreeDraw(*reinterpret_cast<NMTVCUSTOMDRAW*>(lParam));
        }
        if (header->code == NM_CLICK && (Several() || !otherItems_.empty())) { // a click on the first one selects it alone
            TVHITTESTINFO hit{};
            GetCursorPos(&hit.pt);
            ScreenToClient(tree_, &hit.pt);
            const Node* node = NodeOf(TreeView_HitTest(tree_, &hit));
            if (node && !(hit.flags & TVHT_ONITEMBUTTON)) {
                Select(node->selection);
            }
            break;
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
        if (dropping_) {
            const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            const form::Component* target = DropTarget(point);
            const auto node = std::ranges::find_if(nodes_, [&](const Node& other) {
                return target && other.collection.empty() && other.selection == form::Selection{form::Model::PathOf(*target), {}};
            });
            TreeView_SelectDropTarget(tree_, node != nodes_.end() ? items_[static_cast<size_t>(node - nodes_.begin())] : nullptr);
            SetCursor(LoadCursorW(nullptr, target ? IDC_ARROW : IDC_NO));
            return 0;
        }
        if (dividing_) {
            RECT client{};
            GetClientRect(panel_, &client);
            structureHeight_ = std::clamp(MulDiv(GET_Y_LPARAM(lParam) - dragOffset_, 100, std::max(1L, client.bottom)),
                                          kMinStructure, kMaxStructure);
            LayoutPanel();
        }
        return 0;
    case WM_LBUTTONUP:
        if (dropping_) {
            const form::Component* target = DropTarget({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            FinishDrop(false);
            if (target) {
                Try([&] { MoveInto(*target); });
            }
        } else if (dividing_) {
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        dividing_ = false;
        FinishDrop(true);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(panel_, msg, wParam, lParam);
}

/// nullptr if the selected components cannot go there.
const form::Component* FormDesigner::DropTarget(POINT point) const
{
    TVHITTESTINFO hit{point};
    MapWindowPoints(panel_, tree_, &hit.pt, 1);
    const Node* node = NodeOf(TreeView_HitTest(tree_, &hit));
    const form::Component* target = node && model_ ? model_->FindPath(node->selection.path) : nullptr;
    if (!target) {
        return nullptr;
    }
    try {
        const form::Changed changed = form::Move(*model_, Selected(), *target);
        return changed.selection.empty() ? nullptr : target;
    } catch (const xml::Error&) {
        return nullptr;
    }
}

/// @param lost  The mouse belongs to another window already.
void FormDesigner::FinishDrop(bool lost)
{
    if (std::exchange(dropping_, false)) {
        TreeView_SelectDropTarget(tree_, nullptr);
        if (!lost) {
            ReleaseCapture();
        }
    }
}

// --- Content ---

/// The form of the file with other bytes.
form::Model FormDesigner::Load(const std::string& bytes) const
{
    return form::Load(
        path_, bytes,
        [this](const std::filesystem::path& from, const std::wstring& include) { return owner_->OnFindHeader(from, include); },
        [this](const std::filesystem::path& file, std::string& content) { return owner_->OnReadForm(file, content); });
}

void FormDesigner::Show(const std::filesystem::path& path, const std::string& bytes, bool editable)
{
    const bool same = EqualNoCase(path.native(), path_.native());
    if (same && bytes == bytes_ && editable == editable_ && (model_ || !problem_.empty())) {
        return;
    }
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    if (!same) {
        ReleaseTool();
    }
    path_     = path;
    bytes_    = bytes;
    editable_ = editable;
    std::optional<form::Model> model;
    problem_.clear();
    try {
        model = Load(bytes);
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
        others_.clear();
        otherItems_.clear();
    }
    if (model_) {
        std::erase_if(others_, [this](const form::Path& path) { return !model_->FindPath(path); });
        if (!others_.empty() && !model_->FindPath(selection_.path)) {
            selection_ = {others_.front(), {}};
            others_.erase(others_.begin());
        }
    }
    // What does not exist any more gives way to what it was in.
    while (model_ && !form::Resolve(*model_, selection_).component) {
        if (!selection_.items.empty()) {
            selection_.items.pop_back();
            otherItems_.clear();
        } else if (!selection_.path.empty()) {
            selection_.path.pop_back();
        }
        if (selection_.path.empty()) {
            selection_ = {form::Model::PathOf(*model_->root), {}};
            break;
        }
    }
    if (model_ && !otherItems_.empty()) {
        const size_t count = selection_.items.empty() ? 0 : form::CountOf(*model_, form::CollectionOf(selection_));
        std::erase_if(otherItems_, [count](size_t item) { return item >= count; });
    }
    ShowStructure();
    if (model_) {
        ShowSelection();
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
    ReleaseTool();
    view_.Clear();
    model_.reset();
    path_.clear();
    bytes_.clear();
    problem_.clear();
    selection_ = {};
    others_.clear();
    otherItems_.clear();
    ShowStructure();
    ShowRows();
}

void FormDesigner::Select(form::Selection selection, std::vector<form::Path> others, std::set<size_t> items)
{
    if (!model_ || (selection == selection_ && others == others_ && items == otherItems_) || !model_->FindPath(selection.path)) {
        return;
    }
    selection_  = std::move(selection);
    others_     = std::move(others);
    otherItems_ = std::move(items);
    ShowSelection();
    SelectNode();
    InvalidateRect(tree_, nullptr, FALSE);
    ShowRows();
    owner_->OnFormStatus();
}

void FormDesigner::ShowSelection()
{
    // What is on a ribbon or a toolbar is marked there, and not the icon of the action manager.
    const form::Component* component = others_.empty() ? model_->FindPath(selection_.path) : nullptr;
    view_.Select(view_.MarkItem(component, selection_.items) ? form::Components() : Selected());
}

void FormDesigner::SelectComponents(const form::Components& components)
{
    if (components.empty()) {
        return;
    }
    std::vector<form::Path> others;
    std::transform(components.begin() + 1, components.end(), std::back_inserter(others),
                   [](const form::Component* component) { return form::Model::PathOf(*component); });
    Select({form::Model::PathOf(*components.front()), {}}, std::move(others));
}

form::Components FormDesigner::Selected() const
{
    form::Components components;
    if (model_) {
        components.push_back(model_->FindPath(selection_.path));
        std::ranges::transform(others_, std::back_inserter(components),
                               [this](const form::Path& path) { return model_->FindPath(path); });
        std::erase(components, nullptr);
    }
    return components;
}

/// The properties, the events or the palette.
void FormDesigner::ShowPage()
{
    const bool palette = tabs_.Active() == kPaletteTab;
    if (!palette) {
        ReleaseTool();
        ShowRows();
    } else {
        grid_.FinishEdit();
    }
    ShowWindow(palette_.Handle(), palette ? SW_SHOWNA : SW_HIDE);
    ShowWindow(grid_.Handle(), palette ? SW_HIDE : SW_SHOWNA);
    if (palette && GetFocus() == filter_) {
        SetFocus(tree_);
    }
    ShowWindow(filter_, palette ? SW_HIDE : SW_SHOWNA);
    LayoutPanel();
}

/// Without spaces at the ends.
std::wstring FormDesigner::FilterText() const
{
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(filter_)) + 1, L'\0');
    text.resize(static_cast<size_t>(GetWindowTextW(filter_, text.data(), static_cast<int>(text.size()))));
    const size_t begin = text.find_first_not_of(L' ');
    return begin == std::wstring::npos ? std::wstring() : text.substr(begin, text.find_last_not_of(L' ') + 1 - begin);
}

void FormDesigner::NeedRow(const std::wstring& path)
{
    if (!grid_.Has(path) && GetWindowTextLengthW(filter_) > 0) {
        SetWindowTextW(filter_, L""); // shows the rows again
    }
}

void FormDesigner::ShowRows()
{
    if (tabs_.Active() == kPaletteTab) {
        return; // they come with the page
    }
    if (!model_) {
        grid_.Show({}, {}, false);
        return;
    }
    if (Several()) {
        const form::Components components = Selected();
        grid_.Show(std::format(L"{} components", components.size()),
                   form::Filtered(form::CommonRows(*model_, components, tabs_.Active() == kEventsTab, expanded_), FilterText()),
                   editable_);
        return;
    }
    if (!otherItems_.empty()) {
        grid_.Show(std::format(L"{} items", otherItems_.size() + 1), {}, false);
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
    std::vector<form::Row> rows = form::Rows(*model_, target, tabs_.Active() == kEventsTab, expanded_);
    if (selection_.items.empty() && tabs_.Active() == kPropertiesTab && form::WhyNotRenamed(*target.component).empty()) {
        const auto name = std::ranges::find(rows, L"Name", &form::Row::path);
        if (name != rows.end()) {
            name->readOnly = false;
            name->editor   = form::Row::Editor::Text;
        }
    }
    grid_.Show(title, form::Filtered(std::move(rows), FilterText()), editable);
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
                const std::wstring text = ItemText(*model_, property.value.items[i], form::Resolve(*model_, item).className);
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

const FormDesigner::Node* FormDesigner::NodeOf(HTREEITEM item) const
{
    const auto it = item ? std::ranges::find(items_, item) : items_.end();
    return it != items_.end() ? &nodes_[static_cast<size_t>(it - items_.begin())] : nullptr;
}

/// With a range all that is between the first selected one and the item, as far as it is visible.
void FormDesigner::ExtendSelection(HTREEITEM item, bool range)
{
    const Node* node = NodeOf(item);
    const auto isComponent = [](const Node& other) {
        return other.collection.empty() && other.selection.items.empty() && other.depth > 0;
    };
    if (model_ && node && node->collection.empty() && !node->selection.items.empty() && !selection_.items.empty() &&
        form::CollectionOf(node->selection) == form::CollectionOf(selection_)) { // several items of one collection
        const size_t index = node->selection.items.back().second;
        std::set<size_t> items = SelectedItems();
        size_t first = selection_.items.back().second;
        if (range) {
            items.clear();
            for (size_t i = std::min(first, index); i <= std::max(first, index); ++i) {
                items.insert(i);
            }
        } else if (items.erase(index) == 0) {
            items.insert(index);
        }
        if (!items.empty()) {
            first = items.contains(first) ? first : *items.begin();
            items.erase(first);
            form::Selection selection = selection_;
            selection.items.back().second = first;
            Select(std::move(selection), {}, std::move(items));
        }
        return;
    }
    if (!model_ || !node || !isComponent(*node)) {
        return;
    }
    std::vector<form::Path> paths{selection_.path};
    paths.insert(paths.end(), others_.begin(), others_.end());
    std::erase_if(paths, [this](const form::Path& path) { return path == nodes_.front().selection.path; });
    if (range && !paths.empty()) {
        paths.resize(1);
        const auto first = std::ranges::find_if(nodes_, [&](const Node& other) {
            return isComponent(other) && other.selection.path == paths.front();
        });
        auto begin = first - nodes_.begin();
        auto end   = node - nodes_.data();
        if (begin > end) {
            std::swap(begin, end);
        }
        for (auto i = begin; i <= end; ++i) {
            const Node& other = nodes_[static_cast<size_t>(i)];
            RECT place{};
            if (isComponent(other) && other.selection.path != paths.front() &&
                TreeView_GetItemRect(tree_, items_[static_cast<size_t>(i)], &place, FALSE)) {
                paths.push_back(other.selection.path);
            }
        }
    } else if (std::erase(paths, node->selection.path) == 0) {
        paths.push_back(node->selection.path);
    }
    if (paths.empty()) {
        return;
    }
    form::Selection first{paths.front(), {}};
    paths.erase(paths.begin());
    Select(std::move(first), std::move(paths));
}

LRESULT FormDesigner::OnTreeDraw(NMTVCUSTOMDRAW& draw) const
{
    if (draw.nmcd.dwDrawStage == CDDS_PREPAINT) {
        return others_.empty() && otherItems_.empty() ? CDRF_DODEFAULT : CDRF_NOTIFYITEMDRAW;
    }
    const auto index = static_cast<size_t>(draw.nmcd.lItemlParam);
    const auto selected = [this](const form::Selection& selection) {
        return selection.items.empty() ? std::ranges::find(others_, selection.path) != others_.end()
                                       : !otherItems_.empty() && otherItems_.contains(selection.items.back().second) &&
                                             form::CollectionOf(selection) == form::CollectionOf(selection_);
    };
    if (draw.nmcd.dwDrawStage == CDDS_ITEMPREPAINT && index < nodes_.size() && nodes_[index].collection.empty() &&
        selected(nodes_[index].selection)) {
        const Palette& colors = Theme::Colors();
        draw.clrTextBk = GetFocus() == tree_ ? colors.selection : colors.inactiveSelection;
        draw.clrText   = colors.text;
    }
    return CDRF_DODEFAULT;
}

// --- What the user does ---

void FormDesigner::OnViewSelect(const form::Components& components)
{
    SelectComponents(components);
}

void FormDesigner::OnViewSelectItem(const form::ActionItem& item)
{
    Select({form::Model::PathOf(*item.manager), item.path});
}

void FormDesigner::OnViewPlace(const std::vector<FormView::Place>& places)
{
    selection_.items.clear();
    otherItems_.clear();
    Change(form::ChangesFor(view_.Arrange(places)));
}

void FormDesigner::Follow(std::vector<form::Change>& changes)
{
    std::vector<form::Place> places;
    for (form::Change& change : changes) {
        const form::Component* component = change.selection.items.empty() ? model_->FindPath(change.selection.path) : nullptr;
        const std::optional<RECT> bounds = component && (component->control || !component->parent) ? view_.BoundsOf(*component)
                                                                                                    : std::nullopt;
        if (!bounds) {
            continue;
        }
        form::Place place{component, *bounds, *bounds};
        for (form::Assignment& assignment : change.assignments) {
            const std::wstring& name = assignment.path;
            const bool width  = EqualNoCase(name, L"Width") || EqualNoCase(name, L"ClientWidth");
            const bool height = EqualNoCase(name, L"Height") || EqualNoCase(name, L"ClientHeight");
            const bool left   = component->parent && EqualNoCase(name, L"Left");
            const bool top    = component->parent && EqualNoCase(name, L"Top");
            if (!assignment.value || !(width || height || left || top)) {
                continue;
            }
            const RECT& from  = place.from;
            const LONG shown  = left ? from.left : top ? from.top : width ? from.right - from.left : from.bottom - from.top;
            const long before = static_cast<long>(component->Integer(name, shown));
            long way = std::strtol((*assignment.value)("", "").c_str(), nullptr, 10) - before;
            if (width || height) {
                const SIZE now = view_.LimitsOf(*component).Clamp({from.right - from.left + (width ? way : 0),
                                                                    from.bottom - from.top + (height ? way : 0)});
                const long limited = width ? now.cx - (from.right - from.left) : now.cy - (from.bottom - from.top);
                if (limited != way) {
                    way              = limited;
                    assignment.value = dfm::Text(std::to_string(before + way));
                }
                (width ? place.to.right : place.to.bottom) += way;
            } else {
                (left ? place.to.left : place.to.top) += way;
                (left ? place.to.right : place.to.bottom) += way;
            }
        }
        if (!EqualRect(&place.from, &place.to)) {
            places.push_back(place);
        }
    }
    if (!places.empty()) {
        std::ranges::move(form::ChangesFor(view_.Arrange(places), false), std::back_inserter(changes));
    }
}

void FormDesigner::OnViewEnter()
{
    if (tabs_.Active() == kPaletteTab) {
        tabs_.SetActive(kPropertiesTab);
        ShowPage();
    }
    if (IsWindowVisible(grid_.Handle())) {
        SetFocus(grid_.Handle());
    }
}

std::wstring FormDesigner::OnGridValue(const form::Row& row, const std::wstring& entered)
{
    if (!model_) {
        return {};
    }
    const bool none = tabs_.Active() == kEventsTab && EqualNoCase(entered, L"nil"); // no name for a method
    const std::wstring value = none ? L"" : entered;
    try {
        if (row.path == L"Name" && selection_.items.empty() && tabs_.Active() == kPropertiesTab) {
            Rename(*Selected().front(), value);
            return {};
        }
        if (editable_ && NameByCaption(row, value)) {
            return {};
        }
        if (tabs_.Active() == kEventsTab && !value.empty() && editable_) {
            const bool empty = row.value.empty() || EqualNoCase(row.value, L"nil");
            const bool known = std::ranges::any_of(
                model_->methods, [&value](const form::Method& method) { return EqualNoCase(method.name, value); });
            if (!empty && (!known || EqualNoCase(row.value, value))) { // or only other letters are capital ones
                RenameMethod(row.value, value);
                return {};
            }
            if (!known) {
                OpenEvent(row, value);
                return {};
            }
        }
        std::vector<form::Change> changes = ForSelected(row, [&](const form::Target& target, const form::Row& own) {
            return form::Enter(*model_, target, own, value);
        });
        Follow(changes);
        Change(std::move(changes));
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
    if (row.path == L"Name" && selection_.items.empty() && tabs_.Active() == kPropertiesTab) {
        return; // a component always has one
    }
    if (!model_ || !row.own) {
        owner_->OnFormMessage(row.inherited ? L"This value comes from an ancestor." : L"");
        return;
    }
    Change(ForSelected(row, [](const form::Target& target, const form::Row& own) {
        return own.own ? form::Reset(target, own) : std::vector<form::Assignment>();
    }));
}

void FormDesigner::OnGridDialog(const form::Row& row)
{
    if (!model_) {
        return;
    }
    const form::Target target = form::Resolve(*model_, selection_);
    const std::vector<std::wstring> before = form::StringsOf(target, row);
    const std::optional<std::vector<std::wstring>> after =
        EditStrings(Window(), (Several() ? L"" : target.component->name + L".") + row.name, before, false);
    if (after && (*after != before || Several())) {
        Change(ForSelected(row, [&after](const form::Target& component, const form::Row& own) {
            return form::EnterStrings(component, own, *after);
        }));
    }
}

std::vector<form::Change> FormDesigner::ForSelected(const form::Row& row, const MakeAssignments& make) const
{
    if (!Several()) {
        return {{selection_, make(form::Resolve(*model_, selection_), row)}};
    }
    std::vector<form::Change> changes;
    for (const form::Component* component : Selected()) {
        form::Selection selection{form::Model::PathOf(*component), {}};
        const form::Target target = form::Resolve(*model_, selection);
        const std::vector<form::Row> rows = form::Rows(*model_, target, tabs_.Active() == kEventsTab, expanded_);
        if (const form::Row* own = form::FindRow(rows, row)) {
            changes.push_back({std::move(selection), make(target, *own)});
        }
    }
    return changes;
}

/// Changes the text. Returns false if nothing has changed.
bool FormDesigner::Change(std::vector<form::Change> changes)
{
    std::erase_if(changes, [](const form::Change& change) { return change.assignments.empty(); });
    if (!model_ || !editable_ || changes.empty()) {
        return false;
    }
    std::string after;
    try {
        after = EncodeTextFile(form::Apply(*model_, std::move(changes)), model_->document->file);
    } catch (const xml::Error& error) {
        MessageBeep(MB_ICONERROR);
        owner_->OnFormMessage(error.Message());
        return false;
    }
    return after != bytes_ && owner_->OnFormEdit(path_, std::string(bytes_), after, {});
}

/// The commands of the Edit menu, as they are there.
void AppendArranging(HMENU menu, HWND window, const std::function<bool(FormDesigner::Command)>& possible)
{
    const HMENU bar = GetMenu(GetAncestor(window, GA_ROOT));
    const auto append = [&](HMENU to, UINT id) {
        wchar_t text[80]{};
        MENUITEMINFOW item{sizeof(item)};
        item.fMask      = MIIM_STRING | MIIM_STATE | MIIM_BITMAP | MIIM_ID;
        item.dwTypeData = text;
        item.cch        = ARRAYSIZE(text);
        GetMenuItemInfoW(bar, id, FALSE, &item);
        item.wID    = id;
        item.fState = (item.fState & MFS_CHECKED) |
                      (possible(static_cast<FormDesigner::Command>(id - IDM_FORM_ALIGN_GRID)) ? MFS_ENABLED : MFS_GRAYED);
        InsertMenuItemW(to, static_cast<UINT>(GetMenuItemCount(to)), TRUE, &item);
    };
    const HMENU position = CreatePopupMenu(); // as in the context menu of C++Builder
    for (UINT id = IDM_FORM_ALIGN_GRID; id <= IDM_FORM_SCALE; ++id) {
        append(position, id);
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(position), L"Pos&ition");
    append(menu, IDM_FORM_TAB_ORDER);
    append(menu, IDM_FORM_CREATION_ORDER);
    const HMENU flip = CreatePopupMenu();
    append(flip, IDM_FORM_FLIP_ALL);
    append(flip, IDM_FORM_FLIP_SELECTED);
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(flip), L"Flip C&hildren");
    append(menu, IDM_FORM_LOCK);
    append(menu, IDM_FORM_HIDE);
}

/// For the selection or, with the property, for the selected row.
void FormDesigner::ShowMenu(POINT point, bool property)
{
    if (!model_) {
        return;
    }
    enum : UINT { kText = 1, kParent, kReset, kOpen, kCut, kCopy, kPaste, kDelete, kRename, kNewPage, kMoveUp, kMoveDown, kImages };
    const form::Components selected = Selected();
    const form::Component* component = selected.empty() ? nullptr : selected.front();
    const form::Row* row = property ? grid_.Selected() : nullptr;
    HMENU menu = CreatePopupMenu();
    const auto append = [menu](UINT id, bool enabled, const std::wstring& text) {
        AppendMenuW(menu, MF_STRING | (enabled ? 0u : MF_GRAYED), id, text.c_str());
    };
    const auto separate = [menu] { AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); };
    const form::Component* pages = nullptr;
    const std::vector<ItemCommand> adding = property || !editable_ ? std::vector<ItemCommand>() : AddCommands();
    constexpr UINT kAdd = 100; // the first one of them
    if (row) {
        if (tabs_.Active() == kEventsTab) {
            append(kOpen, editable_ && !(row->value.empty() && Several()), row->value.empty() ? L"Create &Method" : L"Go to &Method");
        }
        append(kReset, row->own && editable_ && !row->readOnly && row->path != L"Name",
               row->own && component && component->Inherited(row->path) && selection_.items.empty() ? L"&Reset to Inherited\tDel"
                                                                                                   : L"&Reset to Default\tDel");
    } else {
        const bool items = !selection_.items.empty();
        const bool real  = component && component->parent && !items;
        const bool mine  = real && editable_ && std::ranges::all_of(selected, [](const form::Component* c) { return form::Introduced(*c); });
        append(kCut, mine, L"Cu&t\tCtrl+X");
        append(kCopy, real, L"&Copy\tCtrl+C");
        append(kPaste, component && editable_ && !items && form::CanPaste(ClipboardText()), L"&Paste\tCtrl+V");
        append(kDelete, mine || (items && editable_), L"&Delete\tDel");
        append(kRename, component && !items && editable_ && !Several() && form::WhyNotRenamed(*component).empty(), L"Re&name\tF2");
        separate();
        if (SelectedImages()) {
            append(kImages, true, L"&Edit Images...");
            separate();
        }
        std::vector<std::pair<std::wstring, HMENU>> menus;
        for (size_t i = 0; i < adding.size(); ++i) {
            // Those of a menu in a menu have the names of both, with a tab between them.
            HMENU to = menu;
            for (size_t end = 0; end < adding[i].menu.size(); ++end) {
                const size_t begin = end;
                end = std::min(adding[i].menu.find(L'\t', begin), adding[i].menu.size());
                const std::wstring path = adding[i].menu.substr(0, end);
                auto known = std::ranges::find(menus, path, &std::pair<std::wstring, HMENU>::first);
                if (known == menus.end()) {
                    menus.emplace_back(path, CreatePopupMenu());
                    known = menus.end() - 1;
                    AppendMenuW(to, MF_POPUP, reinterpret_cast<UINT_PTR>(known->second), path.substr(begin).c_str());
                }
                to = known->second;
            }
            AppendMenuW(to, MF_STRING, kAdd + i, (adding[i].text + (i == 0 ? L"\tIns" : L"")).c_str());
        }
        const bool movable = items || (component && (component->Is(L"TMenuItem") || component->Is(L"TContainedAction")));
        if (movable) {
            append(kMoveUp, CanMoveItems(true), L"Mo&ve Up\tCtrl+Up");
            append(kMoveDown, CanMoveItems(false), L"Move Do&wn\tCtrl+Down");
        }
        if (movable || !adding.empty()) {
            separate();
        }
        AppendArranging(menu, view_.Handle(), [this](Command arrange) { return CanRun(arrange); });
        separate();
        for (pages = component; pages && !pages->Is(L"TPageControl");) {
            pages = pages->Is(L"TTabSheet") ? pages->parent : nullptr;
        }
        if (pages) {
            append(kNewPage, editable_, L"New Pa&ge");
        }
        append(kParent, component && component->parent, L"Se&lect Parent\tEsc");
    }
    separate();
    append(kText, SelectedPosition().has_value(), L"View as Te&xt\tAlt+F12");
    append(IDM_HELP_TOPIC, true, L"C++Builder &Help\tF1");
    const auto command = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x,
                                                          point.y, 0, panel_, nullptr));
    DestroyMenu(menu);
    if ((command >= IDM_FORM_ALIGN_GRID && command <= IDM_FORM_HIDE) || command == IDM_HELP_TOPIC) {
        SendMessageW(Window(), WM_COMMAND, command, 0);
        return;
    }
    if (command >= kAdd && command - kAdd < adding.size()) {
        Try(adding[command - kAdd].run);
        return;
    }
    switch (command) {
    case kMoveUp:
    case kMoveDown: Try([&] { MoveItems(command == kMoveUp); }); break;
    case kImages: Try([this] { EditSelectedImages(); }); break;
    case kText: owner_->OnShowFormText(); break;
    case kParent: OnViewSelect({component->parent}); break;
    case kCut: OnViewCommand(FormView::Command::Cut); break;
    case kCopy: OnViewCommand(FormView::Command::Copy); break;
    case kPaste: OnViewCommand(FormView::Command::Paste); break;
    case kDelete: OnViewCommand(FormView::Command::Delete); break;
    case kRename: OnViewCommand(FormView::Command::Rename); break;
    case kNewPage:
        if (const vcl::Creation* page = vcl::FindCreation(L"TTabSheet")) {
            Try([&] { Add(*page, *pages, std::nullopt); });
        }
        break;
    case kOpen:
        if (grid_.Selected()) {
            OnGridOpen(form::Row(*grid_.Selected()));
        }
        break;
    case kReset:
        if (grid_.Selected()) {
            OnGridReset(form::Row(*grid_.Selected()));
        }
        break;
    default: break;
    }
}

docwiki::Topic FormDesigner::HelpTopic() const
{
    const HWND focus = GetFocus();
    if (IsChild(palette_.Handle(), focus)) {
        if (const vcl::Creation* component = palette_.Selected()) {
            return docwiki::ForType(component->className);
        }
    }
    const form::Target target = model_ ? form::Resolve(*model_, selection_) : form::Target();
    if (!target.component) {
        return {};
    }
    if (!target.like) {
        return docwiki::ForType(target.className);
    }
    if (const form::Row* row = grid_.Selected(); row && (focus == grid_.Handle() || IsChild(grid_.Handle(), focus))) {
        return docwiki::ForProperty(*target.like, row->path);
    }
    if (const Node* node = focus == tree_ ? NodeOf(TreeView_GetSelection(tree_)) : nullptr; node && !node->collection.empty()) {
        return docwiki::ForProperty(*target.like, node->collection);
    }
    return docwiki::ForType(target.like->name);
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
        OnViewSelect({component});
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
    if (Several()) {
        return std::format(L"{} components", others_.size() + 1);
    }
    if (!otherItems_.empty()) {
        return std::format(L"{} items", otherItems_.size() + 1);
    }
    std::wstring text = component->name;
    if (!selection_.items.empty()) {
        for (const auto& [collection, index] : selection_.items) {
            text += std::format(L".{}[{}]", collection, index);
        }
        return text;
    }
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

HWND FormDesigner::Window() const
{
    return GetAncestor(IsChild(panel_, GetFocus()) ? panel_ : view_.Handle(), GA_ROOT);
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
    const int row     = tabs_.Height();
    const int tabs    = tabs_.Width();
    const int space   = Scale(1);
    const bool filter = tabs_.Active() != kPaletteTab;
    const bool beside = client.right - tabs >= Scale(kMinFilter);
    int top = splitter.bottom;
    MoveWindow(tabs_.Handle(), 0, top, beside ? tabs : client.right, row, TRUE);
    if (filter) {
        const int left = beside ? tabs + Scale(6) : Scale(4);
        top += beside ? 0 : row;
        MoveWindow(filter_, left, top + space, std::max(0L, client.right - left - Scale(4)), row - 2 * space, TRUE);
    }
    top += row;
    const int height = std::max(0L, client.bottom - top);
    MoveWindow(tree_, 0, 0, client.right, splitter.top, TRUE);
    MoveWindow(grid_.Handle(), 0, top, client.right, height, TRUE);
    MoveWindow(palette_.Handle(), 0, top, client.right, height, TRUE);
    InvalidateRect(panel_, nullptr, TRUE);
}

void FormDesigner::SetPanelFont(HFONT font, UINT dpi)
{
    dpi_ = dpi;
    SendMessageW(tree_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    TreeView_SetItemHeight(tree_, Scale(20));
    SendMessageW(filter_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    grid_.SetFont(font, dpi);
    palette_.SetFont(font, dpi);
    tabs_.SetFont(font, dpi);
    LayoutPanel();
}

void FormDesigner::ApplyTheme()
{
    view_.ApplyTheme();
    Theme::ApplyToControl(tree_);
    Theme::ApplyToControl(filter_);
    grid_.ApplyTheme();
    palette_.ApplyTheme();
    tabs_.ApplyTheme();
}
