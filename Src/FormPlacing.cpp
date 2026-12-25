#include "FormPlacing.h"

#include <algorithm>
#include <array>
#include <string>
#include <utility>

#include "FormEdit.h"
#include "Project.h"

namespace form {
namespace {

SIZE SizeOf(const RECT& rect)
{
    return {rect.right - rect.left, rect.bottom - rect.top};
}

/// Left, Top, Width and Height.
std::array<LONG, 4> Sides(const RECT& rect)
{
    return {rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top};
}

constexpr std::array kSides{L"Left", L"Top", L"Width", L"Height"};

/// Whether C++Builder writes the "Explicit" value of a side if it is another one, see TControl.DefineProperties.
bool KeepsExplicit(const Component& component, size_t side)
{
    const bool vertical = side % 2 == 1;
    const bool low      = component.Has(L"Anchors", vertical ? L"akTop" : L"akLeft", true);
    const bool high     = component.Has(L"Anchors", vertical ? L"akBottom" : L"akRight", false);
    return !EqualNoCase(AlignOf(component), L"alNone") || (side < 2 ? !low : low && high);
}

/// Whether C++Builder writes DesignSize for the parent.
bool NeedsDesignSize(const Component& parent)
{
    return std::ranges::any_of(parent.children, [](const auto& child) {
        return child->control && EqualNoCase(AlignOf(*child), L"alNone") &&
               !(child->Has(L"Anchors", L"akLeft", true) && child->Has(L"Anchors", L"akTop", true) &&
                 !child->Has(L"Anchors", L"akRight", false) && !child->Has(L"Anchors", L"akBottom", false));
    });
}

const dfm::Property* Own(const Component& component, std::wstring_view name)
{
    return component.own ? component.own->Find(name) : nullptr;
}

/// The value, or nothing where the ancestor has the same.
Assignment Set(const Component& component, const std::wstring& name, long long value)
{
    const dfm::Property* inherited = component.Inherited(name);
    const bool same = inherited && inherited->value.kind == dfm::Value::Kind::Integer && inherited->value.number == value;
    return {name, same ? std::optional<dfm::MakeValue>() : dfm::Text(std::to_string(value))};
}

/// The stored value changes by as much as the shown one, which can differ from it.
long long Moved(const Component& component, size_t side, const Place& place)
{
    const LONG before = Sides(place.from)[side];
    return component.Integer(kSides[side], before) + Sides(place.to)[side] - before;
}

std::vector<Assignment> Direct(const Place& place, bool itself)
{
    const Component& component = *place.component;
    std::vector<Assignment> result;
    if (!component.parent) {
        const auto name = [&component](const wchar_t* client, const wchar_t* outer) {
            return component.Find(client) || (!component.Find(outer) && component.Is(L"TCustomForm")) ? client : outer;
        };
        for (const auto& [key, from, to] : {std::tuple{name(L"ClientWidth", L"Width"), place.from.right, place.to.right},
                                            {name(L"ClientHeight", L"Height"), place.from.bottom, place.to.bottom}}) {
            if (itself && from != to) {
                result.push_back(Set(component, key, component.Integer(key, from) + to - from));
            }
        }
        return result;
    }
    for (size_t side = 0; side < kSides.size(); ++side) {
        const bool changed = Sides(place.from)[side] != Sides(place.to)[side];
        if (itself && changed) {
            result.push_back(Set(component, kSides[side], Moved(component, side, place)));
        }
        if (!component.control) {
            continue;
        }
        // Now the place is an explicit one, which is only of interest if the ancestor has another.
        const std::wstring key = std::wstring(L"Explicit") + kSides[side];
        const long long now    = Moved(component, side, place);
        const dfm::Property* inherited = component.Inherited(key) ? component.Inherited(key) : component.Inherited(kSides[side]);
        if (!Introduced(component) && inherited && inherited->value.number != now) {
            result.push_back({key, dfm::Text(std::to_string(now))});
        } else if (Own(component, key)) {
            result.push_back({key, std::nullopt});
        }
    }
    return result;
}

std::vector<Assignment> Following(const Place& place)
{
    const Component& component = *place.component;
    std::vector<Assignment> result;
    for (size_t side = 0; side < kSides.size(); ++side) {
        const LONG before = Sides(place.from)[side];
        if (before == Sides(place.to)[side]) {
            continue;
        }
        const long long now = Moved(component, side, place);
        result.push_back(Set(component, kSides[side], now));
        if (Introduced(component) && KeepsExplicit(component, side)) {
            const std::wstring key  = std::wstring(L"Explicit") + kSides[side];
            const long long placed  = component.Integer(key, component.Integer(kSides[side], before));
            if (placed != now) {
                result.push_back({key, dfm::Text(std::to_string(placed))});
            } else if (Own(component, key)) {
                result.push_back({key, std::nullopt});
            }
        }
    }
    return result;
}

std::vector<Assignment> DesignSize(const Place& parent)
{
    const Component& component = *parent.component;
    const dfm::Property* own   = Own(component, L"DesignSize");
    const bool derived         = component.own ? component.own->kind == dfm::Object::Kind::Inherited : true;
    if (!own && (derived || !NeedsDesignSize(component))) {
        return {};
    }
    const SIZE from = SizeOf(parent.from);
    const SIZE to   = SizeOf(parent.to);
    long long width  = to.cx;
    long long height = to.cy;
    if (own && own->value.values.size() == 2) {
        width  = own->value.values[0].number + to.cx - from.cx;
        height = own->value.values[1].number + to.cy - from.cy;
    }
    return {{L"DesignSize", [width, height](std::string_view indent, std::string_view lineEnd) {
                 const std::string line = std::string(lineEnd) + std::string(indent) + "  ";
                 return "(" + line + std::to_string(width) + line + std::to_string(height) + ")";
             }}};
}

} // namespace

Placing Arrange(const Model& model, const Pages& pages, const Layout::Measure& measure, const Anchorings& anchorings,
                const std::vector<Place>& places)
{
    const Layout before(model, pages, measure, {}, true);
    Layout::Moved moved{{}, &before, &anchorings};
    for (const Place& place : places) {
        moved.places.emplace(place.component, place.to);
    }
    const Layout after(model, pages, measure, moved, true);

    Placing result{places, {}, {}, anchorings};
    for (const Place& place : places) {
        result.anchorings.erase(Model::PathOf(*place.component));
    }
    for (const Box& box : after.Boxes()) {
        const Component& component = *box.component;
        const Box* was = before.Find(&component);
        if (!was || box.icon) {
            continue;
        }
        const SIZE from = SizeOf(was->client);
        const SIZE to   = SizeOf(box.client);
        if (from.cx != to.cx || from.cy != to.cy) {
            result.parents.push_back({&component, {0, 0, from.cx, from.cy}, {0, 0, to.cx, to.cy}});
        }
        if (!component.parent || moved.places.contains(&component) || !after.FollowsParent(component)) {
            continue;
        }
        const Place place{&component, before.InParent(component), after.InParent(component)};
        if (!EqualRect(&place.from, &place.to)) {
            result.others.push_back(place);
        }
        const Box* parent = after.Find(component.parent);
        const Box* parentBefore = before.Find(component.parent);
        if (EqualNoCase(AlignOf(component), L"alNone") && parent && parentBefore) {
            const SIZE size = SizeOf(parent->client);
            const SIZE old  = SizeOf(parentBefore->client);
            if (size.cx != old.cx || size.cy != old.cy) {
                Anchoring anchoring  = before.AnchoringOf(component, &anchorings);
                anchoring.last       = place.to;
                anchoring.lastParent = size;
                result.anchorings[Model::PathOf(component)] = anchoring;
            }
        }
    }
    return result;
}

std::vector<Change> ChangesFor(const Placing& placing, bool direct)
{
    std::vector<Change> changes;
    const auto add = [&changes](const Component& component, std::vector<Assignment> assignments) {
        if (assignments.empty()) {
            return;
        }
        const Selection selection{Model::PathOf(component), {}};
        const auto known = std::ranges::find(changes, selection, &Change::selection);
        if (known != changes.end()) {
            std::ranges::move(assignments, std::back_inserter(known->assignments));
        } else {
            changes.push_back({selection, std::move(assignments)});
        }
    };
    for (const Place& place : placing.direct) {
        add(*place.component, Direct(place, direct));
    }
    for (const Place& place : placing.others) {
        add(*place.component, Following(place));
    }
    for (const Place& parent : placing.parents) {
        add(*parent.component, DesignSize(parent));
    }
    return changes;
}

} // namespace form
