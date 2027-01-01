// The part of the designer that adds, deletes, renames and moves components and creates event handlers.

#include "FormDesigner.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <iterator>
#include <set>
#include <tuple>
#include <utility>

#include "ArrangeDialogs.h"
#include "Clipboard.h"
#include "FormArrange.h"
#include "Project.h"
#include "Theme.h"
#include "resource.h"

namespace {

constexpr int kGrid = 8; // in the pixels of the form
constexpr wchar_t kTitle[] = L"CbprojEditor";

LONG Snap(LONG value)
{
    return static_cast<LONG>(std::floor(value / static_cast<double>(kGrid) + 0.5)) * kGrid;
}

/// A line of source, which can be in UTF-8 or in the code page of the system.
std::wstring Decode(const std::string& text)
{
    for (const auto& [page, flags] : {std::pair<UINT, DWORD>{CP_UTF8, MB_ERR_INVALID_CHARS}, {CP_ACP, 0}}) {
        const int size = MultiByteToWideChar(page, flags, text.data(), static_cast<int>(text.size()), nullptr, 0);
        if (size > 0) {
            std::wstring result(static_cast<size_t>(size), L'\0');
            MultiByteToWideChar(page, flags, text.data(), static_cast<int>(text.size()), result.data(), size);
            return result;
        }
    }
    return {};
}

/// As text for a message, not more than some of them.
std::wstring Listed(const std::vector<code::FileUses>& files)
{
    constexpr size_t kMaxLines  = 14;
    constexpr size_t kMaxLength = 90;
    std::wstring text;
    size_t shown = 0;
    size_t left  = 0;
    for (const code::FileUses& file : files) {
        if (shown >= kMaxLines) {
            left += file.uses.size();
            continue;
        }
        text += file.path.filename().wstring() + L"\n";
        for (const code::Use& use : file.uses) {
            if (shown >= kMaxLines) {
                ++left;
                continue;
            }
            std::wstring line = Decode(use.text);
            std::ranges::replace(line, L'\t', L' ');
            if (line.size() > kMaxLength) {
                line = line.substr(0, kMaxLength) + L"\u2026";
            }
            text += std::format(L"    {}: {}\n", use.line + 1, line);
            ++shown;
        }
    }
    return text + (left > 0 ? std::format(L"\u2026 and {} more\n", left) : L"");
}

void AddUses(std::vector<code::FileUses>& files, const std::filesystem::path& path, const std::vector<code::Use>& uses)
{
    if (uses.empty()) {
        return;
    }
    if (files.empty() || files.back().path != path) {
        files.push_back({path, {}});
    }
    std::ranges::copy(uses, std::back_inserter(files.back().uses));
    std::ranges::sort(files.back().uses, {}, &code::Use::line);
    const auto same = std::ranges::unique(files.back().uses, {}, &code::Use::line);
    files.back().uses.erase(same.begin(), same.end());
}

/// The name of a component in a method, with the frames that it is in, as C++Builder forms it. All forms have
/// the same one.
std::wstring EventOwner(const form::Component& component)
{
    if (!component.parent) {
        return component.Is(L"TWebModule") ? L"WebModule" : component.Is(L"TDataModule") ? L"DataModule" : component.Is(L"TCustomFrame") ? L"Frame" : L"Form";
    }
    std::wstring name = component.name;
    for (const form::Component* at = component.parent; at && at->parent; at = at->parent) {
        const bool frame = std::ranges::any_of(at->layers, [](const dfm::Object* layer) {
            return layer->kind == dfm::Object::Kind::Inline;
        });
        name = frame ? at->name + name : name;
    }
    return name;
}

/// Likewise of an item: an action of a web module has a name, others go by their place.
std::wstring EventOwner(const form::Model& model, const form::Selection& selection)
{
    const form::Component& component = *model.FindPath(selection.path);
    if (selection.items.empty()) {
        return EventOwner(component);
    }
    std::wstring name = component.parent ? EventOwner(component) : component.name;
    form::Selection at{selection.path, {}};
    for (const auto& item : selection.items) {
        at.items.push_back(item);
        const form::Target target = form::Resolve(model, at);
        const dfm::Property* own  = target.like && target.like->Is(L"TWebActionItem") && target.shown ? target.shown->Find(L"Name") : nullptr;
        name += own ? own->value.text : item.first + std::to_wstring(item.second);
    }
    std::erase_if(name, [](wchar_t c) { return !form::IsIdentifier(std::wstring(L"x") + c); });
    return name;
}

} // namespace

bool FormDesigner::Ask(const std::wstring& question) const
{
    return MessageBoxW(Window(), question.c_str(), kTitle, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES;
}

/// Runs a command of the user. Why it is not possible gets shown.
void FormDesigner::Try(const std::function<void()>& command)
{
    grid_.FinishEdit();
    if (!model_) {
        return;
    }
    try {
        if (!editable_) {
            throw xml::Error(L"This form cannot be changed.");
        }
        command();
    } catch (const xml::Error& error) {
        MessageBoxW(Window(), error.Message().c_str(), kTitle, MB_OK | MB_ICONWARNING);
    }
}

FormDesigner::Code FormDesigner::ReadCode() const
{
    Code code;
    code.className = ToUtf8(model_->root->className);
    code.variable  = ToUtf8(model_->root->name);
    code.header    = std::filesystem::path(path_).replace_extension(L".h");
    code.source    = std::filesystem::path(path_).replace_extension(L".cpp");
    if (!owner_->OnReadForm(code.header, code.headerBytes)) {
        throw xml::Error(L"The header " + code.header.filename().wstring() + L" of the form was not found.");
    }
    try {
        code::Check(code.headerBytes, code.className);
    } catch (const xml::Error& error) {
        throw xml::Error(L"The header " + code.header.filename().wstring() + L" cannot be changed. " + error.Message());
    }
    code.hasSource = owner_->OnReadForm(code.source, code.sourceBytes);
    return code;
}

/// Changes the form together with its header and its source, in one step to undo.
bool FormDesigner::Commit(const form::Changed& changed, const Code& code, const std::string& header, const std::string& source,
                          std::vector<FormFile> others)
{
    if (header != code.headerBytes) {
        others.push_back({code.header, code.headerBytes, header});
    }
    if (code.hasSource && source != code.sourceBytes) {
        others.push_back({code.source, code.sourceBytes, source});
    }
    const std::string after = EncodeTextFile(changed.text, model_->document->file);
    const form::Selection selection = selection_;
    const std::vector<form::Path> more = others_;
    const std::set<size_t> items = otherItems_;
    if (!changed.selection.empty()) { // the form comes back changed before OnFormEdit() returns
        selection_ = {changed.selection.front(), changed.items};
        others_.assign(changed.selection.begin() + 1, changed.selection.end());
        otherItems_ = changed.otherItems;
    }
    if ((after == bytes_ && others.empty()) || !owner_->OnFormEdit(path_, std::string(bytes_), after, others)) {
        selection_  = selection;
        others_     = more;
        otherItems_ = items;
        return false;
    }
    return true;
}

/// The names that a new component cannot have.
form::Taken FormDesigner::TakenNames(const Code& code, const form::Component* except) const
{
    std::set<std::wstring> names;
    const auto collect = [&names, except](const form::Component& component, const auto& self) -> void {
        if (&component != except) {
            names.insert(component.name);
        }
        const bool frame = component.parent && std::ranges::any_of(component.layers, [](const dfm::Object* layer) {
                               return layer->kind == dfm::Object::Kind::Inline;
                           });
        for (const auto& child : component.children) {
            if (!frame) { // which has names of its own
                self(*child, self);
            }
        }
    };
    collect(*model_->root, collect);
    return [names = std::move(names), &code](const std::wstring& name) {
        return std::ranges::any_of(names, [&name](const std::wstring& other) { return EqualNoCase(other, name); }) ||
               code::ClassHasWord(code.headerBytes, code.className, ToUtf8(name));
    };
}

// --- Adding ---

void FormDesigner::Add(const vcl::Creation& component, const form::Component& wanted, const std::optional<RECT>& place)
{
    const Code code = ReadCode();
    const form::Component& host = form::HostFor(*model_, wanted, component.className);
    const RECT area = view_.ClientOf(host).value_or(RECT{0, 0, 100, 100});
    const SIZE client{area.right - area.left, area.bottom - area.top};
    RECT bounds{};
    if (place) {
        bounds = *place;
        OffsetRect(&bounds, -area.left, -area.top);
    } else { // in the middle, but not over another one that was put there
        bounds.left = bounds.right  = Snap(std::max(0L, client.cx / 2 - 40));
        bounds.top  = bounds.bottom = Snap(std::max(0L, client.cy / 2 - 16));
        const vcl::Class* type = vcl::FindClass(component.className);
        const bool icon = type && !type->Is(L"TControl");
        const LONG space = icon ? 4 * kGrid : 1; // icons should not cover each other
        while (std::ranges::any_of(host.children, [&](const auto& child) {
            return child->control != icon && std::abs(child->Integer(L"Left", -space) - bounds.left) < space &&
                   std::abs(child->Integer(L"Top", -space) - bounds.top) < space;
        })) {
            OffsetRect(&bounds, icon ? 8 * kGrid : kGrid, icon ? 0 : kGrid);
        }
    }
    const form::Changed changed =
        form::Create(*model_, component.className, host, bounds, client, TakenNames(code),
                     [this](const form::Component& parent, const std::wstring& text) { return view_.Measure(parent, text); });
    std::string header = code::AddFields(code.headerBytes, code.className, changed.added);
    header = code::AddIncludes(header, code.className, changed.units);
    Commit(changed, code, header, code.sourceBytes);
}

void FormDesigner::OnPaletteChoose(const vcl::Creation& component)
{
    if (!model_ || !editable_) {
        palette_.Release();
        owner_->OnFormMessage(L"This form cannot be changed.");
        return;
    }
    tool_ = &component;
    view_.SetTool(component.className);
    owner_->OnFormMessage(L"Click on the form to add a " + component.className + L", or draw it. Esc cancels.");
}

void FormDesigner::OnPaletteAdd(const vcl::Creation& component)
{
    ReleaseTool();
    Try([&] { Add(component, *Selected().front(), std::nullopt); });
}

void FormDesigner::OnPaletteLeave()
{
    ReleaseTool();
    SetFocus(view_.Handle());
}

void FormDesigner::ReleaseTool()
{
    if (std::exchange(tool_, nullptr)) {
        owner_->OnFormMessage(L"");
    }
    view_.ClearTool();
    palette_.Release();
}

void FormDesigner::OnViewCreate(const form::Component& wanted, const RECT& place, bool keep)
{
    const vcl::Creation* const tool = tool_;
    if (!tool) {
        ReleaseTool();
        return;
    }
    if (!keep) {
        ReleaseTool();
    }
    Try([&] { Add(*tool, wanted, place); });
}

// --- Deleting ---

void FormDesigner::Delete(bool ask)
{
    const Code code = ReadCode();
    const form::Changed changed = form::Delete(*model_, Selected());
    if (changed.removed.empty() && changed.text == model_->document->file.text) {
        return;
    }
    if (ask) {
        const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        std::vector<code::FileUses> uses;
        for (const auto& [path, bytes] : {std::pair{&code.source, &code.sourceBytes}, {&code.header, &code.headerBytes}}) {
            for (const std::string& name : changed.removed) {
                const code::Uses found = code::FindUses(*bytes, code.className, code.variable, name);
                AddUses(uses, *path, found.sure);
            }
        }
        std::ranges::move(owner_->OnFindUses(path_, code.className, code.variable, changed.removed), std::back_inserter(uses));
        SetCursor(previous);
        const std::wstring what = changed.removed.size() == 1 ? L"\"" + FromUtf8(changed.removed.front()) + L"\""
                                                              : std::format(L"{} components", changed.removed.size());
        if (!uses.empty() && !Ask(L"Delete " + what + L"? This is still used in the code, which stays as it is:\n\n" + Listed(uses))) {
            return;
        }
    }
    Commit(changed, code, code::RemoveFields(code.headerBytes, code.className, changed.removed), code.sourceBytes);
}

// --- Renaming ---

/// Throws xml::Error if the name is not possible.
void FormDesigner::Rename(const form::Component& component, const std::wstring& name)
{
    if (name == component.name) {
        return;
    }
    if (!form::IsIdentifier(name)) {
        throw xml::Error(L"\"" + name + L"\" is no name for a component.");
    }
    if (!component.parent) {
        RenameForm(name);
        return;
    }
    const Code code = ReadCode();
    if (TakenNames(code, &component)(name)) {
        throw xml::Error(L"The form already has something else named \"" + name + L"\".");
    }
    const form::Changed changed = form::Rename(*model_, component, name);
    if (component.name.empty()) {
        Commit(changed, code, code.headerBytes, code.sourceBytes);
    } else if (const auto renamed = RenameInCode(code, component.name, name)) {
        Commit(changed, code, renamed->first, renamed->second);
    }
}

/// As C++Builder does it: the class is "T" with the name, and the projects that have the form follow.
void FormDesigner::RenameForm(const std::wstring& name)
{
    const Code code = ReadCode();
    if (TakenNames(code, model_->root.get())(name)) {
        throw xml::Error(L"The form already has something else named \"" + name + L"\".");
    }
    const unit::Form from{code.variable, code.className};
    const unit::Form to{ToUtf8(name), ToUtf8(form::ClassOfForm(name))};
    const form::Changed changed = form::Rename(*model_, *model_->root, name);
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    FormRename projects = owner_->OnRenameForm(path_, from, to);
    const std::string header = code::RenameForm(code.headerBytes, from.className, from.name, to.className, to.name);
    const std::string source = code::RenameForm(code.sourceBytes, from.className, from.name, to.className, to.name);
    std::vector<code::FileUses> other;
    std::vector<code::FileUses> present;
    for (const auto& [path, before, after] : {std::tuple{&code.source, &code.sourceBytes, &source},
                                              {&code.header, &code.headerBytes, &header}}) {
        for (const auto& [old, wanted] : {std::pair{&from.className, &to.className}, {&from.name, &to.name}}) {
            if (*old != *wanted) {
                AddUses(other, *path, code::FindWord(*after, *old));
                AddUses(present, *path, code::FindWord(*before, *wanted));
            }
        }
    }
    std::ranges::move(projects.uses, std::back_inserter(other));
    SetCursor(previous);
    if (AskRename(model_->root->name, name, other, present)) {
        Commit(changed, code, header, source, std::move(projects.files));
    }
}

std::optional<std::pair<std::string, std::string>> FormDesigner::RenameInCode(const Code& code, const std::wstring& from,
                                                                              const std::wstring& to)
{
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    const std::string member = ToUtf8(from);
    std::pair renamed{code::Rename(code.headerBytes, code.className, code.variable, member, ToUtf8(to)),
                      code::Rename(code.sourceBytes, code.className, code.variable, member, ToUtf8(to))};
    std::vector<code::FileUses> other;
    std::vector<code::FileUses> present;
    for (const auto& [path, bytes] : {std::pair{&code.source, &code.sourceBytes}, {&code.header, &code.headerBytes}}) {
        AddUses(other, *path, code::FindUses(*bytes, code.className, code.variable, member).unclear);
        AddUses(present, *path, code::FindWord(*bytes, ToUtf8(to)));
    }
    std::ranges::move(owner_->OnFindUses(path_, code.className, code.variable, {member}), std::back_inserter(other));
    SetCursor(previous);
    return AskRename(from, to, other, present) ? std::optional(std::move(renamed)) : std::nullopt;
}

/// @param other    Places that are not changed.
/// @param present  Places with the new name.
bool FormDesigner::AskRename(const std::wstring& from, const std::wstring& to, const std::vector<code::FileUses>& other,
                             const std::vector<code::FileUses>& present) const
{
    std::wstring question;
    if (!other.empty()) {
        question = L"These places use \"" + from + L"\" as well, or something else with this name. They are not "
                   L"changed:\n\n" + Listed(other) + L"\n";
    }
    if (!present.empty()) {
        question += L"\"" + to + L"\" has another meaning here already:\n\n" + Listed(present) + L"\n";
    }
    return question.empty() || Ask(question + L"Rename \"" + from + L"\" to \"" + to + L"\"?");
}

void FormDesigner::StartRename()
{
    if (Several() || !model_) {
        return;
    }
    const form::Component& component = *Selected().front();
    if (const std::wstring reason = form::WhyNotRenamed(component); !reason.empty()) {
        owner_->OnFormMessage(reason);
        MessageBeep(MB_ICONWARNING);
        return;
    }
    selection_.items.clear();
    otherItems_.clear();
    tabs_.SetActive(kPropertiesTab);
    ShowPage();
    SetFocus(grid_.Handle());
    NeedRow(L"Name");
    grid_.Edit(L"Name");
}

// --- Clipboard and other parents ---

void FormDesigner::Copy()
{
    if (!CopyToClipboard(panel_, form::Copy(*model_, Selected()))) {
        throw xml::Error(L"Another program holds the clipboard.");
    }
}

std::wstring FormDesigner::ClipboardText() const
{
    std::wstring text;
    if (IsClipboardFormatAvailable(CF_UNICODETEXT) && OpenClipboard(panel_)) {
        if (const HANDLE memory = GetClipboardData(CF_UNICODETEXT)) {
            if (const auto* data = static_cast<const wchar_t*>(GlobalLock(memory))) {
                text.assign(data, wcsnlen(data, GlobalSize(memory) / sizeof(wchar_t)));
                GlobalUnlock(memory);
            }
        }
        CloseClipboard();
    }
    return text;
}

void FormDesigner::Paste()
{
    const Code code = ReadCode();
    const form::Components selected = Selected();
    const form::Component& wanted = Several() && selected.front()->parent ? *selected.front()->parent : *selected.front();
    const form::Known known = [&](const std::wstring& className) {
        bool present = false;
        form::ForEach(*model_->root, [&](const form::Component& other) { present = present || other.className == className; });
        return present || form::KnowsClass(
                              code.header, className,
                              [this](const std::filesystem::path& from, const std::wstring& include) {
                                  return owner_->OnFindHeader(from, include);
                              },
                              [this](const std::filesystem::path& file, std::string& bytes) {
                                  return owner_->OnReadForm(file, bytes);
                              });
    };
    const form::Changed changed = form::Paste(*model_, ClipboardText(), wanted, std::nullopt, TakenNames(code), known);
    std::string header = code::AddFields(code.headerBytes, code.className, changed.added);
    header = code::AddIncludes(header, code.className, changed.units);
    Commit(changed, code, header, code.sourceBytes);
}

void FormDesigner::MoveInto(const form::Component& wanted)
{
    const Code code; // the class stays as it is
    Commit(form::Move(*model_, Selected(), wanted), code, {}, {});
}

void FormDesigner::OnViewCommand(FormView::Command command)
{
    using enum FormView::Command;
    if (command == ToggleIcons) {
        SendMessageW(Window(), WM_COMMAND, IDM_FORM_HIDE, 0);
        return;
    }
    if (model_ && !selection_.items.empty()) { // and not what the item belongs to
        if (command == Delete) {
            Try([&] { ChangeItems([this] { return form::DeleteItems(*model_, form::CollectionOf(selection_), SelectedItems()); }); });
            return;
        }
        owner_->OnFormMessage(L"An item of a collection can only be added, moved or deleted here. View the form as text to copy one.");
        MessageBeep(MB_ICONWARNING);
        return;
    }
    if (command == Rename) {
        StartRename();
        return;
    }
    if (command == Copy && model_ && !editable_) { // this is always possible
        try {
            this->Copy();
        } catch (const xml::Error& error) {
            owner_->OnFormMessage(error.Message());
        }
        return;
    }
    Try([&] {
        switch (command) {
        case Delete: this->Delete(true); break;
        case Copy: this->Copy(); break;
        case Paste: this->Paste(); break;
        case Cut:
            for (const form::Component* component : Selected()) {
                if (const std::wstring reason = form::WhyFixed(*component); !reason.empty()) {
                    throw xml::Error(reason);
                }
            }
            this->Copy();
            this->Delete(false); // it mostly comes back at once
            break;
        default: break;
        }
    });
}

// --- The commands of the Edit menu ---

void FormDesigner::SetLocked(bool locked)
{
    locked_ = locked;
    view_.SetLocked(locked);
}

std::vector<form::Placed> FormDesigner::PlacedSelection() const
{
    std::vector<form::Placed> placed;
    const form::Components selected = Selected();
    for (const form::Component* component : selected) {
        if (component->parent == selected.front()->parent) {
            if (const std::optional<form::Placed> own = view_.PlacedOf(*component)) {
                placed.push_back(*own);
            }
        }
    }
    return placed;
}

bool FormDesigner::CanRun(Command command)
{
    if (!model_) {
        return false;
    }
    if (command == Command::Lock || command == Command::HideNonVisual) {
        return true;
    }
    if (!editable_) {
        return false;
    }
    const form::Component& root     = *model_->root;
    const form::Components selected = Selected();
    const bool parts = selected.front()->parent != nullptr;
    const auto controls = [](const form::Component& host) {
        return std::ranges::any_of(host.children, [](const auto& child) { return child->control; });
    };
    switch (command) {
    case Command::BringToFront:
    case Command::SendToBack:
        return parts && !locked_ &&
               !std::ranges::equal(form::Restacked(selected, command == Command::BringToFront), selected.front()->parent->children,
                                   {}, {}, [](const auto& child) { return child.get(); });
    case Command::AlignToGrid:
    case Command::Align:
        return parts && !locked_ && std::ranges::any_of(PlacedSelection(), &form::Placed::moves);
    case Command::Size:
        return !locked_ && std::ranges::any_of(PlacedSelection(), [](const form::Placed& p) { return p.sizesX || p.sizesY; });
    case Command::Scale:
        return !root.Is(L"TDataModule") && view_.BoundsOf(root).has_value();
    case Command::TabOrder:
        return form::TabOrder(form::TabHost(*model_, selected, [this](const form::Component& pages) {
                   return view_.ActivePage(pages);
               })).size() > 1;
    case Command::CreationOrder:
        return form::NonVisual(*model_).size() > 1;
    case Command::FlipAll:
        return !root.Is(L"TDataModule") && controls(root);
    case Command::FlipSelected:
        return std::ranges::any_of(selected, [&controls](const form::Component* component) { return controls(*component); });
    default:
        return false;
    }
}

/// With the whole new text of the form.
void FormDesigner::Reorder(const std::function<std::string()>& change)
{
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    form::Changed changed;
    changed.text = change();
    const Code code; // the class stays as it is
    Commit(changed, code, {}, {});
    SetCursor(previous);
}

/// The tab order, or the order in which the components are created.
void FormDesigner::AskOrder(Command command)
{
    const bool tabs = command == Command::TabOrder;
    const form::Components order =
        tabs ? form::TabOrder(form::TabHost(*model_, Selected(),
                                            [this](const form::Component& pages) { return view_.ActivePage(pages); }))
             : form::NonVisual(*model_);
    std::vector<std::wstring> lines;
    std::ranges::transform(order, std::back_inserter(lines), [](const form::Component* component) {
        return component->name + L": " + component->className;
    });
    const std::string before = bytes_;
    const std::optional<std::vector<size_t>> places =
        ::AskOrder(Window(), tabs ? L"Edit Tab Order" : L"Creation Order",
                   tabs ? L"&Controls listed in tab order:" : L"&Creation order of non-visual components:", lines);
    if (!places || std::ranges::is_sorted(*places)) {
        return;
    }
    if (!model_ || bytes_ != before) { // by another program meanwhile, so that the components are other ones
        throw xml::Error(L"The form has changed in the meantime.");
    }
    form::Components wanted;
    std::ranges::transform(*places, std::back_inserter(wanted), [&order](size_t place) { return order[place]; });
    if (tabs) {
        Change(form::WithTabOrder(wanted));
    } else {
        Reorder([&] { return form::WithCreationOrder(*model_, wanted); });
    }
}

void FormDesigner::Run(Command command)
{
    const auto place = [this](const std::vector<form::Place>& places) {
        if (!places.empty()) {
            Change(form::ChangesFor(view_.Arrange(places)));
        }
    };
    if (!CanRun(command)) {
        return;
    }
    const HWND window = Window();
    Try([&] {
        switch (command) {
        case Command::AlignToGrid:
            place(form::AlignToGrid(PlacedSelection(), kGrid));
            break;
        case Command::BringToFront:
        case Command::SendToBack:
            Reorder([&] { return form::Restack(*model_, Selected(), command == Command::BringToFront); });
            break;
        case Command::Align:
            if (const auto answer = AskAlignment(window); answer && model_) {
                const std::vector<form::Placed> placed = PlacedSelection();
                const form::Component* parent = Selected().front()->parent;
                const RECT client = parent ? view_.ClientOf(*parent).value_or(RECT{}) : RECT{};
                place(form::Align(placed, answer->first, answer->second, {client.right - client.left, client.bottom - client.top}));
            }
            break;
        case Command::Size:
            if (auto answer = AskSize(window); answer && model_) {
                const std::vector<form::Placed> placed = PlacedSelection();
                if (!placed.empty() && !placed.front().component->parent && placed.front().component->Is(L"TCustomForm")) {
                    answer->first.value  = std::max(0, answer->first.value - form::kFrameWidth); // with its frame
                    answer->second.value = std::max(0, answer->second.value - form::kFrameHeight);
                }
                place(form::Resized(placed, answer->first, answer->second,
                                    [this](const form::Component& component) { return view_.LimitsOf(component); }));
            }
            break;
        case Command::Scale:
            if (const std::optional<int> percent = AskScale(window); percent && *percent != 100 && model_) {
                Reorder([&] {
                    return form::Scaled(*model_, *percent, view_.Whole(), view_.Measuring(),
                                        [this](const std::string& text) { return Load(EncodeTextFile(text, model_->document->file)); });
                });
            }
            break;
        case Command::TabOrder:
        case Command::CreationOrder:
            AskOrder(command);
            break;
        case Command::FlipAll:
            Change(form::Flip({model_->root.get()}, true, view_.Whole()));
            break;
        case Command::FlipSelected:
            Change(form::Flip(Selected(), false, view_.Whole()));
            break;
        default:
            break;
        }
    });
}

// --- Event handlers ---

/// Finds the method in the unit of the form, first its body. Returns false if it is not there.
bool FormDesigner::ShowMethod(const Code& code, const std::string& method)
{
    std::optional<size_t> place = code.hasSource ? code::FindBody(code.sourceBytes, code.className, method) : std::nullopt;
    const bool source = place.has_value();
    if (!place) {
        place = code::FindDeclaration(code.headerBytes, code.className, method);
    }
    if (!place) {
        return false;
    }
    // After the message that has led here, as the focus goes away.
    jump_ = {source ? code.source : code.header, *place};
    PostMessageW(panel_, kJumpMessage, 0, 0);
    return true;
}

/// Likewise in the unit of an ancestor. Throws xml::Error if that is not possible.
void FormDesigner::ShowInherited(const form::Method& method)
{
    for (const auto& ancestor : model_->ancestors) {
        if (ancestor->root && EqualNoCase(ancestor->root->className, method.className)) {
            Code code;
            code.className = ToUtf8(method.className);
            code.header    = std::filesystem::path(ancestor->path).replace_extension(L".h");
            code.source    = std::filesystem::path(ancestor->path).replace_extension(L".cpp");
            code.hasSource = owner_->OnReadForm(code.source, code.sourceBytes);
            if (owner_->OnReadForm(code.header, code.headerBytes) && ShowMethod(code, ToUtf8(method.name))) {
                return;
            }
        }
    }
    throw xml::Error(L"The unit of " + method.className + L" was not found.");
}

/// Goes to the method of an event, and makes one if there is none.
///
/// @param name  What the user has typed; empty for the present method or the usual name.
void FormDesigner::OpenEvent(const form::Row& row, std::wstring name)
{
    const Code code = ReadCode();
    const auto method = [this](const std::wstring& wanted) {
        return std::ranges::find_if(model_->methods, [&wanted](const form::Method& m) { return EqualNoCase(m.name, wanted); });
    };
    std::string base;
    if (name.empty() && !row.value.empty()) {
        if (ShowMethod(code, ToUtf8(row.value))) {
            return;
        }
        const auto inherited = method(row.value);
        if (inherited == model_->methods.end()) {
            throw xml::Error(L"The method \"" + row.value + L"\" is not in the class of the form nor in one of its ancestors.");
        }
        const std::wstring question = L"\"" + inherited->name + L"\" is a method of the ancestor " + inherited->className +
                                      L".\n\nCreate an own one in " + model_->root->className +
                                      L", which calls it? With No the one of the ancestor is shown.";
        const int answer = MessageBoxW(Window(), question.c_str(), kTitle, MB_YESNOCANCEL | MB_ICONQUESTION);
        if (answer == IDNO) {
            ShowInherited(*inherited);
        }
        if (answer != IDYES) {
            return;
        }
        name = inherited->name;
        base = ToUtf8(inherited->className);
    }
    if (name.empty()) {
        std::wstring event = row.path;
        if (const size_t on = event.rfind(L'.') + 1; event.compare(on, 2, L"On") == 0) { // npos + 1 is 0
            event.erase(on, 2);
        }
        std::erase(event, L'.');
        name = EventOwner(*model_, selection_) + event;
    }
    if (!form::IsIdentifier(name)) {
        throw xml::Error(L"\"" + name + L"\" is no name for a method.");
    }
    std::string header = code.headerBytes;
    std::string source = code.sourceBytes;
    const auto known = base.empty() ? method(name) : model_->methods.end();
    if (known == model_->methods.end()) {
        const vcl::Signature* signature = row.type ? vcl::FindSignature(row.type->name) : nullptr;
        if (!signature) {
            throw xml::Error(L"The parameters of this event are unknown. Create the method in C++Builder.");
        }
        if (!code.hasSource) {
            throw xml::Error(L"The source " + code.source.filename().wstring() + L" of the form was not found.");
        }
        const code::Handler handler{ToUtf8(name), signature->result, signature->parameters, base};
        header = code::AddMethod(header, code.className, handler);
        header = code::AddIncludes(header, code.className, {signature->unit});
        source = code::AddBody(source, code.className, handler);
    } else {
        name = known->name;
    }
    form::Changed changed;
    changed.text = form::Apply(*model_, ForSelected(row, [&](const form::Target& target, const form::Row& own) {
                                   return known == model_->methods.end()
                                              ? std::vector<form::Assignment>{{own.path, dfm::Text(ToUtf8(name))}}
                                              : form::Enter(*model_, target, own, name);
                               }));
    if (Commit(changed, code, header, source)) {
        ShowMethod(ReadCode(), ToUtf8(name));
    }
}

/// Renames a method of the form for all events that use it, in the header and in the source. Throws xml::Error if
/// that is not possible.
void FormDesigner::RenameMethod(const std::wstring& method, const std::wstring& name)
{
    const auto known = std::ranges::find_if(model_->methods, [&method](const form::Method& m) { return EqualNoCase(m.name, method); });
    if (known == model_->methods.end()) {
        throw xml::Error(L"The method \"" + method + L"\" is not in the class of the form, so it cannot be renamed. Clear the "
                         L"event first to create a new one.");
    }
    if (known->className != model_->root->className) {
        throw xml::Error(L"\"" + known->name + L"\" is a method of the ancestor " + known->className +
                         L" and can only be renamed there. Double-click the event to create an own one.");
    }
    if (name == known->name) {
        return;
    }
    if (!form::IsIdentifier(name)) {
        throw xml::Error(L"\"" + name + L"\" is no name for a method.");
    }
    const Code code = ReadCode();
    if (!code.hasSource) {
        throw xml::Error(L"The source " + code.source.filename().wstring() + L" of the form was not found.");
    }
    if (TakenNames(code)(name)) {
        throw xml::Error(L"The form already has something else named \"" + name + L"\".");
    }
    const std::wstring from = known->name; // the form may be read again while the user is asked
    const form::Changed changed = form::RenameMethod(*model_, from, name);
    if (const auto renamed = RenameInCode(code, from, name)) {
        if (code::FindDeclaration(renamed->first, code.className, ToUtf8(from)) ||
            !code::FindDeclaration(renamed->first, code.className, ToUtf8(name))) {
            throw xml::Error(L"The declaration of \"" + from + L"\" cannot be changed.");
        }
        Commit(changed, code, renamed->first, renamed->second);
    }
}

void FormDesigner::OnGridOpen(const form::Row& row)
{
    if (tabs_.Active() == kEventsTab) {
        Try([&] { OpenEvent(row, {}); });
    }
}

/// The event that C++Builder takes: OnCreate, OnChange or OnClick, otherwise the first one.
void FormDesigner::OnViewOpen(const form::Component& component)
{
    if (Several() || !model_ || selection_.path != form::Model::PathOf(component)) {
        SelectComponents({&component});
    }
    OpenDefaultEvent();
}

/// Of the selected component or item.
void FormDesigner::OpenDefaultEvent()
{
    if (SelectedImages()) {
        Try([this] { EditSelectedImages(); });
        return;
    }
    const form::Target target = model_ ? form::Resolve(*model_, selection_) : form::Target();
    if (!target.component) {
        return;
    }
    if (!target.type) {
        owner_->OnFormMessage(L"The events of " + target.className + L" are unknown.");
        return;
    }
    const std::vector<form::Row> rows =
        form::Rows(*model_, form::Resolve(*model_, selection_), true, {});
    const form::Row* best = nullptr;
    int rank = 0;
    for (const form::Row& row : rows) {
        if (row.level > 0 || !row.type || row.type->kind != vcl::Type::Kind::Event) {
            continue;
        }
        const int points = EqualNoCase(row.path, L"OnCreate") ? 5
                           : EqualNoCase(row.path, L"OnChange") ? 4
                           : EqualNoCase(row.path, L"OnChanged") ? 3
                           : EqualNoCase(row.path, L"OnClick")   ? 2
                                                                 : 1;
        if (points > rank) {
            best = &row;
            rank = points;
        }
    }
    if (best) {
        Try([&] { OpenEvent(*best, {}); });
    }
}
