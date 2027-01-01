#include "FormProperties.h"

#include <algorithm>
#include <cwctype>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <utility>

#include "FormEdit.h"
#include "FormLayout.h"
#include "FormPainter.h"
#include "Project.h"
#include "TextFile.h"

namespace form {
namespace {

using Kind   = dfm::Value::Kind;
using TypeOf = vcl::Type::Kind;

[[noreturn]] void Refuse(const std::wstring& reason)
{
    throw xml::Error(reason);
}

std::wstring Trim(const std::wstring& text)
{
    const size_t begin = text.find_first_not_of(L" \t\r\n");
    return begin == std::wstring::npos ? L"" : text.substr(begin, text.find_last_not_of(L" \t\r\n") - begin + 1);
}

bool Less(const std::wstring& a, const std::wstring& b)
{
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
}

bool StartsWith(std::wstring_view text, std::wstring_view start)
{
    return text.size() >= start.size() && EqualNoCase(text.substr(0, start.size()), start);
}

/// What C++Builder stores for itself. The Object Inspector does not show it, either.
bool Hidden(const std::wstring& name, bool control)
{
    return EqualNoCase(name, L"DesignSize") || EqualNoCase(name, L"TextHeight") || StartsWith(name, L"Explicit") ||
           (!control && (EqualNoCase(name, L"Left") || EqualNoCase(name, L"Top")));
}

std::wstring Show(const dfm::Value& value)
{
    switch (value.kind) {
    case Kind::Set: {
        std::wstring text;
        for (const dfm::Value& element : value.values) {
            text += (text.empty() ? L"" : L", ") + element.text;
        }
        return L"[" + text + L"]";
    }
    case Kind::List:
        return std::format(L"({} value{})", value.values.size(), value.values.size() == 1 ? L"" : L"s");
    case Kind::Collection:
        return std::format(L"({} item{})", value.items.size(), value.items.size() == 1 ? L"" : L"s");
    case Kind::Binary:
        return std::format(L"(Binary, {} bytes)", value.binary.size());
    case Kind::Float: { // without the zeros behind it
        std::wstring text = value.text;
        if (text.find(L'.') != std::wstring::npos && text.find_first_of(L"eE") == std::wstring::npos) {
            text.erase(text.find_last_not_of(L'0') + 1);
            if (text.ends_with(L'.')) {
                text.pop_back();
            }
        }
        return text;
    }
    default:
        return value.text;
    }
}

bool IsControlText(const std::wstring& text)
{
    return std::ranges::any_of(text, [](wchar_t c) { return c < L' '; });
}

/// The names in C++ of what the events of the VCL pass on.
std::wstring NormalType(std::wstring type)
{
    std::erase_if(type, [](wchar_t c) { return c == L'*' || c == L'&' || c == L' '; });
    if (const size_t scope = type.rfind(L':'); scope != std::wstring::npos) {
        type.erase(0, scope + 1);
    }
    std::ranges::transform(type, type.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    for (const auto& [from, to] : {std::pair{L"boolean", L"bool"}, {L"integer", L"int"}, {L"longint", L"int"},
                                   {L"string", L"unicodestring"}, {L"char", L"wchar_t"}, {L"widechar", L"wchar_t"},
                                   {L"system::widechar", L"wchar_t"}, {L"cardinal", L"unsigned"}, {L"longword", L"unsigned"},
                                   {L"unsignedint", L"unsigned"}}) {
        if (type == from) {
            return to;
        }
    }
    return type;
}

/// Whether a method can handle an event. Types whose names differ between Delphi and C++ may slip
/// through, but not another number of parameters.
bool Fits(const Method& method, const vcl::Type* event)
{
    if (!event || event->kind != TypeOf::Event) {
        return true;
    }
    if (method.parameters.size() != event->names.size()) {
        return false;
    }
    for (size_t i = 0; i < method.parameters.size(); ++i) {
        const std::wstring a = NormalType(method.parameters[i]);
        const std::wstring b = NormalType(event->names[i]);
        const auto isClass = [](const std::wstring& type) { return type.starts_with(L't'); };
        if (a != b && isClass(a) && isClass(b)) {
            return false;
        }
    }
    return true;
}

/// The components that a property such as DataSource can refer to, by name.
std::vector<std::wstring> Candidates(const Model& model, const Component& self, const vcl::Class& type)
{
    std::vector<std::wstring> names;
    ForEach(*model.root, [&](const Component& other) {
        if (&other != &self && !other.name.empty() && other.Is(type.name)) {
            names.push_back(other.name);
        }
    });
    std::ranges::sort(names, Less);
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

/// The type of a property that the VCL does not know, by what the form has.
Row::Editor EditorFor(const dfm::Value& value)
{
    switch (value.kind) {
    case Kind::Integer:
    case Kind::Float:
    case Kind::Set:
        return Row::Editor::Text;
    case Kind::String:
        return IsControlText(value.text) ? Row::Editor::Strings : Row::Editor::Text;
    case Kind::Name:
        return EqualNoCase(value.text, L"True") || EqualNoCase(value.text, L"False") ? Row::Editor::Check
                                                                                     : Row::Editor::Text;
    default:
        return Row::Editor::None;
    }
}

template <typename Names>
std::vector<std::wstring> NamesOf(const Names& names)
{
    std::vector<std::wstring> result;
    std::ranges::transform(names, std::back_inserter(result), [](const auto& entry) { return entry.first; });
    return result;
}

const std::vector<std::wstring>& ModalResults()
{
    static const std::vector<std::wstring> names{L"mrNone", L"mrOk", L"mrCancel", L"mrAbort", L"mrRetry", L"mrIgnore",
                                                 L"mrYes", L"mrNo", L"mrClose", L"mrHelp", L"mrTryAgain", L"mrContinue",
                                                 L"mrAll", L"mrNoToAll", L"mrYesToAll"};
    return names;
}

const std::wstring* FindName(const std::vector<std::wstring>& names, const std::wstring& wanted)
{
    const auto it = std::ranges::find_if(names, [&wanted](const std::wstring& name) { return EqualNoCase(name, wanted); });
    return it != names.end() ? &*it : nullptr;
}

/// Properties that a control takes from its parent as long as "Parent" with their name is True.
constexpr const wchar_t* kFromParent[]{L"BiDiMode", L"Color", L"Ctl3D", L"DoubleBuffered", L"ShowHint"};

bool IsFromParent(std::wstring_view name)
{
    return std::ranges::any_of(kFromParent, [name](const wchar_t* entry) { return EqualNoCase(entry, name); });
}

/// What a property without a default has if the form does not set it.
std::wstring Unset(const Component* component, const std::wstring& name)
{
    const std::wstring link = L"Parent" + name;
    while (component && IsFromParent(name)) {
        if (const dfm::Property* stored = component->Find(name)) {
            return Show(stored->value);
        }
        const dfm::Property* linked = component->Find(link);
        const vcl::Property* known  = component->type ? component->type->Find(link) : nullptr;
        if (linked ? !EqualNoCase(linked->value.text, L"True") : !known || known->standard != 1) {
            break;
        }
        component = component->parent;
    }
    if (EqualNoCase(name, L"BiDiMode")) {
        return L"bdLeftToRight";
    }
    return EqualNoCase(name, L"Ctl3D") || EqualNoCase(name, L"Enabled") || EqualNoCase(name, L"Visible") ? L"True" : L"False";
}

class Builder {
public:
    Builder(const Model& model, const Target& target, bool events, const std::set<std::wstring>& expanded)
        : model_(model), target_(target), events_(events), expanded_(expanded)
    {
    }

    std::vector<Row> Build()
    {
        if (target_.type) {
            Add(*target_.type, L"", 0);
        }
        AddOthers();
        if (!events_ && !target_.shown) {
            Row name;
            name.name     = L"Name";
            name.path     = L"Name";
            name.value    = target_.component->name;
            name.readOnly = true;
            name.own      = true;
            std::erase_if(rows_, [](const Row& row) { return row.level == 0 && EqualNoCase(row.name, L"Name"); });
            rows_.push_back(std::move(name));
        }
        // By name, each with what is below it.
        std::vector<std::vector<Row>> groups;
        for (Row& row : rows_) {
            if (row.level == 0 || groups.empty()) {
                groups.emplace_back();
            }
            groups.back().push_back(std::move(row));
        }
        std::ranges::stable_sort(groups, [](const auto& a, const auto& b) { return Less(a.front().name, b.front().name); });
        std::vector<Row> sorted;
        for (std::vector<Row>& group : groups) {
            std::ranges::move(group, std::back_inserter(sorted));
        }
        return sorted;
    }

private:
    void SetState(Row& row) const
    {
        const bool hasOwn = target_.own && target_.own->Find(row.path);
        row.own       = hasOwn;
        row.inherited = !hasOwn && target_.Find(row.path);
    }

    /// Whether anything below the path is set, such as "Font.Color".
    void SetStateBelow(Row& row) const
    {
        const auto below = [&row](const dfm::Owner& owner) {
            return std::ranges::any_of(owner.properties, [&row](const dfm::Property& property) {
                return EqualNoCase(property.name, row.path) || StartsWith(property.name, row.path + L".");
            });
        };
        row.own = target_.own && below(*target_.own);
        if (!row.own && !target_.shown) {
            row.inherited = std::ranges::any_of(target_.component->layers,
                                                [&below](const dfm::Object* layer) { return below(*layer); });
        }
    }

    void Add(const vcl::Class& type, const std::wstring& prefix, int level)
    {
        std::vector<const vcl::Property*> properties;
        for (const vcl::Property& property : type.properties) {
            const bool event = property.type->kind == TypeOf::Event;
            if (event == events_ && !(level == 0 && Hidden(property.name, target_.shown || target_.component->control))) {
                properties.push_back(&property);
            }
        }
        std::ranges::sort(properties, [](const vcl::Property* a, const vcl::Property* b) { return Less(a->name, b->name); });
        for (const vcl::Property* property : properties) {
            AddRow(*property, prefix, level);
        }
    }

    void AddRow(const vcl::Property& property, const std::wstring& prefix, int level)
    {
        Row row;
        row.name     = property.name;
        row.path     = prefix + property.name;
        row.level    = level;
        row.type     = property.type;
        row.readOnly = property.readOnly && property.type->kind != TypeOf::Class;
        SetState(row);
        const dfm::Property* stored = target_.Find(row.path);
        const vcl::Type& type = *property.type;
        if (stored && stored->value.kind == Kind::Name && type.kind == TypeOf::Enumeration &&
            !FindName(type.names, stored->value.text)) { // a derived class has another type for it
            row.type   = nullptr;
            row.value  = stored->value.text;
            row.editor = Row::Editor::Text;
            Finish(std::move(row));
            return;
        }
        if (stored) {
            row.value = Show(stored->value);
        } else if (property.standard) {
            row.value = type.kind == TypeOf::String || type.kind == TypeOf::Char ? L"" : vcl::ToText(type, *property.standard);
        }
        switch (type.kind) {
        case TypeOf::Class:
            AddClassRow(std::move(row), type);
            return;
        case TypeOf::Enumeration:
            if (type.names.size() == 2 && EqualNoCase(type.names[0], L"False")) {
                row.editor = Row::Editor::Check;
                if (row.value.empty()) {
                    row.value = level == 0 && !target_.shown ? Unset(target_.component, row.name) : L"False";
                }
                row.checked = EqualNoCase(row.value, L"True");
            } else {
                row.editor  = Row::Editor::List;
                row.choices = type.names;
                if (row.value.empty() && level == 0 && !target_.shown && EqualNoCase(row.name, L"BiDiMode")) {
                    row.value = Unset(target_.component, row.name);
                }
            }
            break;
        case TypeOf::Set:
            AddSetRow(std::move(row), type);
            return;
        case TypeOf::Integer:
            row.editor = Row::Editor::Text;
            if (type.name == L"TColor") {
                row.editor  = Row::Editor::List;
                row.choices = NamesOf(vcl::ColorNames());
            } else if (type.name == L"TCursor") {
                row.editor  = Row::Editor::List;
                row.choices = NamesOf(vcl::CursorNames());
            } else if (type.name == L"TFontCharset") {
                row.editor  = Row::Editor::List;
                row.choices = NamesOf(vcl::CharsetNames());
            } else if (type.name == L"TModalResult") {
                row.editor  = Row::Editor::List;
                row.choices = ModalResults();
                wchar_t* end = nullptr;
                const long number = std::wcstol(row.value.c_str(), &end, 10);
                if (!row.value.empty() && !*end && number >= 0 && number < std::ssize(row.choices)) {
                    row.value = row.choices[static_cast<size_t>(number)];
                }
            }
            if (!stored && prefix == L"Font." && target_.component && !target_.shown) {
                ShowFont(row);
            }
            if (type.name == L"TColor") {
                row.color = vcl::ParseColor(row.value);
            }
            break;
        case TypeOf::String:
        case TypeOf::Char:
            row.editor = stored && IsControlText(stored->value.text) ? Row::Editor::Strings : Row::Editor::Text;
            if (!stored && prefix == L"Font." && !target_.shown) {
                ShowFont(row);
            }
            break;
        case TypeOf::Event:
            row.editor = Row::Editor::List;
            for (const Method& method : model_.methods) {
                if (Fits(method, &type)) {
                    row.choices.push_back(method.name);
                }
            }
            break;
        case TypeOf::Float:
        case TypeOf::Variant:
            row.editor = Row::Editor::Text;
            break;
        default:
            row.editor = stored ? EditorFor(stored->value) : Row::Editor::None;
            break;
        }
        Finish(std::move(row));
    }

    /// The font that the component really has, if its own one is that of the parent.
    void ShowFont(Row& row) const
    {
        if (!target_.component->control) {
            return;
        }
        const Font font = FontOf(*target_.component);
        if (row.name == L"Name") {
            row.value = font.name;
        } else if (row.name == L"Height") {
            row.value = std::to_wstring(font.height);
        } else if (row.name == L"Color") {
            row.value = font.color;
        }
    }

    void AddClassRow(Row row, const vcl::Type& type)
    {
        const vcl::Class* inner = type.type;
        if (!inner) {
            Finish(std::move(row));
            return;
        }
        if (inner->Is(L"TComponent")) { // another component, not a part of this one
            row.editor  = Row::Editor::List;
            row.choices = Candidates(model_, *target_.component, *inner);
            Finish(std::move(row));
            return;
        }
        if (inner->Is(L"TStrings")) {
            row.path += L".Strings";
            SetState(row);
            row.value  = L"(TStrings)";
            row.editor = Row::Editor::Strings;
            Finish(std::move(row));
            return;
        }
        SetStateBelow(row);
        if (row.value.empty()) {
            row.value = L"(" + type.name + L")";
        }
        const bool collection = inner->Is(L"TCollection"); // its items are in the structure
        row.expandable = !collection && std::ranges::any_of(inner->properties, [](const vcl::Property& property) {
            return property.type->kind != TypeOf::Event;
        });
        row.expanded = row.expandable && expanded_.contains(row.path);
        const std::wstring prefix = row.path + L".";
        const int level = row.level + 1;
        const bool open = row.expanded && level < 6;
        Finish(std::move(row));
        if (open) {
            Add(*inner, prefix, level);
        }
    }

    void AddSetRow(Row row, const vcl::Type& type)
    {
        row.editor     = Row::Editor::Text;
        row.expandable = type.element && !type.element->names.empty();
        row.expanded   = row.expandable && expanded_.contains(row.path);
        const Row set  = row;
        Finish(std::move(row));
        if (!set.expanded) {
            return;
        }
        for (const std::wstring& name : type.element->names) {
            Row element = set;
            element.name       = name;
            element.element    = name;
            element.level      = set.level + 1;
            element.expandable = false;
            element.expanded   = false;
            element.editor     = Row::Editor::Check;
            element.checked    = ContainsElement(set.value, name);
            element.value      = element.checked ? L"True" : L"False";
            Finish(std::move(element));
        }
    }

    static bool ContainsElement(const std::wstring& set, const std::wstring& name)
    {
        for (size_t at = 1; at < set.size();) {
            const size_t end = std::min(set.find_first_of(L",]", at), set.size());
            if (EqualNoCase(Trim(set.substr(at, end - at)), name)) {
                return true;
            }
            at = end + 1;
        }
        return false;
    }

    void Finish(Row row) { rows_.push_back(std::move(row)); }

    /// What the form sets although the VCL does not know it, such as the properties of a derived class.
    void AddOthers()
    {
        std::vector<const dfm::Property*> stored;
        const auto collect = [&stored](const dfm::Owner& owner) {
            for (const dfm::Property& property : owner.properties) {
                if (std::ranges::none_of(stored, [&](const auto* p) { return EqualNoCase(p->name, property.name); })) {
                    stored.push_back(&property);
                }
            }
        };
        if (target_.shown) {
            collect(*target_.shown);
        } else {
            for (const dfm::Object* layer : target_.component->layers) {
                collect(*layer);
            }
        }
        for (const dfm::Property* property : stored) {
            const std::wstring first = property->name.substr(0, property->name.find(L'.'));
            if ((target_.type && target_.type->Find(first)) ||
                (!target_.shown && Hidden(property->name, target_.component->control))) {
                continue;
            }
            const vcl::Property* known = target_.like ? vcl::FindPath(*target_.like, property->name) : nullptr;
            const std::wstring last = property->name.substr(property->name.rfind(L'.') + 1);
            const bool event = known ? known->type->kind == TypeOf::Event
                                     : property->value.kind == Kind::Name && last.size() > 2 && last.starts_with(L"On") &&
                                           std::iswupper(last[2]);
            if (event != events_) {
                continue;
            }
            if (known && known->type->kind != TypeOf::Class && known->type->kind != TypeOf::Set) {
                const size_t dot = property->name.rfind(L'.');
                AddRow(*known, dot == std::wstring::npos ? L"" : property->name.substr(0, dot + 1), 0);
                rows_.back().name = property->name;
                continue;
            }
            Row row;
            row.name    = property->name;
            row.path    = property->name;
            row.value   = Show(property->value);
            row.editor  = event ? Row::Editor::List : EditorFor(property->value);
            row.checked = EqualNoCase(row.value, L"True");
            if (event) {
                std::ranges::transform(model_.methods, std::back_inserter(row.choices), &Method::name);
            }
            if (property->value.kind == Kind::Name && row.value.starts_with(L"cl")) {
                row.color = vcl::ParseColor(row.value);
                if (row.color) {
                    row.editor  = Row::Editor::List;
                    row.choices = NamesOf(vcl::ColorNames());
                }
            }
            if (property->value.kind == Kind::List && std::ranges::all_of(property->value.values, [](const dfm::Value& v) {
                    return v.kind == Kind::String;
                })) {
                row.editor = Row::Editor::Strings;
            }
            SetState(row);
            Finish(std::move(row));
        }
    }

    const Model& model_;
    const Target& target_;
    const bool events_;
    const std::set<std::wstring>& expanded_;
    std::vector<Row> rows_;
};

// --- Values ---

std::optional<long long> ParseInteger(std::wstring text)
{
    text = Trim(text);
    const bool hex = text.starts_with(L"$") || StartsWith(text, L"0x");
    if (hex) {
        text.erase(0, text.front() == L'$' ? 1 : 2);
    }
    wchar_t* end = nullptr;
    errno = 0;
    const long long value = std::wcstoll(text.c_str(), &end, hex ? 16 : 10);
    if (text.empty() || *end || errno != 0) {
        return std::nullopt;
    }
    return value;
}

/// As C++Builder writes it: with 18 decimals, but not more digits than the number has.
std::string FloatText(const std::wstring& text)
{
    std::wstring number = Trim(text);
    std::ranges::replace(number, L',', L'.');
    wchar_t* end = nullptr;
    const double value = std::wcstod(number.c_str(), &end);
    if (number.empty() || *end || !std::iswdigit(number.back())) {
        Refuse(L"\"" + text + L"\" is no number.");
    }
    std::string result = std::format("{}", value); // the shortest one that gives the same value
    if (result.find('e') != std::string::npos) {
        return std::format("{:.15E}", value);
    }
    const size_t point = result.find('.');
    const size_t decimals = point == std::string::npos ? 0 : result.size() - point - 1;
    return result + (point == std::string::npos ? "." : "") + std::string(18 - std::min<size_t>(decimals, 18), '0');
}

std::string SetText(const std::wstring& text, const vcl::Type* type)
{
    std::wstring inner = Trim(text);
    if (inner.starts_with(L"[")) {
        inner.erase(0, 1);
    }
    if (inner.ends_with(L"]")) {
        inner.pop_back();
    }
    std::vector<std::wstring> elements;
    for (size_t at = 0; at < inner.size();) {
        const size_t end = std::min(inner.find(L',', at), inner.size());
        const std::wstring name = Trim(inner.substr(at, end - at));
        at = end + 1;
        if (name.empty()) {
            continue;
        }
        const std::vector<std::wstring>* names = type && type->element ? &type->element->names : nullptr;
        const std::wstring* known = names ? FindName(*names, name) : &name;
        if (!known || !(std::iswalpha(known->front()) || known->front() == L'_')) {
            Refuse(L"\"" + name + L"\" is no element of this set.");
        }
        if (!FindName(elements, *known)) {
            elements.push_back(*known);
        }
    }
    if (type && type->element) { // in the order of the type
        std::vector<std::wstring> sorted;
        std::ranges::copy_if(type->element->names, std::back_inserter(sorted),
                             [&elements](const std::wstring& name) { return FindName(elements, name); });
        elements = std::move(sorted);
    }
    std::wstring result;
    for (const std::wstring& name : elements) {
        result += (result.empty() ? L"" : L", ") + name;
    }
    return "[" + ToUtf8(result) + "]";
}

bool IsQualifiedName(const std::wstring& text)
{
    return !text.empty() && (std::iswalpha(text.front()) || text.front() == L'_') && !text.ends_with(L'.') &&
           text.find(L"..") == std::wstring::npos &&
           std::ranges::all_of(text, [](wchar_t c) { return std::iswalnum(c) || c == L'_' || c == L'.'; });
}

/// The text for the file, or nothing if the value is empty and the property thus not stored.
std::optional<dfm::MakeValue> ToValue(const Model& model, const Target& target, const Row& row, const std::wstring& entered)
{
    const std::wstring value = Trim(entered);
    const dfm::Property* stored = target.Find(row.path);
    const TypeOf kind = row.type ? row.type->kind : TypeOf::Other;
    if (row.type && kind == TypeOf::Class && row.type->type && row.type->type->Is(L"TComponent")) {
        if (value.empty()) {
            return std::nullopt;
        }
        if (value.find(L'.') == std::wstring::npos) {
            const std::wstring* known = FindName(row.choices, value);
            if (!known) {
                Refuse(L"The form has no " + row.type->name + L" named \"" + value + L"\".");
            }
            return dfm::Text(ToUtf8(*known));
        }
        if (!IsQualifiedName(value)) {
            Refuse(L"\"" + value + L"\" is no name of a component.");
        }
        return dfm::Text(ToUtf8(value));
    }
    if (kind == TypeOf::Event || (!row.type && row.editor == Row::Editor::List && !row.color)) {
        if (value.empty()) {
            return std::nullopt;
        }
        const auto method = std::ranges::find_if(model.methods, [&value](const Method& m) { return EqualNoCase(m.name, value); });
        if (method == model.methods.end()) {
            Refuse(L"The class of the form has no method \"" + value + L"\" for events.");
        }
        if (!Fits(*method, row.type)) {
            Refuse(L"The parameters of \"" + method->name + L"\" do not fit this event.");
        }
        return dfm::Text(ToUtf8(method->name));
    }
    switch (kind) {
    case TypeOf::Enumeration: {
        const std::wstring* known = FindName(row.type->names, value);
        if (!known) {
            Refuse(L"\"" + value + L"\" is no value of " + row.type->name + L".");
        }
        return dfm::Text(ToUtf8(*known));
    }
    case TypeOf::Set:
        return dfm::Text(SetText(value, row.type));
    case TypeOf::Integer: {
        if (const std::wstring* known = FindName(row.choices, value)) {
            if (row.type->name == L"TModalResult") { // stored as a number
                return dfm::Text(std::to_string(known - row.choices.data()));
            }
            return dfm::Text(ToUtf8(*known));
        }
        const std::optional<long long> number = ParseInteger(value);
        if (!number) {
            Refuse(L"\"" + value + L"\" is no value of " + row.type->name + L".");
        }
        const bool unsignedColor = row.type->name == L"TColor" && *number >= 0 && *number <= 0xFFFFFFFFLL;
        if (!unsignedColor && (*number < row.type->minimum || *number > row.type->maximum)) {
            Refuse(std::format(L"The value has to be between {} and {}.", row.type->minimum, row.type->maximum));
        }
        const long long final = unsignedColor ? static_cast<int>(static_cast<unsigned>(*number)) : *number;
        std::wstring text = vcl::ToText(*row.type, final);
        return dfm::Text(text.starts_with(L"$") ? std::to_string(final) : ToUtf8(text));
    }
    case TypeOf::Float:
        return dfm::Text(FloatText(value));
    case TypeOf::Char:
        if (entered.empty()) {
            return std::nullopt;
        }
        if (entered.size() > 1) {
            Refuse(L"This is a single character.");
        }
        return dfm::Quoted(entered);
    case TypeOf::String:
        return entered.empty() ? std::optional<dfm::MakeValue>() : dfm::Quoted(entered);
    default:
        break;
    }
    // Not known to the VCL: the kind of value stays.
    if (!stored) {
        if (kind == TypeOf::Variant) {
            const std::optional<long long> number = ParseInteger(value);
            return value.empty() ? std::optional<dfm::MakeValue>()
                                 : number ? dfm::Text(std::to_string(*number)) : dfm::Quoted(entered);
        }
        Refuse(L"The type of this property is unknown.");
    }
    switch (stored->value.kind) {
    case Kind::Integer: {
        const std::optional<long long> number = ParseInteger(value);
        if (!number) {
            Refuse(L"\"" + value + L"\" is no number.");
        }
        return dfm::Text(std::to_string(*number));
    }
    case Kind::Float:
        return dfm::Text(FloatText(value));
    case Kind::String:
        return dfm::Quoted(entered);
    case Kind::Set:
        return dfm::Text(SetText(value, nullptr));
    case Kind::Name:
        if (!IsQualifiedName(value)) {
            Refuse(L"\"" + value + L"\" is no name.");
        }
        return dfm::Text(ToUtf8(value));
    default:
        Refuse(L"This value cannot be changed here.");
    }
}

/// Whether C++Builder would not store the value, as the component has it anyway.
bool IsStandard(const Target& target, const Row& row, const std::string& text)
{
    if (!target.type || target.Inherited(row.path)) {
        return false;
    }
    const vcl::Property* property = vcl::FindPath(*target.type, row.path);
    return property && property->standard && ToUtf8(vcl::ToText(*property->type, *property->standard)) == text;
}

} // namespace

const dfm::Property* Target::Find(std::wstring_view property) const
{
    return shown ? shown->Find(property) : component ? component->Find(property) : nullptr;
}

const dfm::Property* Target::Inherited(std::wstring_view property) const
{
    return shown || !component ? nullptr : component->Inherited(property);
}

namespace {

/// The style is that of a new item if there is none.
const vcl::Class* ActionItemClass(const vcl::Class& type, const std::wstring& style)
{
    const vcl::Class* special = vcl::FindClass(L"TActionClientItem:" + (style.empty() ? L"csButton" : style));
    return special ? special : &type;
}

/// Another style has other command properties, and C++Builder does not read a form with one that it does not know.
void DropCommandProperties(const Target& target, const Row& row, const std::wstring& style, std::vector<Assignment>& result)
{
    if (!target.own || !target.type || !target.type->Is(L"TActionClientItem") || !EqualNoCase(row.path, L"CommandStyle")) {
        return;
    }
    const vcl::Class& next = *ActionItemClass(*target.type, style);
    for (const dfm::Property& property : target.own->properties) {
        if (StartsWith(property.name, L"CommandProperties.") && !vcl::FindPath(next, property.name)) {
            result.push_back({property.name, std::nullopt});
        }
    }
}

} // namespace

const vcl::Class* ItemClass(const vcl::Class* owner, std::wstring_view collection, const dfm::Owner& item)
{
    const vcl::Property* property = owner ? vcl::FindPath(*owner, collection) : nullptr;
    const vcl::Class* type = property && property->type->type ? property->type->type->item : nullptr;
    if (type && type->Is(L"TActionClientItem")) {
        const dfm::Property* style = item.Find(L"CommandStyle");
        return ActionItemClass(*type, style ? style->value.text : std::wstring());
    }
    return type;
}

Target Resolve(const Model& model, const Selection& selection)
{
    Target target;
    target.component = model.FindPath(selection.path);
    if (!target.component) {
        return target;
    }
    target.own       = target.component->own;
    target.type      = target.component->type;
    target.like      = target.component->like;
    target.className = target.component->className;
    for (const auto& [collection, index] : selection.items) {
        const dfm::Property* own   = target.own ? target.own->Find(collection) : nullptr;
        const dfm::Property* shown = own ? own : target.Find(collection);
        if (!shown || index >= shown->value.items.size()) {
            return {};
        }
        target.type  = ItemClass(target.type, collection, shown->value.items[index]);
        target.like  = target.type ? target.type : ItemClass(target.like, collection, shown->value.items[index]);
        target.shown = &shown->value.items[index];
        target.own   = own ? target.shown : nullptr;
        target.className = target.like ? target.like->name.substr(0, target.like->name.find(L':')) : L"";
    }
    return target;
}

std::vector<Row> Rows(const Model& model, const Target& target, bool events, const std::set<std::wstring>& expanded)
{
    return target.component ? Builder(model, target, events, expanded).Build() : std::vector<Row>();
}

const Row* FindRow(const std::vector<Row>& rows, const Row& like)
{
    const auto it = std::ranges::find_if(rows, [&like](const Row& row) {
        return EqualNoCase(row.path, like.path) && row.element == like.element && row.level == like.level;
    });
    return it != rows.end() ? &*it : nullptr;
}

std::vector<Row> CommonRows(const Model& model, const Components& components, bool events, const std::set<std::wstring>& expanded)
{
    std::vector<Row> common;
    for (size_t i = 0; i < components.size(); ++i) {
        const std::vector<Row> rows = Rows(model, Resolve(model, {Model::PathOf(*components[i]), {}}), events, expanded);
        if (i == 0) {
            common = rows;
            std::erase_if(common, [](const Row& row) { return row.path == L"Name"; });
            continue;
        }
        std::erase_if(common, [&rows](Row& row) {
            const Row* other = FindRow(rows, row);
            if (!other || other->editor != row.editor || other->expandable != row.expandable ||
                (row.type && other->type ? row.type->name != other->type->name : row.type != other->type)) {
                return true;
            }
            if (other->value != row.value) {
                row.value.clear();
                row.color.reset();
                row.checked = false;
            }
            row.own       = row.own || other->own;
            row.inherited = !row.own && (row.inherited || other->inherited);
            row.readOnly  = row.readOnly || other->readOnly;
            std::erase_if(row.choices, [other](const std::wstring& choice) { return !FindName(other->choices, choice); });
            return false;
        });
    }
    return common;
}

std::vector<Row> Filtered(std::vector<Row> rows, const std::wstring& text)
{
    if (text.empty()) {
        return rows;
    }
    std::vector<bool> keep(rows.size());
    std::vector<size_t> above;  // the rows that the present one is below
    std::optional<int> matched; // the level of the one among them that has the text
    for (size_t i = 0; i < rows.size(); ++i) {
        const int level = rows[i].level;
        while (!above.empty() && rows[above.back()].level >= level) {
            above.pop_back();
        }
        if (matched && *matched >= level) {
            matched.reset();
        }
        const std::wstring& name = rows[i].name;
        if (FindStringOrdinal(FIND_FROMSTART, name.c_str(), static_cast<int>(name.size()), text.c_str(),
                              static_cast<int>(text.size()), TRUE) >= 0) {
            for (const size_t row : above) {
                keep[row] = true;
            }
            matched = matched.value_or(level);
        }
        keep[i] = matched.has_value();
        above.push_back(i);
    }
    std::vector<Row> result;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (keep[i]) {
            result.push_back(std::move(rows[i]));
        }
    }
    return result;
}

std::vector<std::wstring> StringsOf(const Target& target, const Row& row)
{
    std::vector<std::wstring> lines;
    const dfm::Property* property = target.Find(row.path);
    if (property && property->value.kind == Kind::List) {
        std::ranges::transform(property->value.values, std::back_inserter(lines), &dfm::Value::text);
    } else if (property && property->value.kind == Kind::String) {
        std::wstring line;
        for (const wchar_t c : property->value.text) {
            if (c == L'\n') {
                lines.push_back(std::exchange(line, {}));
            } else if (c != L'\r') {
                line += c;
            }
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

std::vector<Assignment> Enter(const Model& model, const Target& target, const Row& row, const std::wstring& entered)
{
    if (entered == row.value) {
        return {};
    }
    std::wstring value = entered;
    if (!row.element.empty()) { // one of a set
        const dfm::Property* stored = target.Find(row.path);
        std::wstring set = stored ? Show(stored->value) : L"";
        if (!stored && target.type) {
            if (const vcl::Property* property = vcl::FindPath(*target.type, row.path); property && property->standard) {
                set = vcl::ToText(*property->type, *property->standard);
            }
        }
        std::wstring elements;
        for (const std::wstring& name : row.type->element->names) {
            const bool present = EqualNoCase(name, row.element) ? EqualNoCase(entered, L"True")
                                                               : (set.find(L"[" + name) != std::wstring::npos ||
                                                                  set.find(L" " + name) != std::wstring::npos) &&
                                                                     (set.find(name + L",") != std::wstring::npos ||
                                                                      set.find(name + L"]") != std::wstring::npos);
            if (present) {
                elements += (elements.empty() ? L"" : L", ") + name;
            }
        }
        value = L"[" + elements + L"]";
    }
    std::optional<dfm::MakeValue> made = ToValue(model, target, row, value);
    if (!made) {
        const dfm::Property* inherited = target.Inherited(row.path);
        if (!inherited) {
            return {{row.path, std::nullopt}};
        }
        // What the ancestor sets has to be overridden.
        const bool text = inherited->value.kind == Kind::String;
        return {{row.path, text ? dfm::Quoted(L"") : dfm::Text("nil")}};
    }

    std::vector<Assignment> result;
    const std::string text = (*made)("", "\r\n");
    if (row.path.starts_with(L"Font.") && !target.shown) {
        // A font of its own is stored completely, and no longer that of the parent.
        const Component& component = *target.component;
        const bool own = std::ranges::any_of(component.layers, [](const dfm::Object* layer) {
            return std::ranges::any_of(layer->properties, [](const dfm::Property& p) { return StartsWith(p.name, L"Font."); });
        });
        if (!own && component.control) {
            const Font font = FontOf(component);
            std::string style;
            for (const auto& [on, name] : {std::pair{font.bold, "fsBold"}, {font.italic, "fsItalic"},
                                           {font.underline, "fsUnderline"}, {font.strikeOut, "fsStrikeOut"}}) {
                style += on ? (style.empty() ? "" : ", ") + std::string(name) : "";
            }
            result = {{L"Font.Charset", dfm::Text("DEFAULT_CHARSET")},
                      {L"Font.Color", dfm::Text(ToUtf8(font.color))},
                      {L"Font.Height", dfm::Text(std::to_string(font.height))},
                      {L"Font.Name", dfm::Quoted(font.name)},
                      {L"Font.Style", dfm::Text("[" + style + "]")}};
            if (const vcl::Property* parent = target.type ? target.type->Find(L"ParentFont") : nullptr;
                parent && parent->standard == 1) {
                result.push_back({L"ParentFont", dfm::Text("False")});
            }
            std::erase_if(result, [&row](const Assignment& a) { return EqualNoCase(a.path, row.path); });
        }
        result.push_back({row.path, std::move(made)}); // also if it is the default
        return result;
    }
    if (EqualNoCase(row.path, L"ParentFont") && text == "True") {
        result.push_back({L"Font.", std::nullopt});
    } else if (!target.shown && row.path.starts_with(L"Parent") && IsFromParent(row.path.substr(6)) && text == "True") {
        result.push_back({row.path.substr(6), std::nullopt});
    } else if (!target.shown && target.type && IsFromParent(row.path)) {
        const std::wstring link     = L"Parent" + row.path;
        const vcl::Property* parent = target.type->Find(link);
        if (parent && parent->standard == 1 && !target.Find(link)) {
            result.push_back({link, dfm::Text("False")});
        }
    }
    if (IsStandard(target, row, text)) {
        result.push_back({row.path, std::nullopt});
    } else {
        result.push_back({row.path, std::move(made)});
    }
    DropCommandProperties(target, row, value, result);
    return result;
}

std::vector<Assignment> EnterStrings(const Target& target, const Row& row, const std::vector<std::wstring>& lines)
{
    const dfm::Property* stored = target.Find(row.path);
    if ((stored && stored->value.kind == Kind::String) || (row.type && row.type->kind == TypeOf::String)) {
        std::wstring text;
        for (size_t i = 0; i < lines.size(); ++i) {
            text += (i == 0 ? L"" : L"\r\n") + lines[i];
        }
        return {{row.path, text.empty() && !target.Inherited(row.path) ? std::optional<dfm::MakeValue>() : dfm::Quoted(text)}};
    }
    if (lines.empty() && !target.Inherited(row.path)) {
        return {{row.path, std::nullopt}};
    }
    return {{row.path, dfm::Lines(lines)}};
}

std::vector<Assignment> Reset(const Target& target, const Row& row)
{
    const bool group = row.type && row.type->kind == TypeOf::Class && row.expandable;
    std::vector<Assignment> result{{group ? row.path + L"." : row.path, std::nullopt}};
    if (group && EqualNoCase(row.path, L"Font") && !target.shown) {
        result.push_back({L"ParentFont", std::nullopt});
    }
    if (!target.shown && IsFromParent(row.path) && target.own && target.own->Find(L"Parent" + row.path)) {
        result.push_back({L"Parent" + row.path, std::nullopt});
    }
    DropCommandProperties(target, row, {}, result);
    return result;
}

namespace {

/// The spaces in front of a place, up to the beginning of its line.
std::string_view IndentAt(std::string_view text, size_t at)
{
    size_t begin = at;
    while (begin > 0 && (text[begin - 1] == ' ' || text[begin - 1] == '\t')) {
        --begin;
    }
    return text.substr(begin, at - begin);
}

std::string LineEndOf(std::string_view text)
{
    return text.find('\n') == std::string_view::npos || text.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";
}

/// The components of the model in a text that has at least the same objects.
class Objects {
public:
    Objects(const Model& model, const dfm::Object& root) { Add(*model.root, root); }

    /// nullptr if the text has nothing of the component.
    const dfm::Object* Find(const Component& component) const
    {
        const auto it = objects_.find(&component);
        return it != objects_.end() ? it->second : nullptr;
    }

private:
    void Add(const Component& component, const dfm::Object& object)
    {
        objects_[&component] = &object;
        // Those without a name are the same ones in the same order.
        std::vector<const Component*> nameless;
        for (const auto& child : component.children) {
            if (child->name.empty() && child->own) {
                nameless.push_back(child.get());
            }
        }
        std::ranges::sort(nameless, {}, [](const Component* child) { return child->own->span.begin; });
        size_t next = 0;
        std::map<std::wstring, const dfm::Object*, LessNoCase> named;
        for (const auto& child : object.children) {
            if (!child->name.empty()) {
                named.emplace(child->name, child.get());
            } else if (next < nameless.size()) {
                Add(*nameless[next++], *child);
            }
        }
        for (const auto& child : component.children) {
            const auto it = child->name.empty() ? named.end() : named.find(child->name);
            if (it != named.end()) {
                Add(*child, *it->second);
            }
        }
    }

    struct LessNoCase {
        bool operator()(const std::wstring& a, const std::wstring& b) const
        {
            return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) ==
                   CSTR_LESS_THAN;
        }
    };
    std::map<const Component*, const dfm::Object*> objects_;
};

size_t EndOfProperties(const dfm::Object& object)
{
    return object.properties.empty() ? object.headerEnd : object.properties.back().value.span.end;
}

/// Adds what the text does not have yet of components that are only inherited, each one where the ancestor has it.
std::string AddMissing(const Model& model, std::string text, const std::vector<const Component*>& components)
{
    for (;;) { // the outer ones first
        const std::unique_ptr<dfm::Object> root = dfm::Parse(text);
        const Objects objects(model, *root);
        std::map<const Component*, std::set<const Component*>> missing; // by parent
        for (const Component* component : components) {
            for (; component->parent && !objects.Find(*component); component = component->parent) {
                if (objects.Find(*component->parent)) {
                    missing[component->parent].insert(component);
                }
            }
        }
        if (missing.empty()) {
            return text;
        }
        std::map<size_t, std::string, std::greater<>> added; // from the end on, so that the places stay
        for (const auto& [parent, children] : missing) {
            const dfm::Object& object = *objects.Find(*parent);
            const std::string indent  = std::string(IndentAt(text, object.span.begin)) + "  ";
            const std::string lineEnd = LineEndOf(text);
            // As C++Builder writes them: all that is only drawn comes first, then the windows, and what is not visual
            // comes last.
            Components order;
            std::ranges::transform(parent->children, std::back_inserter(order), [](const auto& child) { return child.get(); });
            std::ranges::stable_sort(order, {}, [](const Component* child) { return RoleOf(*child); });
            for (size_t i = 0; i < order.size(); ++i) {
                const Component& child = *order[i];
                if (!children.contains(&child)) {
                    continue;
                }
                // Before the first one that comes later in the ancestor, or at the end.
                const dfm::Object* before = nullptr;
                for (size_t j = i + 1; j < order.size() && !before; ++j) {
                    before = objects.Find(*order[j]);
                }
                size_t at = EndOfProperties(object);
                for (const auto& present : object.children) {
                    if (present.get() == before) {
                        break;
                    }
                    at = present->span.end;
                }
                added[at] += lineEnd + indent + "inherited " + ToUtf8(child.name) + ": " + ToUtf8(child.className) + lineEnd +
                             indent + "end";
            }
        }
        for (const auto& [at, lines] : added) {
            text.insert(at, lines);
        }
    }
}

/// Changes a component whose text stands alone, without what is in it.
void ApplyOne(std::string& text, const vcl::Class* like, const Selection& selection, const std::vector<Assignment>& assignments)
{
    const dfm::Order order = [like](std::wstring_view name) -> std::optional<int> {
        // These are no properties and come after them.
        int last = 1'000'000'000;
        for (const wchar_t* other : {L"ExplicitLeft", L"ExplicitTop", L"ExplicitWidth", L"ExplicitHeight", L"PixelsPerInch",
                                     L"TextHeight", L"DesignSize"}) {
            if (++last; EqualNoCase(name, other)) {
                return last;
            }
        }
        return like ? vcl::PlaceOf(*like, name) : std::nullopt;
    };
    std::unique_ptr<dfm::Object> object = dfm::Parse(text);
    for (const Assignment& assignment : assignments) {
        const dfm::Owner* owner = object.get();
        for (const auto& [collection, index] : selection.items) {
            const dfm::Property* property = owner->Find(collection);
            if (!property || index >= property->value.items.size()) {
                Refuse(L"The item comes from an ancestor and can only be changed there.");
            }
            owner = &property->value.items[index];
        }
        std::string changed = assignment.value ? dfm::SetProperty(text, *owner, assignment.path, *assignment.value, order)
                                               : dfm::RemoveProperty(text, *owner, assignment.path);
        if (changed != text) {
            text   = std::move(changed);
            object = dfm::Parse(text); // also a check that it is still a form
        }
    }
}

} // namespace

std::string Apply(const Model& model, std::vector<Change> changes)
{
    std::vector<const Component*> components;
    for (const Change& change : changes) {
        components.push_back(model.FindPath(change.selection.path));
        if (!components.back()) {
            Refuse(L"The component does not exist any more.");
        }
    }
    std::string text = AddMissing(model, model.document->file.text, components);
    const std::unique_ptr<dfm::Object> root = dfm::Parse(text);
    const Objects objects(model, *root);

    struct Part {
        size_t end = 0;
        std::string text;
        size_t rest = 0; ///< What was added behind it, so that it can be read alone.
    };
    std::map<size_t, Part, std::greater<>> parts; // by their beginning, the last one first
    for (size_t i = 0; i < changes.size(); ++i) {
        const dfm::Object* object = objects.Find(*components[i]);
        if (!object) {
            Refuse(L"The component is not in the text of the form.");
        }
        const std::string_view indent = IndentAt(text, object->span.begin);
        const size_t begin = object->span.begin - indent.size();
        const auto [it, isNew] = parts.try_emplace(begin);
        Part& part = it->second;
        if (isNew) {
            const bool alone = object->children.empty();
            const std::string rest = alone ? "" : LineEndOf(text) + std::string(indent) + "end";
            part.end  = alone ? object->span.end : EndOfProperties(*object);
            part.text = text.substr(begin, part.end - begin) + rest;
            part.rest = rest.size();
        }
        ApplyOne(part.text, Resolve(model, changes[i].selection).like, changes[i].selection, changes[i].assignments);
    }
    for (const auto& [begin, part] : parts) {
        text.replace(begin, part.end - begin, part.text, 0, part.text.size() - part.rest);
    }
    dfm::Parse(text);
    return text;
}

} // namespace form
