#include "FormItems.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "DfmEdit.h"
#include "FormText.h"
#include "Project.h"
#include "TextFile.h"

namespace form {
namespace {

[[noreturn]] void Refuse(const std::wstring& reason)
{
    throw xml::Error(reason);
}

/// A collection as the form has it.
struct Content {
    Target owner;
    const dfm::Property* own = nullptr;       ///< In the file itself.
    const dfm::Property* inherited = nullptr; ///< In an ancestor.
    const vcl::Class* type = nullptr;         ///< Of the collection.

    const dfm::Property* Shown() const { return own ? own : inherited; }
};

Content Find(const Model& model, const Collection& collection)
{
    Content content;
    content.owner = Resolve(model, collection.owner);
    if (!content.owner.component) {
        Refuse(L"The component does not exist any more.");
    }
    const auto only = [](const dfm::Property* property) {
        return property && property->value.kind == dfm::Value::Kind::Collection ? property : nullptr;
    };
    const dfm::Owner* own = content.owner.own;
    content.own       = only(own ? own->Find(collection.name) : nullptr);
    content.inherited = only(collection.owner.items.empty() ? content.owner.component->Inherited(collection.name) : nullptr);
    const vcl::Property* property = content.owner.like ? content.owner.like->Find(collection.name) : nullptr;
    content.type = property ? property->type->type : nullptr;
    return content;
}

/// Why nothing of it can be changed here; empty if it can.
std::wstring WhyFixed(const Model& model, const Collection& collection, const Content& content)
{
    const vcl::Class* item = content.type ? content.type->item : nullptr;
    if (content.owner.shown && !content.owner.own) {
        return L"This item comes from an ancestor and can only be changed there.";
    }
    if ((item && item->Is(L"TActionClient")) || EqualNoCase(collection.name, L"ActionBars")) {
        return L"The items of an action manager belong to its toolbars and ribbons. Add, delete or move them in C++Builder, "
               L"with the editor of the manager.";
    }
    if (EqualNoCase(collection.name, L"ControlCollection")) {
        return L"The cells follow the controls that are in them. Add, delete or move the controls.";
    }
    if (EqualNoCase(collection.name, L"Tabs") && content.owner.component->Is(L"TCustomRibbon")) {
        return L"The tabs of a ribbon follow its pages. Change them in C++Builder.";
    }
    if (!content.Shown() && !model.missing.empty() && !Introduced(*content.owner.component)) {
        return L"The form of " + model.missing + L" was not found, so that the items in it are unknown.";
    }
    return {};
}

/// The items without an indentation.
std::vector<std::string> TextsOf(const Model& model, const Content& content, const dfm::Property* property)
{
    std::vector<std::string> texts;
    if (!property) {
        return texts;
    }
    const std::string* text = &model.document->file.text;
    if (property != content.own) {
        for (const dfm::Object* layer : content.owner.component->layers) {
            if (layer->Find(property->name) == property) {
                text = &TextOf(model, *layer);
                break;
            }
        }
    }
    for (const dfm::Item& item : property->value.items) {
        texts.push_back(Reindent(std::string_view(*text).substr(item.span.begin, item.span.end - item.span.begin),
                                 IndentOf(*text, item.span.begin), {}, "\n"));
    }
    return texts;
}

std::string Join(const std::vector<std::string>& items, const std::string& inner, std::string_view lineEnd)
{
    std::string text = "<";
    for (const std::string& item : items) {
        text += std::string(lineEnd) + inner + Reindent(item, {}, inner, lineEnd);
    }
    return text + ">";
}

/// Without the component if the file has nothing of it any more, as it is only inherited. Likewise with those around it.
std::string WithoutEmpty(std::string text, Path path)
{
    for (; !path.empty(); path.pop_back()) {
        const std::unique_ptr<dfm::Object> root = dfm::Parse(text);
        const dfm::Object* at = root.get();
        for (const std::wstring& name : path) {
            const auto it = std::ranges::find_if(at->children, [&name](const auto& child) { return EqualNoCase(child->name, name); });
            if (it == at->children.end()) {
                return text;
            }
            at = it->get();
        }
        if (at->kind != dfm::Object::Kind::Inherited || at->index || !at->properties.empty() || !at->children.empty()) {
            return text;
        }
        const dfm::Span lines = Lines(text, at->span);
        text.erase(lines.begin, lines.end - lines.begin);
    }
    return text;
}

/// The text of the form with other items. What is again as in the ancestor is not stored.
std::string WithItems(const Model& model, const Collection& collection, const Content& content,
                      const std::vector<std::string>& items, std::vector<Change> changes = {})
{
    std::optional<std::string> present; // someone may have indented them in another way
    if (content.own && !content.own->value.items.empty()) {
        present = IndentOf(model.document->file.text, content.own->value.items.front().span.begin);
    }
    std::optional<dfm::MakeValue> value = [items, present](std::string_view indent, std::string_view lineEnd) {
        return Join(items, present.value_or(std::string(indent) + std::string(kStep)), lineEnd);
    };
    if (content.inherited && TextsOf(model, content, content.inherited) == items) {
        value.reset();
    }
    const bool stored = value.has_value();
    changes.push_back({collection.owner, {{collection.name, std::move(value)}}});
    std::string text = Apply(model, std::move(changes));
    return stored ? text : WithoutEmpty(std::move(text), collection.owner.path);
}

/// The first number from one on that no other item has in the same property.
std::string FirstFree(const Content& content, const std::string& line, size_t from)
{
    const size_t begin = line.find_first_not_of(' ');
    const std::wstring property = FromUtf8(line.substr(begin, line.find(' ', begin) - begin));
    const size_t at    = line.find('@');
    const size_t end   = std::min(line.find_first_not_of("0123456789", at + 1), line.size());
    const size_t value = line.find("= ") + 2;
    for (size_t number = from;; ++number) {
        const std::string changed = line.substr(0, at) + std::to_string(number) + line.substr(end);
        std::wstring wanted = FromUtf8(changed.substr(value));
        if (wanted.starts_with(L'\'')) {
            wanted = wanted.substr(1, wanted.size() - 2);
        }
        const dfm::Property* present = content.Shown();
        if (!present || std::ranges::none_of(present->value.items, [&](const dfm::Item& item) {
                const dfm::Property* other = item.Find(property);
                return other && EqualNoCase(other->value.text, wanted);
            })) {
            return changed;
        }
    }
}

/// @param radio  A task dialog has two collections of the same class, which differ in their items.
std::string NewItem(const Content& content, bool radio)
{
    const vcl::ItemCreation* creation = content.type ? vcl::FindItemCreation(content.type->name) : nullptr;
    if (!creation) {
        Refuse(L"What a new item of this collection needs is unknown. Add it in C++Builder.");
    }
    std::string text = "item\n";
    for (std::string line : creation->stored) {
        if (const size_t name = line.find("@name"); name != std::string::npos) {
            line.replace(name, 5, ToUtf8(content.owner.component->name));
        }
        if (const size_t at = line.find('@'); at != std::string::npos) {
            line = FirstFree(content, line, std::stoul(line.substr(at + 1)));
        }
        if (creation->className == L"TCoolBand" && line.starts_with("  Width = ")) { // as wide as the bar
            line = "  Width = " + std::to_string(std::max(0LL, content.owner.component->Integer(L"Width", 0) - 6));
        }
        text += line + "\n";
    }
    if (radio) {
        text = "item\n" + FirstFree(content, "  Caption = 'RadioButton@1'", 1) + "\n";
    }
    return text + "end";
}

/// The controls in a grid panel keep their cells if a column or a row goes. One with controls cannot go.
std::vector<Change> ShiftCells(const Collection& collection, const Content& content, const std::set<size_t>& gone)
{
    const bool columns = EqualNoCase(collection.name, L"ColumnCollection");
    if (!content.owner.component->Is(L"TCustomGridPanel") || (!columns && !EqualNoCase(collection.name, L"RowCollection"))) {
        return {};
    }
    const std::wstring place = columns ? L"Column" : L"Row";
    const dfm::Property* cells = content.owner.component->Find(L"ControlCollection");
    std::vector<Change> changes;
    for (size_t i = 0; cells && i < cells->value.items.size(); ++i) {
        const auto number = [&](const std::wstring& name, long long standard) {
            const dfm::Property* property = cells->value.items[i].Find(name);
            return property ? property->value.number : standard;
        };
        const long long first = number(place, 0);
        const long long count = std::max(1LL, number(place + L"Span", 1));
        long long before = 0;
        for (const size_t index : gone) {
            const auto at = static_cast<long long>(index);
            if (at >= first && at < first + count) {
                Refuse(columns ? L"The column still has controls. Move or delete them first." : L"The row still has controls. Move or delete them first.");
            }
            before += at < first;
        }
        if (before > 0) {
            if (cells != (content.owner.own ? content.owner.own->Find(L"ControlCollection") : nullptr)) {
                Refuse(L"The cells of " + content.owner.component->name + L" are in an ancestor and cannot follow.");
            }
            Selection cell = collection.owner;
            cell.items.emplace_back(cells->name, i);
            changes.push_back({std::move(cell), {{place, dfm::Text(std::to_string(first - before))}}});
        }
    }
    return changes;
}

Changed Select(const Collection& collection, std::string text, std::optional<size_t> item, std::set<size_t> others = {})
{
    Changed changed;
    changed.text = std::move(text);
    changed.selection.push_back(collection.owner.path);
    changed.items = collection.owner.items;
    if (item) {
        changed.items.emplace_back(collection.name, *item);
    }
    changed.otherItems = std::move(others);
    return changed;
}

Content FindToChange(const Model& model, const Collection& collection)
{
    Content content = Find(model, collection);
    if (const std::wstring reason = WhyFixed(model, collection, content); !reason.empty()) {
        Refuse(reason);
    }
    return content;
}

} // namespace

Collection CollectionOf(const Selection& item)
{
    Collection collection{item, item.items.back().first};
    collection.owner.items.pop_back();
    return collection;
}

std::vector<Collection> CollectionsOf(const Model& model, const Selection& owner)
{
    std::vector<Collection> collections;
    const Target target = Resolve(model, owner);
    if (!target.like) {
        return collections;
    }
    for (const vcl::Property& property : target.like->properties) {
        const vcl::Class* type = property.type->type;
        if (!type || !type->item || !vcl::FindItemCreation(type->name) ||
            (property.owner && !vcl::IsStoredByName(property.owner->name, property.name)) ||
            !vcl::IsStoredByName(target.like->name, property.name)) {
            continue;
        }
        Collection collection{owner, property.name};
        if (WhyFixed(model, collection, Find(model, collection)).empty()) {
            collections.push_back(std::move(collection));
        }
    }
    return collections;
}

size_t CountOf(const Model& model, const Collection& collection)
{
    const dfm::Property* property = Find(model, collection).Shown();
    return property ? property->value.items.size() : 0;
}

Changed AddItem(const Model& model, const Collection& collection)
{
    const Content content = FindToChange(model, collection);
    std::vector<std::string> items = TextsOf(model, content, content.Shown());
    items.push_back(NewItem(content, EqualNoCase(collection.name, L"RadioButtons")));
    return Select(collection, WithItems(model, collection, content, items), items.size() - 1);
}

Changed DeleteItems(const Model& model, const Collection& collection, const std::set<size_t>& gone)
{
    const Content content = FindToChange(model, collection);
    const std::vector<std::string> before = TextsOf(model, content, content.Shown());
    std::vector<std::string> items;
    for (size_t i = 0; i < before.size(); ++i) {
        if (!gone.contains(i)) {
            items.push_back(before[i]);
            continue;
        }
        const dfm::Property* control = content.Shown()->value.items[i].Find(L"Control");
        if (control && EqualNoCase(collection.name, L"Bands")) {
            Refuse(L"The band belongs to " + control->value.text + L". Delete or move that one.");
        }
    }
    std::string text = WithItems(model, collection, content, items, ShiftCells(collection, content, gone));
    return Select(collection, std::move(text),
                  items.empty() || gone.empty() ? std::nullopt : std::optional(std::min(*gone.begin(), items.size() - 1)));
}

std::vector<size_t> Moved(size_t count, const std::set<size_t>& moving, bool up)
{
    std::vector<size_t> order;
    for (size_t i = 0; i < count; ++i) {
        if (!moving.contains(i)) {
            order.push_back(i);
        }
    }
    if (!moving.empty()) {
        const size_t last = std::min(count, *moving.rbegin() + 2); // where the block ends
        const size_t at   = up ? *moving.begin() - std::min<size_t>(*moving.begin(), 1) : last - moving.size();
        order.insert(order.begin() + static_cast<ptrdiff_t>(at), moving.begin(), moving.end());
    }
    return order;
}

Changed MoveItems(const Model& model, const Collection& collection, const std::set<size_t>& moving, bool up)
{
    const Content content = FindToChange(model, collection);
    const std::vector<std::string> before = TextsOf(model, content, content.Shown());
    std::vector<std::string> items;
    std::set<size_t> places;
    for (const size_t from : Moved(before.size(), moving, up)) {
        if (moving.contains(from)) {
            places.insert(items.size());
        }
        items.push_back(before[from]);
    }
    std::string text = WithItems(model, collection, content, items);
    const size_t first = *places.begin();
    places.erase(places.begin());
    return Select(collection, std::move(text), first, std::move(places));
}

} // namespace form
