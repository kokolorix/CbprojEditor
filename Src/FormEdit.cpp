#include "FormEdit.h"

#include <algorithm>
#include <cwctype>
#include <map>
#include <memory>
#include <set>

#include "DfmEdit.h"
#include "FormPainter.h"
#include "FormProperties.h"
#include "FormText.h"
#include "Project.h"
#include "TextFile.h"

namespace form {
namespace {

using Kind   = dfm::Value::Kind;
using TypeOf = vcl::Type::Kind;

constexpr int kAway = 8; ///< How far a copy is from its original.

[[noreturn]] void Refuse(const std::wstring& reason)
{
    throw xml::Error(reason);
}

/// Changes to one text at places that do not overlap.
class Splices {
public:
    void Add(size_t begin, size_t end, std::string text) { all_.push_back({begin, end, std::move(text)}); }

    std::string Apply(std::string text) const
    {
        std::vector<Splice> sorted = all_;
        std::ranges::stable_sort(sorted, {}, &Splice::begin);
        for (size_t i = sorted.size(); i-- > 0;) {
            text.replace(sorted[i].begin, sorted[i].end - sorted[i].begin, sorted[i].text);
        }
        return text;
    }

    /// Whether something else removes the place.
    bool Removes(size_t at) const
    {
        return std::ranges::any_of(all_, [at](const Splice& s) { return s.begin <= at && at < s.end; });
    }

private:
    struct Splice {
        size_t begin;
        size_t end;
        std::string text;
    };
    std::vector<Splice> all_;
};

vcl::Role RoleOf(const vcl::Class* like, bool control)
{
    if (!control) {
        return vcl::Role::Component;
    }
    return like && like->Is(L"TControl") && !like->Is(L"TWinControl") ? vcl::Role::Graphic : vcl::Role::Window;
}

bool IsFrame(const Component& component)
{
    return component.parent && std::ranges::any_of(component.layers, [](const dfm::Object* layer) {
               return layer->kind == dfm::Object::Kind::Inline;
           });
}

/// What a class most likely is, also one that is not of the VCL.
const vcl::Class* ClassOf(const Model& model, std::wstring_view className)
{
    if (const vcl::Class* type = vcl::FindClass(className)) {
        return type;
    }
    const vcl::Class* like = nullptr;
    ForEach(*model.root, [&](const Component& component) {
        if (!like && EqualNoCase(component.className, className)) {
            like = component.like;
        }
    });
    return like;
}

/// The object in a tree at the same place, by the names of the path.
const dfm::Object* Locate(const dfm::Object& root, const Path& path)
{
    const dfm::Object* at = &root;
    for (const std::wstring& name : path) {
        const auto it = std::ranges::find_if(at->children, [&name](const auto& child) { return EqualNoCase(child->name, name); });
        if (it == at->children.end()) {
            return nullptr;
        }
        at = it->get();
    }
    return at;
}

// --- References ---

/// Whether a property may name another component.
bool IsReference(const vcl::Class* like, const dfm::Property& property)
{
    if (property.value.kind != Kind::Name || EqualNoCase(property.value.text, L"True") ||
        EqualNoCase(property.value.text, L"False") || EqualNoCase(property.value.text, L"nil")) {
        return false;
    }
    const vcl::Property* known = like ? vcl::FindPath(*like, property.name) : nullptr;
    if (!known) {
        return true;
    }
    return known->type->kind == TypeOf::Other || (known->type->kind == TypeOf::Class &&
                                                  (!known->type->type || known->type->type->Is(L"TComponent")));
}

bool IsKnownReference(const vcl::Class* like, const dfm::Property& property)
{
    const vcl::Property* known = like ? vcl::FindPath(*like, property.name) : nullptr;
    return known && known->type->kind == TypeOf::Class && known->type->type && known->type->type->Is(L"TComponent") &&
           IsReference(like, property);
}

/// The name before the first dot.
std::wstring FirstName(const std::wstring& text)
{
    return text.substr(0, text.find(L'.'));
}

/// The value of an unknown property may also be one of an enumeration, which looks like a name but for its case.
bool RefersTo(const vcl::Class* like, const dfm::Property& property, const std::wstring& name)
{
    const std::wstring first = FirstName(property.value.text);
    return IsReference(like, property) && (IsKnownReference(like, property) ? EqualNoCase(first, name) : first == name);
}

using TakeProperty = std::function<void(const vcl::Class* like, const dfm::Property& property, const dfm::Property* collection,
                                        const dfm::Item* item)>;

/// The properties of an object and of the items in its collections.
void ForEachProperty(const vcl::Class* like, const dfm::Owner& owner, const TakeProperty& take,
                     const dfm::Property* collection = nullptr, const dfm::Item* item = nullptr)
{
    for (const dfm::Property& property : owner.properties) {
        take(like, property, collection, item);
        if (property.value.kind == Kind::Collection) {
            for (const dfm::Item& other : property.value.items) {
                ForEachProperty(ItemClass(like, property.name, other), other, take, &property, &other);
            }
        }
    }
}

/// Those of all components in the file itself.
void ForEachOwnProperty(const Model& model, const TakeProperty& take)
{
    ForEach(*model.root, [&take](const Component& component) {
        if (component.own) {
            ForEachProperty(component.like, *component.own, take);
        }
    });
}

/// A panel with cells keeps an item for each control in it, and a ribbon a tab for each page.
bool IsCell(const dfm::Property* collection, const dfm::Property& property)
{
    return collection && ((EqualNoCase(property.name, L"Control") &&
                           (EqualNoCase(collection->name, L"ControlCollection") || EqualNoCase(collection->name, L"Bands"))) ||
                          (EqualNoCase(property.name, L"Page") && EqualNoCase(collection->name, L"Tabs")));
}

/// Without an item, up to the one before it.
void RemoveItem(std::string_view text, const dfm::Property& collection, const dfm::Item& item, Splices& splices)
{
    size_t begin = text.find('<', collection.nameSpan.end) + 1;
    for (const dfm::Item& other : collection.value.items) {
        if (&other == &item) {
            break;
        }
        begin = other.span.end;
    }
    splices.Add(begin, item.span.end, {});
}

void RemoveReferences(const Model& model, const std::set<std::wstring>& names, bool onlyCells, Splices& splices)
{
    const std::string& text = model.document->file.text;
    ForEachOwnProperty(model, [&](const vcl::Class* like, const dfm::Property& property, const dfm::Property* collection,
                                  const dfm::Item* item) {
        if (splices.Removes(property.nameSpan.begin) ||
            std::ranges::none_of(names, [&](const std::wstring& name) { return RefersTo(like, property, name); })) {
            return;
        }
        if (IsCell(collection, property)) {
            RemoveItem(text, *collection, *item, splices);
        } else if (!onlyCells) {
            const dfm::Span lines = Lines(text, {property.nameSpan.begin, property.value.span.end});
            splices.Add(lines.begin, lines.end, {});
        }
    });
}

// --- Places among the children ---

/// The number in brackets behind the class.
std::optional<dfm::Span> IndexSpan(std::string_view text, const dfm::Object& object)
{
    if (!object.index) {
        return std::nullopt;
    }
    const size_t open  = text.find('[', object.span.begin);
    const size_t close = text.find(']', open);
    return close < object.headerEnd ? std::optional(dfm::Span{open, close + 1}) : std::nullopt;
}

/// An inherited form numbers its own components; those behind the changed ones get another number, too.
void ShiftIndex(std::string_view text, const dfm::Object& object, int by, Splices& splices)
{
    if (const std::optional<dfm::Span> span = by != 0 ? IndexSpan(text, object) : std::nullopt) {
        splices.Add(span->begin, span->end, "[" + std::to_string(std::max(0, *object.index + by)) + "]");
    }
}

struct Piece {
    vcl::Role role;
    std::string text; ///< Without an indentation, and without a number.
};

/// Puts objects into a component of which the file has nothing yet. As it is only inherited, so are those between it and
/// the last one that the file has.
void InsertInherited(const Model& model, const Component& host, const std::vector<std::string>& objects, Splices& splices)
{
    const std::string& text = model.document->file.text;
    const std::string lineEnd = LineEndOf(text);
    std::vector<const Component*> chain{&host};
    while (!chain.front()->parent->own) {
        chain.insert(chain.begin(), chain.front()->parent);
    }
    const Component& parent = *chain.front()->parent;
    std::string indent = IndentOf(text, parent.own->span.begin);
    std::string added;
    std::string ends;
    for (const Component* component : chain) {
        indent += kStep;
        added += lineEnd + indent + "inherited " + ToUtf8(component->name) + ": " + ToUtf8(component->className);
        ends = lineEnd + indent + "end" + ends;
    }
    indent += kStep;
    for (const std::string& object : objects) {
        added += lineEnd + indent + Reindent(object, {}, indent, lineEnd);
    }
    // Behind the last one that comes earlier in the ancestor.
    size_t at = parent.own->properties.empty() ? parent.own->headerEnd : parent.own->properties.back().value.span.end;
    for (const auto& child : parent.children) {
        if (child.get() == chain.front()) {
            break;
        }
        at = child->own ? std::max(at, child->own->span.end) : at;
    }
    splices.Add(at, at, added + ends);
}

/// Puts new components into a parent: those without a window first, then those with one, then the others, as
/// the VCL stores them.
void Insert(const Model& model, const Component& host, std::vector<Piece> pieces, const std::set<const Component*>& leaving,
            Splices& splices)
{
    const std::string& text = model.document->file.text;
    const std::string lineEnd = LineEndOf(text);
    std::ranges::stable_sort(pieces, {}, &Piece::role);

    // As long as the ancestor has components behind it, a new one is stored with its place.
    const bool derived = std::ranges::any_of(host.children, [](const auto& child) { return !Introduced(*child); });
    const auto numbered = [&](size_t index) {
        const Piece& piece = pieces[index];
        const bool behind = derived && std::ranges::any_of(host.children, [&piece](const auto& child) {
            return !Introduced(*child) && RoleOf(*child) > piece.role;
        });
        if (!behind) {
            return piece.text;
        }
        const auto before = std::ranges::count_if(host.children, [&](const auto& child) {
            return RoleOf(*child) <= piece.role && !leaving.contains(child.get());
        });
        const size_t end = std::min(piece.text.find_first_of("\r\n"), piece.text.size());
        return piece.text.substr(0, end) + " [" + std::to_string(before + static_cast<ptrdiff_t>(index)) + "]" +
               piece.text.substr(end);
    };

    if (!host.own) {
        std::vector<std::string> objects;
        for (size_t i = 0; i < pieces.size(); ++i) {
            objects.push_back(numbered(i));
        }
        InsertInherited(model, host, objects, splices);
        return;
    }

    const std::string indent = IndentOf(text, host.own->span.begin) + std::string(kStep);
    std::map<const dfm::Object*, vcl::Role> roles;
    for (const auto& child : host.children) {
        if (child->own) {
            roles[child->own] = RoleOf(*child);
        }
    }
    const auto& siblings = host.own->children;
    std::vector<int> shifts(siblings.size(), 0);
    for (size_t i = 0; i < pieces.size(); ++i) {
        size_t behind = siblings.size();
        while (behind > 0 && roles[siblings[behind - 1].get()] > pieces[i].role) {
            --behind;
        }
        const size_t at = behind > 0                       ? siblings[behind - 1]->span.end
                          : host.own->properties.empty() ? host.own->headerEnd
                                                          : host.own->properties.back().value.span.end;
        splices.Add(at, at, lineEnd + indent + Reindent(numbered(i), {}, indent, lineEnd));
        for (size_t j = behind; j < siblings.size(); ++j) {
            ++shifts[j];
        }
    }
    for (size_t i = 0; i < siblings.size(); ++i) {
        if (!splices.Removes(siblings[i]->span.begin)) {
            ShiftIndex(text, *siblings[i], shifts[i], splices);
        }
    }
}

/// What has lost its action keeps what it had from it, as in C++Builder.
std::string KeepFromActions(const Model& model, std::string text, const std::set<std::wstring>& names)
{
    ForEach(*model.root, [&](const Component& user) {
        const dfm::Property* reference = user.own ? user.own->Find(L"Action") : nullptr;
        if (!reference || !user.like || names.contains(user.name) || !names.contains(reference->value.text)) {
            return;
        }
        const Component* action = nullptr;
        ForEach(*model.root, [&](const Component& other) {
            action = other.name == reference->value.text && other.Is(L"TContainedAction") ? &other : action;
        });
        if (!action) {
            return;
        }
        for (const wchar_t* name : {L"AutoCheck", L"Caption", L"Checked", L"Enabled", L"GroupIndex", L"HelpContext", L"HelpKeyword",
                                    L"HelpType", L"Hint", L"ImageIndex", L"ImageName", L"ShortCut", L"Visible", L"OnExecute"}) {
            const wchar_t* target = std::wstring_view(name) == L"OnExecute" ? L"OnClick" : name;
            const dfm::Property* value = action->Find(name);
            if (!value || !user.like->Find(target) || user.Find(target)) {
                continue;
            }
            const std::unique_ptr<dfm::Object> root = dfm::Parse(text);
            const dfm::Object* object = Locate(*root, Model::PathOf(user));
            if (!object) {
                return;
            }
            const dfm::MakeValue make = value->value.kind == Kind::String ? dfm::Quoted(value->value.text)
                                                                          : dfm::Text(ToUtf8(value->value.text));
            text = dfm::SetProperty(text, *object, target, make,
                                    [&user](std::wstring_view property) { return vcl::PlaceOf(*user.like, property); });
        }
    });
    return text;
}

/// Removes components with their lines. The numbers of those behind them follow.
void Remove(const Model& model, const Components& components, Splices& splices)
{
    const std::string& text = model.document->file.text;
    std::map<const Component*, std::set<const dfm::Object*>> byParent;
    for (const Component* component : components) {
        const dfm::Span lines = Lines(text, component->own->span);
        splices.Add(lines.begin, lines.end, {});
        byParent[component->parent].insert(component->own);
    }
    for (const auto& [parent, gone] : byParent) {
        int shift = 0;
        for (const auto& child : parent->own->children) {
            if (gone.contains(child.get())) {
                --shift;
            } else {
                ShiftIndex(text, *child, shift, splices);
            }
        }
    }
}

// --- Single objects ---

/// An object on its own, whose properties can be set one by one.
class Loose {
public:
    Loose(std::string text, const vcl::Class* like) : text_(std::move(text)), like_(like) { object_ = dfm::Parse(text_); }

    void Set(std::wstring_view property, const dfm::MakeValue& value)
    {
        Take(dfm::SetProperty(text_, *object_, property, value,
                              [this](std::wstring_view name) { return like_ ? vcl::PlaceOf(*like_, name) : std::nullopt; }));
    }
    void Set(std::wstring_view property, long long value) { Set(property, dfm::Text(std::to_string(value))); }
    const dfm::Object& Object() const { return *object_; }
    const std::string& Text() const { return text_; }
    void Take(std::string text)
    {
        text_   = std::move(text);
        object_ = dfm::Parse(text_);
    }

private:
    std::string text_;
    const vcl::Class* like_;
    std::unique_ptr<dfm::Object> object_;
};

/// Behind the other controls of the parent.
long long NextTabOrder(const Component& host, const std::set<const Component*>& leaving = {})
{
    long long next = 0;
    for (const auto& child : host.children) {
        if (RoleOf(*child) == vcl::Role::Window && !leaving.contains(child.get())) {
            next = std::max(next + (child->Find(L"TabOrder") ? 0 : 1), child->Integer(L"TabOrder", -1) + 1);
        }
    }
    return next;
}

bool HasTabOrder(const vcl::Class* like)
{
    return like && like->Find(L"TabOrder");
}

/// Gives a control in a grid panel the first cell that is free.
std::string AddCells(const Component& host, const std::vector<std::wstring>& names, std::string text)
{
    if (!host.Is(L"TCustomGridPanel") || names.empty()) {
        return text;
    }
    const std::unique_ptr<dfm::Object> root = dfm::Parse(text);
    const dfm::Object* object = Locate(*root, Model::PathOf(host));
    const dfm::Property* cells = object ? object->Find(L"ControlCollection") : nullptr;
    const auto count = [&](const wchar_t* name) {
        const dfm::Property* property = host.Find(name);
        return property ? property->value.items.size() : size_t{2};
    };
    if (!cells) {
        Refuse(L"The cells of " + host.name + L" are in an ancestor, so that nothing can be added to them here.");
    }
    std::set<std::pair<long long, long long>> used;
    for (const dfm::Item& item : cells->value.items) {
        const auto number = [&item](const wchar_t* name) {
            const dfm::Property* property = item.Find(name);
            return property ? property->value.number : 0;
        };
        const long long column = number(L"Column");
        const long long row    = number(L"Row");
        for (long long x = 0; x < std::max(1LL, number(L"ColumnSpan")); ++x) {
            for (long long y = 0; y < std::max(1LL, number(L"RowSpan")); ++y) {
                used.insert({row + y, column + x});
            }
        }
    }
    const std::string lineEnd = LineEndOf(text);
    const std::string indent  = IndentOf(text, object->span.begin) + "    ";
    const size_t columns = count(L"ColumnCollection");
    const size_t rows    = count(L"RowCollection");
    std::string added;
    size_t cell = 0;
    for (const std::wstring& name : names) {
        while (cell < columns * rows && used.contains({static_cast<long long>(cell / columns), static_cast<long long>(cell % columns)})) {
            ++cell;
        }
        if (cell == columns * rows) {
            Refuse(L"The grid panel " + host.name + L" has no free cell.");
        }
        added += lineEnd + indent + "item" + lineEnd + indent + "  Column = " + std::to_string(cell % columns) + lineEnd + indent +
                 "  Control = " + ToUtf8(name) + lineEnd + indent + "  Row = " + std::to_string(cell / columns) + lineEnd + indent + "end";
        ++cell;
    }
    const size_t at = cells->value.items.empty() ? cells->value.span.end - 1 : cells->value.items.back().span.end;
    return text.insert(at, added);
}

void CheckCells(const Component& host)
{
    if (host.Is(L"TCustomGridPanel") && !(host.own && host.own->Find(L"ControlCollection"))) {
        Refuse(L"The cells of " + host.name + L" are in an ancestor, so that nothing can be added to them here.");
    }
}

std::string WithoutIndex(std::string text)
{
    const std::unique_ptr<dfm::Object> object = dfm::Parse(text);
    if (const std::optional<dfm::Span> span = IndexSpan(text, *object)) {
        const size_t begin = text.find_last_not_of(' ', span->begin - 1) + 1;
        text.erase(begin, span->end - begin);
    }
    return text;
}

/// The component as if it was not inherited, without an indentation.
std::string Whole(const Model& model, const Component& component, const std::string& lineEnd)
{
    const dfm::Object& first = *component.layers.back();
    const std::string& source = TextOf(model, first);
    const auto raw = [&](const dfm::Object& layer) {
        const std::string& text = TextOf(model, layer);
        return Reindent(std::string_view(text).substr(layer.span.begin, layer.span.end - layer.span.begin),
                        IndentOf(text, layer.span.begin), {}, lineEnd);
    };
    if (component.layers.size() == 1 || (component.own && component.own->kind == dfm::Object::Kind::Inline)) {
        const dfm::Object& layer = component.own ? *component.own : first;
        return WithoutIndex(raw(layer));
    }
    if (IsFrame(component)) {
        Refuse(L"The frame " + component.name + L" comes from an ancestor. Copy it there.");
    }
    // The properties of the first layer, and what the others change.
    const size_t end = first.properties.empty() ? first.headerEnd : first.properties.back().value.span.end;
    Loose loose(WithoutIndex(Reindent(std::string_view(source).substr(first.span.begin, end - first.span.begin),
                                      IndentOf(source, first.span.begin), {}, lineEnd) +
                             lineEnd + "end"),
                component.like);
    for (size_t i = component.layers.size() - 1; i-- > 0;) {
        const dfm::Object& layer = *component.layers[i];
        const std::string& text  = TextOf(model, layer);
        for (const dfm::Property& property : layer.properties) {
            const std::string value = text.substr(property.value.span.begin, property.value.span.end - property.value.span.begin);
            const std::string from  = IndentOf(text, property.nameSpan.begin);
            const bool own = text.substr(property.nameSpan.end, property.value.span.begin - property.nameSpan.end).find('\n') !=
                             std::string::npos; // a long text begins on a line of its own
            loose.Set(property.name, [&](std::string_view indent, std::string_view) {
                return (own ? lineEnd + std::string(indent) + std::string(kStep) : std::string()) + Reindent(value, from, indent, lineEnd);
            });
        }
    }
    std::string text = loose.Text();
    std::string inner;
    for (const auto& child : component.children) {
        inner += std::string(kStep) + Reindent(Whole(model, *child, lineEnd), {}, kStep, lineEnd) + lineEnd;
    }
    return text.insert(text.rfind("end"), inner);
}

// --- Classes that belong into certain others ---

struct Belongs {
    const wchar_t* child;
    const wchar_t* parent;
    const wchar_t* other = nullptr;
};

constexpr Belongs kBelongs[]{{L"TTabSheet", L"TPageControl"},
                             {L"TToolButton", L"TToolBar"},
                             {L"TMenuItem", L"TMenu", L"TMenuItem"},
                             {L"TContainedAction", L"TContainedActionList"},
                             {L"TField", L"TDataSet"},
                             {L"TCard", L"TCustomCardPanel"},
                             {L"TCategoryPanel", L"TCustomCategoryPanelGroup"},
                             {L"TCustomRibbonPage", L"TRibbon"},
                             {L"TCustomRibbonGroup", L"TRibbonPage"},
                             {L"TRibbonApplicationMenuBar", L"TRibbon"},
                             {L"TCustomRibbonQuickAccessToolbar", L"TRibbon"}};

/// The VCL does not read a form with two ribbons.
void CheckRibbon(const Model& model, const vcl::Class* added)
{
    if (added && added->Is(L"TCustomRibbon")) {
        ForEach(*model.root, [](const Component& component) {
            if (component.Is(L"TCustomRibbon")) {
                Refuse(L"The form already has a ribbon, " + component.name + L". There can only be one.");
            }
        });
    }
}

} // namespace

bool Introduced(const Component& component)
{
    return component.parent && component.own && component.own->kind != dfm::Object::Kind::Inherited;
}

std::wstring WhyFixed(const Component& component)
{
    if (!component.parent) {
        return L"This is the form itself.";
    }
    if (Introduced(component)) {
        return {};
    }
    for (const Component* at = component.parent; at; at = at->parent) {
        if (IsFrame(*at)) {
            return component.name + L" belongs to the frame " + at->name + L" and can only be changed there.";
        }
    }
    return component.name + L" was introduced in an ancestor form and can only be changed there.";
}

Components Outermost(const Model& model, const Components& components)
{
    Components result;
    ForEach(*model.root, [&](const Component& component) {
        if (std::ranges::find(components, &component) == components.end()) {
            return;
        }
        for (const Component* at = component.parent; at; at = at->parent) {
            if (std::ranges::find(components, at) != components.end()) {
                return;
            }
        }
        result.push_back(&component);
    });
    return result;
}

bool IsIdentifier(std::wstring_view name)
{
    static const std::set<std::wstring_view> words{
        L"alignas", L"alignof", L"and", L"asm", L"auto", L"bool", L"break", L"case", L"catch", L"char", L"class", L"const",
        L"constexpr", L"continue", L"decltype", L"default", L"delete", L"do", L"double", L"else", L"enum", L"explicit", L"export",
        L"extern", L"false", L"float", L"for", L"friend", L"goto", L"if", L"inline", L"int", L"long", L"mutable", L"namespace",
        L"new", L"noexcept", L"not", L"nullptr", L"operator", L"or", L"private", L"protected", L"public", L"register", L"return",
        L"short", L"signed", L"sizeof", L"static", L"struct", L"switch", L"template", L"this", L"throw", L"true", L"try",
        L"typedef", L"typeid", L"typename", L"union", L"unsigned", L"using", L"virtual", L"void", L"volatile", L"wchar_t",
        L"while", L"xor", L"object", L"inherited", L"end", L"item"};
    const auto letter = [](wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'_'; };
    return !name.empty() && letter(name.front()) && name.size() <= 127 && !words.contains(name) &&
           std::ranges::all_of(name, [&letter](wchar_t c) { return letter(c) || (c >= L'0' && c <= L'9'); });
}

std::wstring NewName(std::wstring_view className, const Taken& taken)
{
    std::wstring base(className);
    if (base.size() > 1 && (base.front() == L'T' || base.front() == L't')) {
        base.erase(0, 1);
    }
    for (int i = 1;; ++i) {
        if (std::wstring name = base + std::to_wstring(i); !taken(name)) {
            return name;
        }
    }
}

const Component& HostFor(const Model& model, const Component& wanted, std::wstring_view className, std::optional<bool> control)
{
    const vcl::Class* like = ClassOf(model, className);
    const auto checked = [&](const Component& host) -> const Component& {
        for (const Component* at = &host; at && at->parent; at = at->parent) {
            if (IsFrame(*at)) {
                Refuse(L"The frame " + at->name + L" can only get new components in its own form.");
            }
        }
        return host;
    };
    for (const Belongs& rule : kBelongs) {
        if (!like || !like->Is(rule.child)) {
            continue;
        }
        for (const Component* at = &wanted; at; at = at->parent) {
            if (at->Is(rule.parent) || (rule.other && at->Is(rule.other))) {
                if (like->Is(L"TCustomRibbonPage")) {
                    Refuse(L"A page of a ribbon also needs a tab. Add it in C++Builder.");
                }
                return checked(*at);
            }
        }
        Refuse(L"A " + std::wstring(className) + L" can only be in a " + rule.parent + L". Select one first.");
    }
    if (!like && !control) {
        Refuse(L"The class " + std::wstring(className) + L" is unknown.");
    }
    if (like ? !like->Is(L"TControl") : !*control) {
        return *model.root;
    }
    const Component* host = &wanted;
    while (host->parent && !IsFrame(*host) && !TakesControls(*host)) {
        host = host->parent;
    }
    checked(*host);
    if (!TakesControls(*host)) {
        Refuse(L"A data module takes no controls.");
    }
    if (host->Is(L"TPageControl")) {
        Refuse(L"The page control " + host->name + L" takes only pages. Add one with New Page in its context menu.");
    }
    for (const wchar_t* other : {L"TCoolBar", L"TCustomRelativePanel", L"TCustomCardPanel", L"TCustomCategoryPanelGroup"}) {
        if (host->Is(other)) {
            Refuse(L"A " + host->className + L" keeps more about each of its controls than CbprojEditor knows. Add it in C++Builder.");
        }
    }
    if (like && (like->Is(L"TRibbonSpinEdit") || like->Is(L"TCustomRibbonComboBox"))) {
        Refuse(L"A " + std::wstring(className) + L" has to belong to an item of a ribbon group. Add it in C++Builder, with the editor of the action manager.");
    }
    if (host->Is(L"TCustomRibbon") || host->Is(L"TCustomRibbonPage") || host->Is(L"TCustomActionBar")) {
        Refuse(L"What is on " + host->name + L" comes from an action manager. Add it in C++Builder, with the editor of the manager.");
    }
    CheckCells(*host);
    return *host;
}

Changed Create(const Model& model, std::wstring_view className, const Component& host, const RECT& place, SIZE client,
               const Taken& taken, const MeasureText& measure)
{
    const vcl::Creation* creation = vcl::FindCreation(className);
    const vcl::Class* type = vcl::FindClass(className);
    if (!creation || !type) {
        Refuse(L"The class " + std::wstring(className) + L" is unknown.");
    }
    CheckRibbon(model, type);
    const std::string lineEnd = LineEndOf(model.document->file.text);
    const std::wstring name = NewName(creation->className, taken);
    std::string text = "object " + ToUtf8(name) + ": " + ToUtf8(creation->className) + lineEnd;
    for (std::string line : creation->stored) {
        if (const size_t at = line.find('@'); at != std::string::npos && line.compare(at - 1, 3, "'@'") == 0) {
            line.replace(at, 1, ToUtf8(name));
        }
        text += line + lineEnd;
    }
    Loose loose(text + "end", type);
    if (type->Is(L"TTabSheet") || type->Is(L"TCard")) {
        loose.Set(L"Caption", dfm::Quoted(name));
    } else {
        if (loose.Object().Find(L"TitleFont.Name")) { // that of the form
            const Font font = FontOf(host);
            loose.Set(L"TitleFont.Color", dfm::Text(ToUtf8(font.color)));
            loose.Set(L"TitleFont.Height", font.height);
            loose.Set(L"TitleFont.Name", dfm::Quoted(font.name));
        }
        loose.Set(L"Left", place.left);
        loose.Set(L"Top", place.top);
        if (type->Is(L"TControl")) {
            const bool given = place.right > place.left && place.bottom > place.top;
            const vcl::Property* align = type->Find(L"Align");
            const std::wstring side = align && align->standard ? vcl::ToText(*align->type, *align->standard) : L"";
            const auto stored = [&loose](const wchar_t* property, long long standard) {
                const dfm::Property* found = loose.Object().Find(property);
                return found ? found->value.number : standard;
            };
            if (type->Is(L"TCustomLabel") && !given && measure) {
                const SIZE size = measure(host, name);
                loose.Set(L"Width", size.cx);
                loose.Set(L"Height", size.cy);
            } else if (given) {
                loose.Set(L"Width", place.right - place.left);
                loose.Set(L"Height", place.bottom - place.top);
                if (type->Is(L"TCustomLabel") && type->Find(L"AutoSize")) {
                    loose.Set(L"AutoSize", dfm::Text("False"));
                }
            }
            if (side == L"alTop" || side == L"alBottom") {
                loose.Set(L"Left", 0);
                loose.Set(L"Width", client.cx);
                loose.Set(L"Top", side == L"alTop" ? 0 : std::max(0LL, client.cy - stored(L"Height", 0)));
            }
            if (side == L"alLeft" || side == L"alRight") {
                loose.Set(L"Top", 0);
                loose.Set(L"Height", client.cy);
                loose.Set(L"Left", side == L"alLeft" ? 0 : std::max(0LL, client.cx - stored(L"Width", 0)));
            }
            if (HasTabOrder(type)) {
                loose.Set(L"TabOrder", NextTabOrder(host));
            }
        }
    }

    Changed changed;
    Splices splices;
    Insert(model, host, {{creation->role, loose.Text()}}, {}, splices);
    changed.text = AddCells(host, {name}, splices.Apply(model.document->file.text));
    if (type->Is(L"TMainMenu") && model.root->Is(L"TCustomForm") && !model.root->Find(L"Menu")) { // as the VCL does
        const std::unique_ptr<dfm::Object> root = dfm::Parse(changed.text);
        const vcl::Class* like = model.root->like;
        changed.text = dfm::SetProperty(changed.text, *root, L"Menu", dfm::Text(ToUtf8(name)),
                                        [like](std::wstring_view property) { return vcl::PlaceOf(*like, property); });
    }
    dfm::Parse(changed.text); // only to be sure
    Path path = Model::PathOf(host);
    path.push_back(name);
    changed.selection.push_back(std::move(path));
    changed.added.push_back({ToUtf8(creation->className), ToUtf8(name)});
    changed.units.push_back(creation->unit);
    if (type->Is(L"TCustomRibbon")) {
        changed.units.push_back("Vcl.RibbonLunaStyleActnCtrls"); // the one that StyleName asks for
    }
    return changed;
}

Changed Create(const Model& model, const Entry& entry, const Component& host)
{
    const vcl::Creation* creation = vcl::FindCreation(entry.className);
    const vcl::Class* type = vcl::FindClass(entry.className);
    if (!creation || !type) {
        Refuse(L"The class " + entry.className + L" is unknown.");
    }
    HostFor(model, host, entry.className); // only to be sure
    const std::string lineEnd = LineEndOf(model.document->file.text);
    std::string text = "object " + ToUtf8(entry.name) + ": " + ToUtf8(creation->className) + lineEnd;
    for (std::string line : creation->stored) {
        if (line.ends_with("'@'")) {
            line.replace(line.size() - 2, 1, ToUtf8(entry.name));
        }
        text += line + lineEnd;
    }
    Loose loose(text + "end", type);
    for (const auto& [property, value] : entry.strings) {
        loose.Set(property, dfm::Quoted(value));
    }
    Changed changed;
    Splices splices;
    Insert(model, host, {{creation->role, loose.Text()}}, {}, splices);
    changed.text = splices.Apply(model.document->file.text);
    dfm::Parse(changed.text);
    Path path = Model::PathOf(host);
    path.push_back(entry.name);
    changed.selection.push_back(std::move(path));
    changed.added.push_back({ToUtf8(creation->className), ToUtf8(entry.name)});
    changed.units.push_back(creation->unit);
    return changed;
}

std::wstring NameByCaption(const std::wstring& caption, const Taken& taken)
{
    std::wstring base;
    std::ranges::copy_if(caption, std::back_inserter(base), [](wchar_t c) {
        return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9');
    });
    if (base.empty() || (base.front() >= L'0' && base.front() <= L'9')) {
        base.insert(0, 1, L'N');
    }
    return NewName(base.starts_with(L'T') || base.starts_with(L't') ? L"T" + base : base, taken);
}

vcl::Role RoleOf(const Component& component)
{
    const vcl::Role role = RoleOf(component.like, component.control);
    // Without the class it is only a guess. But the file has the tab order of each window.
    const bool window = component.type || !component.parent || !component.children.empty() || component.Find(L"TabOrder");
    return role == vcl::Role::Window && !window ? vcl::Role::Graphic : role;
}

bool TakesControls(const Component& component)
{
    if (!component.control) {
        return false;
    }
    for (const wchar_t* name : {L"TCustomForm", L"TCustomFrame", L"TCustomPanel", L"TCustomGroupBox", L"TScrollingWinControl"}) {
        if (component.Is(name) && !component.Is(L"TCustomRadioGroup")) {
            return true;
        }
    }
    for (const vcl::Class* type = component.like; type; type = type->base) {
        if (const vcl::Creation* creation = vcl::FindCreation(type->name); creation && creation->container) {
            return true;
        }
    }
    return false;
}

namespace {

/// Puts a component where its place in a form file says, among those that are there already.
void PutAt(Components& order, const Component* component, std::optional<int> index)
{
    size_t place = order.size();
    if (const auto known = std::ranges::find(order, component); known != order.end()) {
        place = static_cast<size_t>(known - order.begin());
        order.erase(known);
    }
    if (index && *index >= 0) { // it counts all, in the order in which they are stored
        std::ranges::stable_sort(order, {}, [](const Component* other) { return RoleOf(*other); });
        place = static_cast<size_t>(*index);
    }
    order.insert(order.begin() + static_cast<ptrdiff_t>(std::min(place, order.size())), component);
}

/// The children of a component as its ancestors have them, in their order.
Components AncestorOrder(const Component& parent)
{
    Components order;
    const auto take = [&](const dfm::Object& layer) {
        for (const auto& object : layer.children) {
            const auto child = std::ranges::find_if(parent.children, [&object](const auto& other) {
                return !object->name.empty() && EqualNoCase(other->name, object->name);
            });
            if (child == parent.children.end()) {
                Refuse(L"The order of the components in " + parent.name + L" is not clear.");
            }
            PutAt(order, child->get(), object->index);
        }
    };
    for (auto layer = parent.layers.rbegin(); layer != parent.layers.rend(); ++layer) {
        if (*layer != parent.own) {
            take(**layer);
        }
    }
    std::ranges::stable_sort(order, {}, [](const Component* component) { return RoleOf(*component); });
    return order;
}

} // namespace

std::string Reorder(const Model& model, const Component& parent, const Components& wanted)
{
    const std::string& text = model.document->file.text;
    Components before;
    std::ranges::transform(parent.children, std::back_inserter(before), [](const auto& child) { return child.get(); });
    if (wanted == before) {
        return text;
    }
    Splices splices;
    if (std::ranges::all_of(parent.children, [](const auto& child) { return Introduced(*child) && !child->own->index; })) {
        // The blocks change their places, and all between them stays.
        for (size_t i = 0; i < before.size(); ++i) {
            if (before[i] != wanted[i]) {
                const dfm::Span from = wanted[i]->own->span;
                const dfm::Span to   = before[i]->own->span;
                splices.Add(to.begin, to.end, text.substr(from.begin, from.end - from.begin));
            }
        }
        const std::string changed = splices.Apply(text);
        dfm::Parse(changed);
        return changed;
    }
    if (!model.missing.empty()) {
        Refuse(L"The form of " + model.missing + L" was not found, so that the order of its components is unknown.");
    }

    // As TWriter does it: a component that is not the next one of the ancestor gets its place, until the ancestor has no
    // more. An inherited one of which nothing is changed is only there for its place.
    Components order = wanted;
    std::ranges::stable_sort(order, {}, [](const Component* component) { return RoleOf(*component); });
    const Components ancestor = AncestorOrder(parent);
    std::vector<bool> numbers;
    size_t next = 0;
    for (const Component* component : order) {
        numbers.push_back(next < ancestor.size() && ancestor[next] != component);
        next += std::ranges::find(ancestor, component) != ancestor.end();
    }
    // That is not always enough to read the same order again. Then all get their places.
    Components read = ancestor;
    for (size_t i = 0; i < order.size(); ++i) {
        PutAt(read, order[i], numbers[i] ? std::optional(static_cast<int>(i)) : std::nullopt);
    }
    std::ranges::stable_sort(read, {}, [](const Component* component) { return RoleOf(*component); });
    if (read != order) {
        std::ranges::fill(numbers, true);
    }
    std::vector<std::string> objects;
    for (size_t i = 0; i < order.size(); ++i) {
        const Component* component = order[i];
        const bool numbered        = numbers[i];
        const std::string number   = numbered ? " [" + std::to_string(i) + "]" : "";
        const dfm::Object* own = component->own;
        const bool empty = !own || (own->kind == dfm::Object::Kind::Inherited && own->properties.empty() && own->children.empty());
        if (empty && !numbered) {
            continue;
        }
        if (empty) {
            objects.push_back("inherited " + ToUtf8(component->name) + ": " + ToUtf8(component->className) + number + "\nend");
            continue;
        }
        const std::string object = WithoutIndex(Reindent(std::string_view(text).substr(own->span.begin, own->span.end - own->span.begin),
                                                         IndentOf(text, own->span.begin), {}, LineEndOf(text)));
        const size_t end = std::min(object.find_first_of("\r\n"), object.size());
        objects.push_back(object.substr(0, end) + number + object.substr(end));
    }
    if (!parent.own) {
        InsertInherited(model, parent, objects, splices);
    } else {
        const std::string lineEnd = LineEndOf(text);
        const std::string indent  = IndentOf(text, parent.own->span.begin) + std::string(kStep);
        const size_t begin = parent.own->properties.empty() ? parent.own->headerEnd : parent.own->properties.back().value.span.end;
        const size_t end   = parent.own->children.empty() ? begin : parent.own->children.back()->span.end;
        std::string all;
        for (const std::string& object : objects) {
            all += lineEnd + indent + Reindent(object, {}, indent, lineEnd);
        }
        splices.Add(begin, end, all);
    }
    const std::string changed = splices.Apply(text);
    dfm::Parse(changed);
    return changed;
}

Changed Delete(const Model& model, const Components& components)
{
    const Components outermost = Outermost(model, components);
    std::set<std::wstring> names;
    Changed changed;
    for (const Component* component : outermost) {
        if (const std::wstring reason = WhyFixed(*component); !reason.empty()) {
            Refuse(reason);
        }
        const auto collect = [&](const Component& other, const auto& self) -> void {
            if (!other.name.empty()) {
                names.insert(other.name);
                changed.removed.push_back(ToUtf8(other.name));
            }
            if (!IsFrame(other)) { // what is in a frame belongs to the class of the frame
                for (const auto& child : other.children) {
                    self(*child, self);
                }
            }
        };
        collect(*component, collect);
    }
    // The VCL fails when it reads a ribbon that has lost the manager of its actions.
    ForEach(*model.root, [&](const Component& component) {
        const std::wstring manager = component.Is(L"TCustomRibbon") ? component.Name(L"ActionManager") : std::wstring();
        if (names.contains(manager) && !names.contains(component.name)) {
            Refuse(manager + L" has all that is on " + component.name + L". Delete the ribbon first, or both together.");
        }
    });
    Splices splices;
    Remove(model, outermost, splices);
    RemoveReferences(model, names, false, splices);
    changed.text = KeepFromActions(model, splices.Apply(model.document->file.text), names);
    dfm::Parse(changed.text);
    if (!outermost.empty()) {
        changed.selection.push_back(Model::PathOf(*outermost.front()->parent));
    }
    return changed;
}

std::wstring Copy(const Model& model, const Components& components)
{
    std::string text;
    for (const Component* component : Outermost(model, components)) {
        if (!component->parent) {
            Refuse(L"The form itself cannot be copied.");
        }
        for (const Component* at = component->parent; at; at = at->parent) {
            if (IsFrame(*at)) {
                Refuse(L"The frame " + at->name + L" can only be copied as a whole.");
            }
        }
        text += Whole(model, *component, "\r\n") + "\r\n";
    }
    return FromUtf8(text);
}

namespace {

constexpr std::string_view kAround = "object Clipboard: TClipboard\r\n";

std::string Wrapped(const std::wstring& text)
{
    return std::string(kAround) + ToUtf8(text) + "\r\nend\r\n";
}

} // namespace

bool CanPaste(const std::wstring& text)
{
    const size_t begin = text.find_first_not_of(L" \t\r\n");
    if (begin == std::wstring::npos || (text.compare(begin, 7, L"object ") != 0 && text.compare(begin, 7, L"inline ") != 0)) {
        return false;
    }
    try {
        return !dfm::Parse(Wrapped(text))->children.empty();
    } catch (const xml::Error&) {
        return false;
    }
}

Changed Paste(const Model& model, const std::wstring& clipboard, const Component& wanted, const std::optional<POINT>& at,
              const Taken& taken, const Known& known)
{
    if (!CanPaste(clipboard)) {
        Refuse(L"The clipboard has no components.");
    }
    const std::string text = Wrapped(clipboard);
    const std::unique_ptr<dfm::Object> root = dfm::Parse(text);
    const std::string lineEnd = LineEndOf(model.document->file.text);

    // The new names first, as others refer to them.
    Changed changed;
    std::map<std::wstring, std::wstring> names; // in lower case
    std::set<std::wstring> given;
    const auto lower = [](std::wstring name) {
        std::ranges::transform(name, name.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        return name;
    };
    const Taken used = [&](const std::wstring& name) { return taken(name) || given.contains(lower(name)); };
    const auto collect = [&](const dfm::Object& object, const auto& self) -> void {
        if (const vcl::Creation* creation = vcl::FindCreation(object.className)) {
            if (std::ranges::find(changed.units, creation->unit) == changed.units.end()) {
                changed.units.push_back(creation->unit);
            }
        } else if (!known(object.className)) {
            Refuse(L"The header of the form does not know the class " + object.className +
                   L". Add the #include for it first.");
        }
        if (!object.name.empty()) {
            const std::wstring name = used(object.name) ? NewName(object.className, used) : object.name;
            names[lower(object.name)] = name;
            given.insert(lower(name));
            changed.added.push_back({ToUtf8(object.className), ToUtf8(name)});
        }
        if (object.kind != dfm::Object::Kind::Inline) {
            for (const auto& child : object.children) {
                self(*child, self);
            }
        }
    };
    for (const auto& object : root->children) {
        collect(*object, collect);
    }

    std::set<std::wstring> present;
    ForEach(*model.root, [&](const Component& component) { present.insert(lower(component.name)); });
    Splices edits;
    const auto adapt = [&](const dfm::Object& object, bool inFrame, const auto& self) -> void {
        if (!inFrame && !object.name.empty()) {
            edits.Add(object.nameSpan.begin, object.nameSpan.end, ToUtf8(names.at(lower(object.name))));
        }
        ForEachProperty(ClassOf(model, object.className), object, [&](const vcl::Class* like, const dfm::Property& property,
                                                                      const dfm::Property* collection, const dfm::Item* item) {
            const dfm::Value& value = property.value;
            const vcl::Property* type = like ? vcl::FindPath(*like, property.name) : nullptr;
            if (edits.Removes(property.nameSpan.begin) || value.kind != Kind::Name) {
                return;
            }
            const auto remove = [&] {
                const dfm::Span lines = Lines(text, {property.nameSpan.begin, value.span.end});
                edits.Add(lines.begin, lines.end, {});
            };
            if (type && type->type->kind == TypeOf::Event) {
                if (!EqualNoCase(value.text, L"nil") && std::ranges::none_of(model.methods, [&value](const Method& method) {
                        return EqualNoCase(method.name, value.text);
                    })) { // C++Builder drops it, too
                    remove();
                }
                return;
            }
            if (!IsReference(like, property)) {
                return;
            }
            const std::wstring first = lower(FirstName(value.text));
            if (const auto renamed = names.find(first); renamed != names.end()) {
                edits.Add(value.span.begin, value.span.begin + ToUtf8(FirstName(value.text)).size(), ToUtf8(renamed->second));
            } else if (IsKnownReference(like, property) && value.text.find(L'.') == std::wstring::npos && !present.contains(first)) {
                if (IsCell(collection, property)) {
                    RemoveItem(text, *collection, *item, edits);
                } else {
                    remove();
                }
            }
        });
        for (const auto& child : object.children) {
            self(*child, inFrame || object.kind == dfm::Object::Kind::Inline, self);
        }
    };
    for (const auto& object : root->children) {
        adapt(*object, false, adapt);
    }
    const std::string adapted = edits.Apply(text);
    const std::unique_ptr<dfm::Object> pasted = dfm::Parse(adapted);

    struct Added {
        const Component* host;
        std::unique_ptr<Loose> loose;
        vcl::Role role;
        const vcl::Class* like;
        std::wstring name;
    };
    std::vector<Added> all;
    for (const auto& object : pasted->children) {
        const bool frame = object->kind == dfm::Object::Kind::Inline;
        const vcl::Class* like = frame ? vcl::FindClass(L"TFrame") : ClassOf(model, object->className);
        const bool control = like ? like->Is(L"TControl") : object->Find(L"Width") && object->Find(L"Height");
        const Component& host = HostFor(model, wanted, frame ? L"TFrame" : object->className, control);
        CheckRibbon(model, ClassOf(model, object->className));
        std::string single = Reindent(std::string_view(adapted).substr(object->span.begin, object->span.end - object->span.begin),
                                      IndentOf(adapted, object->span.begin), {}, lineEnd);
        single = WithoutIndex(std::move(single));
        all.push_back({&host, std::make_unique<Loose>(std::move(single), like), RoleOf(like, control), like,
                       object->name});
    }

    // To the point, or away from what is at the same place already.
    const auto number = [](const dfm::Owner& owner, const wchar_t* name) -> std::optional<long long> {
        const dfm::Property* property = owner.Find(name);
        return property && property->value.kind == Kind::Integer ? std::optional(property->value.number) : std::nullopt;
    };
    long long dx = 0;
    long long dy = 0;
    if (at) {
        std::optional<long long> left;
        std::optional<long long> top;
        for (const Added& added : all) {
            const auto x = number(added.loose->Object(), L"Left");
            const auto y = number(added.loose->Object(), L"Top");
            left = x ? std::min(left.value_or(*x), *x) : left;
            top  = y ? std::min(top.value_or(*y), *y) : top;
        }
        dx = at->x - left.value_or(0);
        dy = at->y - top.value_or(0);
    } else {
        const auto occupied = [&](const Added& added) {
            const auto x = number(added.loose->Object(), L"Left");
            const auto y = number(added.loose->Object(), L"Top");
            return x && y && std::ranges::any_of(added.host->children, [&](const auto& child) {
                       return child->Find(L"Left") && child->Integer(L"Left", 0) == *x + dx && child->Integer(L"Top", 0) == *y + dy;
                   });
        };
        while (std::ranges::any_of(all, occupied)) {
            dx += kAway;
            dy += kAway;
        }
    }

    std::map<const Component*, std::vector<Piece>> pieces;
    std::map<const Component*, std::vector<std::wstring>> cells;
    std::map<const Component*, long long> tabs;
    for (Added& added : all) {
        for (const auto& [name, by] : {std::pair{L"Left", dx}, {L"Top", dy}}) {
            if (const auto place = number(added.loose->Object(), name); place && by != 0) {
                added.loose->Set(name, *place + by);
            }
        }
        if (added.role == vcl::Role::Window && (HasTabOrder(added.like) || added.loose->Object().Find(L"TabOrder")) &&
            !(added.like && added.like->Is(L"TTabSheet"))) {
            const auto next = tabs.try_emplace(added.host, NextTabOrder(*added.host)).first;
            added.loose->Set(L"TabOrder", next->second++);
        }
        pieces[added.host].push_back({added.role, added.loose->Text()});
        if (added.role != vcl::Role::Component) {
            cells[added.host].push_back(added.name);
        }
        Path path = Model::PathOf(*added.host);
        path.push_back(added.name);
        changed.selection.push_back(std::move(path));
    }
    Splices splices;
    for (auto& [host, list] : pieces) {
        Insert(model, *host, std::move(list), {}, splices);
    }
    changed.text = splices.Apply(model.document->file.text);
    for (const auto& [host, list] : cells) {
        changed.text = AddCells(*host, list, std::move(changed.text));
    }
    dfm::Parse(changed.text);
    return changed;
}

Changed Move(const Model& model, const Components& components, const Component& wanted)
{
    Changed changed;
    Components moving;
    for (const Component* component : Outermost(model, components)) {
        if (const std::wstring reason = WhyFixed(*component); !reason.empty()) {
            Refuse(reason);
        }
        for (const Component* at = &wanted; at; at = at->parent) {
            if (at == component) {
                Refuse(component->name + L" cannot be moved into itself.");
            }
        }
        if (component->control && component->parent->Is(L"TCustomActionBar")) {
            Refuse(component->name + L" belongs to an item of " + component->parent->name + L" and stays there.");
        }
        const Component& host = HostFor(model, wanted, IsFrame(*component) ? L"TFrame" : component->className, component->control);
        if (!component->control && &host == model.root.get()) {
            continue; // it has no other parent
        }
        if (&host != component->parent) {
            moving.push_back(component);
        }
    }
    if (moving.empty()) {
        changed.text = model.document->file.text;
        return changed;
    }
    const std::string& text = model.document->file.text;
    const std::string lineEnd = LineEndOf(text);
    const std::set<const Component*> leaving(moving.begin(), moving.end());
    Splices splices;
    Remove(model, moving, splices);
    std::set<std::wstring> names;
    std::ranges::transform(moving, std::inserter(names, names.end()), &Component::name);
    RemoveReferences(model, names, true, splices);

    std::map<const Component*, std::vector<Piece>> pieces;
    std::map<const Component*, std::vector<std::wstring>> cells;
    std::map<const Component*, long long> tabs;
    for (const Component* component : moving) {
        const Component& host = HostFor(model, wanted, IsFrame(*component) ? L"TFrame" : component->className, component->control);
        // Its own cells go along as they are.
        const dfm::Span span = component->own->span;
        Loose loose(WithoutIndex(Reindent(std::string_view(text).substr(span.begin, span.end - span.begin),
                                          IndentOf(text, span.begin), {}, lineEnd)),
                    component->like);
        if (loose.Object().Find(L"TabOrder")) {
            const auto next = tabs.try_emplace(&host, NextTabOrder(host, leaving)).first;
            loose.Set(L"TabOrder", next->second++);
        }
        pieces[&host].push_back({RoleOf(*component), loose.Text()});
        if (component->control) {
            cells[&host].push_back(component->name);
        }
        Path path = Model::PathOf(host);
        path.push_back(component->name);
        changed.selection.push_back(std::move(path));
    }
    for (auto& [host, list] : pieces) {
        Insert(model, *host, std::move(list), leaving, splices);
    }
    changed.text = splices.Apply(text);
    for (const auto& [host, list] : cells) {
        changed.text = AddCells(*host, list, std::move(changed.text));
    }
    dfm::Parse(changed.text);
    return changed;
}

std::wstring WhyNotRenamed(const Component& component)
{
    return component.parent ? WhyFixed(component) : std::wstring();
}

std::wstring ClassOfForm(const std::wstring& name)
{
    return L"T" + name;
}

Changed Rename(const Model& model, const Component& component, const std::wstring& name)
{
    if (const std::wstring reason = WhyNotRenamed(component); !reason.empty()) {
        Refuse(reason);
    }
    const std::string& text = model.document->file.text;
    Splices splices;
    if (!component.parent) {
        splices.Add(component.own->classSpan.begin, component.own->classSpan.end, ToUtf8(ClassOfForm(name)));
    }
    splices.Add(component.own->nameSpan.begin, component.own->nameSpan.end, ToUtf8(name));
    ForEachOwnProperty(model, [&](const vcl::Class* like, const dfm::Property& property, const dfm::Property*, const dfm::Item*) {
        if (RefersTo(like, property, component.name)) {
            const size_t begin = property.value.span.begin;
            splices.Add(begin, begin + ToUtf8(FirstName(property.value.text)).size(), ToUtf8(name));
        }
    });
    if (component.control) { // as TControl.SetName does
        for (const wchar_t* caption : {L"Caption", L"Text"}) {
            const dfm::Property* property = component.own->Find(caption);
            if (property && property->value.kind == Kind::String && property->value.text == component.name) {
                splices.Add(property->value.span.begin, property->value.span.end,
                            dfm::FormatString(name, IndentOf(text, property->nameSpan.begin), LineEndOf(text)));
            }
        }
    }
    Changed changed;
    changed.text = splices.Apply(text);
    dfm::Parse(changed.text);
    Path path = Model::PathOf(component);
    if (!path.empty()) { // that of the form is
        path.back() = name;
    }
    changed.selection.push_back(std::move(path));
    return changed;
}

Changed RenameMethod(const Model& model, const std::wstring& method, const std::wstring& name)
{
    Splices splices;
    ForEachOwnProperty(model, [&](const vcl::Class* like, const dfm::Property& property, const dfm::Property*, const dfm::Item*) {
        if (property.value.kind != Kind::Name || !EqualNoCase(property.value.text, method)) {
            return;
        }
        const vcl::Property* type = like ? vcl::FindPath(*like, property.name) : nullptr;
        const size_t last = property.name.rfind(L'.') + 1; // npos + 1 is 0
        if (type ? type->type->kind == TypeOf::Event : property.name.compare(last, 2, L"On") == 0) {
            splices.Add(property.value.span.begin, property.value.span.end, ToUtf8(name));
        }
    });
    Changed changed;
    changed.text = splices.Apply(model.document->file.text);
    dfm::Parse(changed.text);
    return changed;
}

} // namespace form
