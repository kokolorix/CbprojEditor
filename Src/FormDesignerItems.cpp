// The part of the designer that adds, deletes and moves what C++Builder has editors of its own for: the entries of
// menus, actions, and the items of collections.

#include "FormDesigner.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "ImagesDialog.h"
#include "Project.h"
#include "resource.h"

namespace {

/// What an entry of a menu is called as long as it has no caption.
constexpr wchar_t kNoCaption[] = L"MenuItem";

size_t PlaceOf(const form::Component& component)
{
    const auto& siblings = component.parent->children;
    return static_cast<size_t>(std::ranges::find_if(siblings, [&](const auto& child) { return child.get() == &component; }) -
                               siblings.begin());
}

/// Whether components stand in an order that the user sees.
bool HasPlace(const form::Component& component)
{
    return component.parent && (component.Is(L"TMenuItem") || component.Is(L"TContainedAction"));
}

} // namespace

std::vector<FormDesigner::ItemCommand> FormDesigner::AddCommands()
{
    std::vector<ItemCommand> commands;
    if (!model_ || !editable_ || Several()) {
        return commands;
    }
    const form::Component& component = *Selected().front();
    if (selection_.items.empty()) {
        const auto menuItem = [&](const wchar_t* text, const form::Component& host, size_t place, bool separator) {
            commands.push_back({text, L"", [this, &host, place, separator] { AddMenuItem(host, place, separator); }});
        };
        if (component.Is(L"TMenu")) {
            menuItem(L"&Add Item", component, component.children.size(), false);
            menuItem(L"Add &Separator", component, component.children.size(), true);
        } else if (component.Is(L"TMenuItem") && component.parent) {
            const size_t place = PlaceOf(component);
            menuItem(L"&Add Item", *component.parent, place + 1, false);
            menuItem(L"Insert Item &Before", *component.parent, place, false);
            menuItem(L"Add S&ubmenu Item", component, component.children.size(), false);
            menuItem(L"Add &Separator", *component.parent, place + 1, true);
        }
        const form::Component* list = component.Is(L"TContainedAction") ? component.parent : &component;
        if (list && list->Is(L"TContainedActionList")) {
            commands.push_back({L"&Add Action", L"", [this, list] { AddAction(*list, nullptr); }});
            for (const vcl::ActionCategory& category : vcl::StandardActions()) {
                for (const vcl::StandardAction& action : category.actions) {
                    commands.push_back({action.creation->className,
                                        L"Add Standa&rd Action\t" + (category.name.empty() ? L"(No Category)" : category.name),
                                        [this, list, &action] { AddAction(*list, &action); }});
                }
            }
        }
    }
    // Those next to a selected item, then those in it or in the component.
    std::vector<form::Collection> collections = form::CollectionsOf(*model_, selection_);
    if (!selection_.items.empty()) {
        collections.insert(collections.begin(), form::CollectionOf(selection_));
    }
    for (const form::Collection& collection : collections) {
        const bool alone = collections.size() == 1;
        commands.push_back({alone ? L"&Add Item" : collection.name, alone ? L"" : L"&Add Item", [this, collection] {
                                ChangeItems([&] { return form::AddItem(*model_, collection); });
                            }});
    }
    return commands;
}

/// Adds a component at a place among those of its parent.
void FormDesigner::AddEntry(const form::Entry& entry, const form::Component& host, size_t place)
{
    const Code code = ReadCode();
    form::Changed changed = form::Create(*model_, entry, host);
    if (place < host.children.size()) {
        const form::Model model = Load(EncodeTextFile(changed.text, model_->document->file));
        const form::Component* added = model.FindPath(changed.selection.front());
        if (!added || !added->parent) {
            throw xml::Error(L"The new component was not found.");
        }
        form::Components order;
        for (const auto& child : added->parent->children) {
            if (order.size() == place) {
                order.push_back(added);
            }
            if (child.get() != added) {
                order.push_back(child.get());
            }
        }
        changed.text = form::Reorder(model, *added->parent, order);
    }
    std::string header = code::AddFields(code.headerBytes, code.className, changed.added);
    header = code::AddIncludes(header, code.className, changed.units);
    Commit(changed, code, header, code.sourceBytes);
}

void FormDesigner::AddMenuItem(const form::Component& host, size_t place, bool separator)
{
    const Code code = ReadCode();
    const form::Taken taken = TakenNames(code);
    form::Entry entry{L"TMenuItem", separator ? form::NameByCaption(L"-", taken) : form::NewName(std::wstring(L"T") + kNoCaption, taken), {}};
    if (separator) {
        entry.strings.emplace_back(L"Caption", L"-");
    }
    const std::string before = bytes_;
    AddEntry(entry, host, place);
    if (!separator && bytes_ != before) { // the caption comes next, and with it the name
        tabs_.SetActive(kPropertiesTab);
        ShowPage();
        SetFocus(grid_.Handle());
        NeedRow(L"Caption");
        grid_.Edit(L"Caption");
    }
}

/// @param standard  nullptr for one without a purpose yet. It gets the category of the selected action.
void FormDesigner::AddAction(const form::Component& list, const vcl::StandardAction* standard)
{
    const Code code = ReadCode();
    const form::Taken taken = TakenNames(code);
    form::Entry entry{standard ? standard->creation->className : L"TAction", {}, {}};
    entry.name = form::NewName(L"T" + (standard ? standard->name : L"Action"), taken);
    if (!standard || standard->creation->stored.empty()) {
        const form::Component& selected = *Selected().front();
        if (const std::wstring category = &selected != &list ? selected.Text(L"Category") : L""; !category.empty()) {
            entry.strings.emplace_back(L"Category", category);
        }
        entry.strings.emplace_back(L"Caption", entry.name);
    }
    AddEntry(entry, list, list.children.size());
}

bool FormDesigner::NameByCaption(const form::Row& row, const std::wstring& caption)
{
    if (tabs_.Active() != kPropertiesTab || row.path != L"Caption" || !selection_.items.empty() || Several() || caption.empty()) {
        return false;
    }
    const form::Component& component = *Selected().front();
    if (!component.Is(L"TMenuItem") || !form::Introduced(component) || component.Find(L"Caption") || component.Find(L"Action") ||
        !component.name.starts_with(kNoCaption) ||
        component.name.find_first_not_of(L"0123456789", std::size(kNoCaption) - 1) != std::wstring::npos) {
        return false;
    }
    const Code code = ReadCode();
    const std::string from = ToUtf8(component.name);
    const std::wstring name = form::NameByCaption(caption, TakenNames(code, &component));
    if (!code::FindUses(code.sourceBytes, code.className, code.variable, from).sure.empty()) {
        return false; // it is not new any more
    }
    form::Changed changed = form::Rename(*model_, component, name);
    const form::Model model = Load(EncodeTextFile(changed.text, model_->document->file));
    changed.text = form::Apply(model, {{{changed.selection.front(), {}}, {{L"Caption", dfm::Quoted(caption)}}}});
    Commit(changed, code, code::Rename(code.headerBytes, code.className, code.variable, from, ToUtf8(name)), code.sourceBytes);
    return true;
}

// --- Images ---

/// Classes that are derived from it may store their images in another way.
const form::Component* FormDesigner::SelectedImages() const
{
    if (!model_ || !editable_ || Several() || !selection_.items.empty()) {
        return nullptr;
    }
    const form::Components selected = Selected();
    return !selected.empty() && EqualNoCase(selected.front()->className, L"TImageList") ? selected.front() : nullptr;
}

void FormDesigner::EditSelectedImages()
{
    const form::Component* component = SelectedImages();
    if (!component) {
        return;
    }
    const dfm::Property* present = component->Find(L"Bitmap");
    const std::string before = present ? present->value.binary : std::string();
    images::Format format;
    format.size    = {static_cast<LONG>(component->Integer(L"Width", format.size.cx)), static_cast<LONG>(component->Integer(L"Height", format.size.cy))};
    format.masked  = component->Boolean(L"Masked", format.masked);
    format.allocBy = static_cast<int>(component->Integer(L"AllocBy", format.allocBy));
    if (const std::wstring depth = component->Name(L"ColorDepth"); !depth.empty()) {
        format.depth = depth;
    }
    const bool inherited = component->Inherited(L"Bitmap") != nullptr;
    const form::Selection selection = selection_;
    std::optional<images::Strip> known(std::in_place, before, format);
    const auto apply = [&](const images::Strip& strip) {
        if (strip.HasSameImages(*known)) {
            return true;
        }
        const std::string bytes = strip.Count() == 0 && !inherited ? std::string() : strip.Write();
        const std::string former = bytes_;
        Change({{selection, {{L"Bitmap", bytes.empty() ? std::nullopt : std::optional(dfm::Binary(bytes))}}}});
        if (bytes_ == former) {
            return false;
        }
        known.emplace(bytes, format);
        return true;
    };
    EditImages(Window(), model_->root->name + L"." + component->name + L" - Images", images::Strip(before, format), apply);
}

// --- Items of collections, and the order ---

/// The class stays as it is.
void FormDesigner::ChangeItems(const std::function<form::Changed()>& change)
{
    const Code code;
    Commit(change(), code, {}, {});
}

std::set<size_t> FormDesigner::SelectedItems() const
{
    std::set<size_t> items = otherItems_;
    if (!selection_.items.empty()) {
        items.insert(selection_.items.back().second);
    }
    return items;
}

/// The order of the selected items or components among the others after a step, as their former places.
std::vector<size_t> FormDesigner::MovedOrder(bool up) const
{
    if (!selection_.items.empty()) {
        return form::Moved(form::CountOf(*model_, form::CollectionOf(selection_)), SelectedItems(), up);
    }
    const form::Components selected = Selected();
    std::set<size_t> places;
    for (const form::Component* component : selected) {
        if (!HasPlace(*component) || component->parent != selected.front()->parent) {
            return {};
        }
        places.insert(PlaceOf(*component));
    }
    return form::Moved(selected.front()->parent->children.size(), places, up);
}

bool FormDesigner::CanMoveItems(bool up) const
{
    return model_ && editable_ && !std::ranges::is_sorted(MovedOrder(up));
}

void FormDesigner::MoveItems(bool up)
{
    if (!selection_.items.empty()) {
        ChangeItems([&] { return form::MoveItems(*model_, form::CollectionOf(selection_), SelectedItems(), up); });
        return;
    }
    const form::Component& parent = *Selected().front()->parent;
    form::Components order;
    std::ranges::transform(MovedOrder(up), std::back_inserter(order), [&](size_t place) { return parent.children[place].get(); });
    Reorder([&] { return form::Reorder(*model_, parent, order); });
}
