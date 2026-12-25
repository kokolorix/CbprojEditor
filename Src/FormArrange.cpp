#include "FormArrange.h"

#include <algorithm>
#include <climits>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <utility>

#include "Project.h"

namespace form {
namespace {

using Kind = dfm::Value::Kind;

constexpr int kIconWidth = 29; ///< What C++Builder takes for a component that is not visual.

LONG Width(const RECT& rect) { return rect.right - rect.left; }
LONG Height(const RECT& rect) { return rect.bottom - rect.top; }

/// Left or top, and right or bottom.
struct Sides {
    LONG RECT::*low;
    LONG RECT::*high;
};
constexpr Sides kHorizontal{&RECT::left, &RECT::right};
constexpr Sides kVertical{&RECT::top, &RECT::bottom};

/// The integer value, or the default of the class.
std::optional<long long> NumberOf(const vcl::Class* like, const dfm::Property* property, std::wstring_view name)
{
    if (property) {
        return property->value.kind == Kind::Integer ? std::optional(property->value.number) : std::nullopt;
    }
    const vcl::Property* known = like ? vcl::FindPath(*like, name) : nullptr;
    return known ? known->standard : std::nullopt;
}

/// Sets a value, or removes it where it is the one that the form has anyway.
Assignment Number(const vcl::Class* like, const dfm::Property* inherited, const std::wstring& name, long long value)
{
    const std::optional<long long> without = NumberOf(like, inherited, name);
    return {name, without == value ? std::optional<dfm::MakeValue>() : dfm::Text(std::to_string(value))};
}

bool EqualAlign(const Component& component, const wchar_t* align)
{
    return EqualNoCase(AlignOf(component), align);
}

/// These store their controls in an order of their own, or place them by it.
bool OrdersItsControls(const Component& host)
{
    for (const wchar_t* name : {L"TPageControl", L"TToolBar", L"TCustomGridPanel", L"TCustomFlowPanel", L"TCoolBar",
                                L"TCustomCategoryPanelGroup", L"TCustomCardPanel", L"TCustomStackPanel", L"TCustomRelativePanel",
                                L"TCustomRibbon", L"TCustomRibbonGroup", L"TNotebook", L"TTabbedNotebook"}) {
        if (host.Is(name)) {
            return true;
        }
    }
    return false;
}

} // namespace

// --- Places ---

std::vector<Place> AlignToGrid(const std::vector<Placed>& components, int grid)
{
    const auto snap = [grid](LONG value) { // half a step goes up
        const LONG moved = value + grid / 2;
        return (moved >= 0 ? moved / grid : -((-moved + grid - 1) / grid)) * grid;
    };
    std::vector<Place> places;
    for (const Placed& placed : components) {
        RECT to = placed.bounds;
        OffsetRect(&to, snap(to.left) - to.left, snap(to.top) - to.top);
        if (placed.moves && !EqualRect(&to, &placed.bounds)) {
            places.push_back({placed.component, placed.bounds, to});
        }
    }
    return places;
}

std::vector<Place> Align(const std::vector<Placed>& components, Along horizontal, Along vertical, SIZE window)
{
    std::vector<Place> places;
    std::ranges::transform(components, std::back_inserter(places), [](const Placed& placed) {
        return Place{placed.component, placed.bounds, placed.bounds};
    });
    if (places.empty()) {
        return places;
    }
    for (const auto& [sides, how, extent] : {std::tuple{kHorizontal, horizontal, window.cx}, {kVertical, vertical, window.cy}}) {
        const auto [low, high] = sides;
        const auto move = [low, high](Place& place, LONG to) {
            place.to.*high += to - place.to.*low;
            place.to.*low = to;
        };
        const RECT first = places.front().from;
        const LONG size  = first.*high - first.*low;
        if (how == Along::SpaceEqually) { // from the first side of one to that of the next, as C++Builder does it
            std::vector<Place*> sorted;
            std::ranges::transform(places, std::back_inserter(sorted), [](Place& place) { return &place; });
            std::ranges::stable_sort(sorted, {}, [low](const Place* place) { return place->from.*low; });
            const LONG begin = sorted.front()->from.*low;
            const LONG way   = sorted.back()->from.*low - begin;
            for (size_t i = 1; i + 1 < sorted.size(); ++i) {
                move(*sorted[i], begin + static_cast<LONG>(i) * (way / static_cast<LONG>(sorted.size() - 1)));
            }
        } else if (how == Along::CenterInWindow) {
            LONG begin = LONG_MAX;
            LONG end   = LONG_MIN;
            for (const Place& place : places) {
                begin = std::min(begin, place.from.*low);
                end   = std::max(end, place.from.*high);
            }
            const LONG by = (extent - (end - begin)) / 2 - begin;
            for (Place& place : places) {
                move(place, place.from.*low + by);
            }
        } else if (how != Along::NoChange) {
            for (Place& place : places) {
                const LONG own = place.from.*high - place.from.*low;
                move(place, how == Along::Low       ? first.*low
                            : how == Along::Centers ? first.*low + size / 2 - own / 2
                                                    : first.*high - own);
            }
        }
    }
    size_t index = 0;
    std::erase_if(places, [&](const Place& place) {
        return !components[index++].moves || EqualRect(&place.from, &place.to);
    });
    return places;
}

std::vector<Place> Resized(const std::vector<Placed>& components, const Sizing& width, const Sizing& height,
                           const std::function<Limits(const Component&)>& limits)
{
    const auto wanted = [&components](const Sizing& sizing, auto size) -> std::optional<LONG> {
        if (sizing.how == Resize::NoChange || components.empty()) {
            return std::nullopt;
        }
        if (sizing.how == Resize::Value) {
            return sizing.value;
        }
        const auto [smallest, largest] = std::ranges::minmax(components, {}, [&size](const Placed& p) { return size(p.bounds); });
        return size((sizing.how == Resize::Smallest ? smallest : largest).bounds);
    };
    const std::optional<LONG> x = wanted(width, Width);
    const std::optional<LONG> y = wanted(height, Height);
    std::vector<Place> places;
    for (const Placed& placed : components) {
        const SIZE before{Width(placed.bounds), Height(placed.bounds)};
        const SIZE size = limits(*placed.component).Clamp({placed.sizesX ? x.value_or(before.cx) : before.cx,
                                                           placed.sizesY ? y.value_or(before.cy) : before.cy});
        // One that is aligned to the right or to the bottom grows to the other side.
        RECT to = placed.bounds;
        if (x && placed.sizesX) {
            (EqualAlign(*placed.component, L"alRight") ? to.left : to.right) +=
                (size.cx - before.cx) * (EqualAlign(*placed.component, L"alRight") ? -1 : 1);
        }
        if (y && placed.sizesY) {
            (EqualAlign(*placed.component, L"alBottom") ? to.top : to.bottom) +=
                (size.cy - before.cy) * (EqualAlign(*placed.component, L"alBottom") ? -1 : 1);
        }
        if (!EqualRect(&to, &placed.bounds)) {
            places.push_back({placed.component, placed.bounds, to});
        }
    }
    return places;
}

// --- Order ---

Components Restacked(const Components& components, bool front)
{
    Components order;
    const Component* host = components.empty() ? nullptr : components.front()->parent;
    if (!host) {
        return order;
    }
    std::ranges::transform(host->children, std::back_inserter(order), [](const auto& child) { return child.get(); });
    for (const Component* component : components) {
        if (OrdersItsControls(*host) || component->parent != host || !component->control || IsPage(*component)) {
            continue;
        }
        order.erase(std::ranges::find(order, component));
        const auto same = [component](const Component* other) { return RoleOf(*other) == RoleOf(*component); };
        if (front) {
            const auto last = std::find_if(order.rbegin(), order.rend(), same);
            order.insert(last != order.rend() ? last.base() : order.begin(), component);
        } else {
            order.insert(std::ranges::find_if(order, same), component);
        }
    }
    return order;
}

std::string Restack(const Model& model, const Components& components, bool front)
{
    const Component* host = components.empty() ? nullptr : components.front()->parent;
    return host ? Reorder(model, *host, Restacked(components, front)) : model.document->file.text;
}

Components NonVisual(const Model& model)
{
    Components components;
    for (const auto& child : model.root->children) {
        if (!child->control) {
            components.push_back(child.get());
        }
    }
    return components;
}

std::string WithCreationOrder(const Model& model, const Components& wanted)
{
    Components order;
    for (const auto& child : model.root->children) {
        if (child->control) {
            order.push_back(child.get());
        }
    }
    std::ranges::copy(wanted, std::back_inserter(order));
    return Reorder(model, *model.root, order);
}

const Component& TabHost(const Model& model, const Components& selected,
                         const std::function<const Component*(const Component&)>& active)
{
    if (selected.size() != 1 || !selected.front()->parent) {
        return *model.root;
    }
    const Component& component = *selected.front();
    if (component.Is(L"TPageControl")) {
        const Component* page = active(component);
        return page ? *page : component;
    }
    return TakesControls(component) ? component : *component.parent;
}

Components TabOrder(const Component& host)
{
    std::vector<std::pair<long long, const Component*>> found;
    for (const auto& child : host.children) {
        if (RoleOf(*child) == vcl::Role::Window && !IsPage(*child) &&
            (child->Find(L"TabOrder") || (child->like && child->like->Find(L"TabOrder")))) {
            found.emplace_back(child->Integer(L"TabOrder", LLONG_MAX), child.get());
        }
    }
    std::ranges::stable_sort(found, {}, &std::pair<long long, const Component*>::first);
    Components order;
    std::ranges::transform(found, std::back_inserter(order), &std::pair<long long, const Component*>::second);
    return order;
}

std::vector<Change> WithTabOrder(const Components& order)
{
    std::vector<Change> changes;
    for (size_t i = 0; i < order.size(); ++i) {
        const Component& component = *order[i];
        const auto place = static_cast<long long>(i);
        if (component.Integer(L"TabOrder", -1) != place) {
            changes.push_back({{Model::PathOf(component), {}},
                               {Number(nullptr, component.Inherited(L"TabOrder"), L"TabOrder", place)}});
        }
    }
    return changes;
}

// --- Mirroring ---

std::vector<Change> Flip(const Components& hosts, bool all, const Layout& layout)
{
    Placing placing;
    std::vector<Change> aligned;
    std::vector<Change> icons;
    const auto flip = [&](const Component& host, const auto& self) -> void {
        const Box* box = layout.Find(&host);
        const bool mirrors = box && !box->icon && !OrdersItsControls(host);
        for (const auto& child : host.children) {
            const Box* own = child->control && mirrors ? layout.Find(child.get()) : nullptr;
            if (own && !own->icon && !IsPage(*child)) {
                const RECT from = layout.InParent(*child);
                RECT to = from;
                OffsetRect(&to, Width(box->client) - Width(from) - 2 * from.left, 0);
                const bool left  = EqualAlign(*child, L"alLeft");
                const bool right = EqualAlign(*child, L"alRight");
                if (!EqualRect(&from, &to)) {
                    placing.direct.push_back({child.get(), from, to});
                }
                if (left || right) {
                    const vcl::Property* known  = child->like ? child->like->Find(L"Align") : nullptr;
                    const dfm::Property* before = child->Inherited(L"Align");
                    const std::wstring now      = left ? L"alRight" : L"alLeft";
                    const bool same = before ? EqualNoCase(before->value.text, now)
                                             : known && known->standard &&
                                                   EqualNoCase(vcl::ToText(*known->type, *known->standard), now);
                    aligned.push_back({{Model::PathOf(*child), {}},
                                       {{L"Align", same ? std::optional<dfm::MakeValue>() : dfm::Text(ToUtf8(now))}}});
                }
            }
            if (all && child->control) {
                self(*child, self);
            }
        }
    };
    for (const Component* host : hosts) {
        flip(*host, flip);
        if (all && !host->parent && !host->Is(L"TDataModule")) {
            for (const auto& child : host->children) {
                if (!child->control && child->Find(L"Left")) {
                    const long long left = layout.Client().cx - kIconWidth - child->Integer(L"Left", 0);
                    icons.push_back({{Model::PathOf(*child), {}}, {Number(nullptr, child->Inherited(L"Left"), L"Left", left)}});
                }
            }
        }
    }
    std::vector<Change> changes = ChangesFor(placing);
    for (std::vector<Change>* more : {&aligned, &icons}) {
        for (Change& change : *more) {
            const auto known = std::ranges::find(changes, change.selection, &Change::selection);
            if (known != changes.end()) {
                std::ranges::move(change.assignments, std::back_inserter(known->assignments));
            } else {
                changes.push_back(std::move(change));
            }
        }
    }
    return changes;
}

// --- Scaling ---

namespace {

/// What the ChangeScale of the classes changes besides the bounds.
struct ScaledProperty {
    const wchar_t* className;
    const wchar_t* name;
};
constexpr ScaledProperty kScaled[]{
    {L"TControl", L"Margins.Left"},          {L"TControl", L"Margins.Top"},
    {L"TControl", L"Margins.Right"},         {L"TControl", L"Margins.Bottom"},
    {L"TControl", L"Constraints.MinWidth"},  {L"TControl", L"Constraints.MinHeight"},
    {L"TControl", L"Constraints.MaxWidth"},  {L"TControl", L"Constraints.MaxHeight"},
    {L"TWinControl", L"Padding.Left"},       {L"TWinControl", L"Padding.Top"},
    {L"TWinControl", L"Padding.Right"},      {L"TWinControl", L"Padding.Bottom"},
    {L"TShape", L"Pen.Width"},               {L"TSplitter", L"MinSize"},
    {L"TButtonGroup", L"ButtonWidth"},       {L"TButtonGroup", L"ButtonHeight"},
    {L"TCategoryButtons", L"ButtonWidth"},   {L"TCategoryButtons", L"ButtonHeight"},
    {L"TCustomTabControl", L"TabWidth"},     {L"TCustomTabControl", L"TabHeight"},
    {L"TCustomTreeView", L"Indent"},         {L"TTrackBar", L"ThumbLength"},
    {L"TToolBar", L"ButtonWidth"},           {L"TToolBar", L"ButtonHeight"},
    {L"TCustomControlBar", L"RowSize"},      {L"TCustomCategoryPanelGroup", L"HeaderHeight"},
    {L"TCustomGrid", L"DefaultColWidth"},    {L"TCustomGrid", L"DefaultRowHeight"},
    {L"TCustomComboBox", L"DropDownWidth"},  {L"TCustomButton", L"ImageMargins.Left"},
    {L"TCustomButton", L"ImageMargins.Top"}, {L"TCustomButton", L"ImageMargins.Right"},
    {L"TCustomButton", L"ImageMargins.Bottom"},
    {L"TCustomSplitView", L"CompactWidth"},  {L"TCustomSplitView", L"OpenedWidth"},
    {L"TCustomVirtualImage", L"ImageWidth"}, {L"TCustomVirtualImage", L"ImageHeight"},
};

/// Likewise of the items in a collection.
struct ScaledItem {
    const wchar_t* className;
    const wchar_t* collection;
    const wchar_t* name;
};
constexpr ScaledItem kScaledItems[]{
    {L"TCustomStatusBar", L"Panels", L"Width"},      {L"TCustomHeaderControl", L"Sections", L"Width"},
    {L"TCustomHeaderControl", L"Sections", L"MinWidth"}, {L"TCustomListView", L"Columns", L"Width"},
    {L"TCustomListView", L"Columns", L"MinWidth"},   {L"TCustomListView", L"Columns", L"MaxWidth"},
};

/// The height of a line in the font of a component.
LONG LineHeight(const Component& component, const Layout::Measure& measure)
{
    return measure(component, L"0").cy;
}

/// The size that a label gives itself, or that of the height of a field; nothing if it has none such.
std::optional<SIZE> OwnSize(const Component& component, const RECT& bounds, const Layout::Measure& measure)
{
    const SIZE now{Width(bounds), Height(bounds)};
    if (component.Is(L"TCustomLabel") && component.Boolean(L"AutoSize", true) && !component.Boolean(L"WordWrap", false)) {
        const SIZE text = measure(component, CaptionOf(component));
        return SIZE{text.cx, LineHeight(component, measure)};
    }
    if ((component.Is(L"TCustomEdit") && !component.Is(L"TCustomMemo") && component.Boolean(L"AutoSize", true)) ||
        component.Is(L"TCustomCombo")) {
        return SIZE{now.cx, LineHeight(component, measure) + 8};
    }
    return std::nullopt;
}

/// Without its padding, which is what the anchors in it go by.
SIZE Inner(const Component& component, const RECT& client)
{
    const auto padding = [&component](const wchar_t* side) { return static_cast<LONG>(component.Integer(side, 0)); };
    return {Width(client) - padding(L"Padding.Left") - padding(L"Padding.Right"),
            Height(client) - padding(L"Padding.Top") - padding(L"Padding.Bottom")};
}

} // namespace

std::string Scaled(const Model& model, int percent, const Layout& layout, const Layout::Measure& measure,
                   const std::function<Model(const std::string& text)>& reload)
{
    const auto by = [percent](long long value) { return MulDiv(static_cast<int>(value), percent, 100); };
    std::vector<Change> changes;
    const auto change = [&changes](Selection selection, std::vector<Assignment> assignments) {
        if (assignments.empty()) {
            return;
        }
        const auto known = std::ranges::find(changes, selection, &Change::selection);
        if (known != changes.end()) {
            std::ranges::move(assignments, std::back_inserter(known->assignments));
        } else {
            changes.push_back({std::move(selection), std::move(assignments)});
        }
    };

    // First each control for itself.
    Placing placing;
    ForEach(*model.root, [&](const Component& component) {
        if (component.parent && !component.control) {
            return;
        }
        const Selection selection{Model::PathOf(component), {}};
        const Box* box = layout.Find(&component);
        if (!component.parent) {
            const SIZE client = layout.Client();
            placing.direct.push_back({&component, {0, 0, client.cx, client.cy}, {0, 0, by(client.cx), by(client.cy)}});
        } else if (box && !IsPage(component)) {
            const RECT from = layout.InParent(component);
            placing.direct.push_back({&component, from, {by(from.left), by(from.top), by(from.right), by(from.bottom)}});
        }
        std::vector<Assignment> assignments;
        for (const auto& [className, name] : kScaled) {
            if (!component.Is(className) || (!component.parent && std::wstring_view(name).starts_with(L"Margins"))) {
                continue;
            }
            const std::optional<long long> before = NumberOf(component.like, component.Find(name), name);
            if (before && *before > 0 && by(*before) != *before) {
                assignments.push_back(Number(component.like, component.Inherited(name), name, by(*before)));
            }
        }
        for (const wchar_t* font : {L"Font.Height", L"HeaderFont.Height"}) {
            const dfm::Property* height = component.Find(font);
            if (height && height->value.kind == Kind::Integer) {
                assignments.push_back(Number(nullptr, component.Inherited(font), font, by(height->value.number)));
            }
        }
        for (const wchar_t* list : {L"ColWidths", L"RowHeights"}) {
            const dfm::Property* sizes = component.Is(L"TCustomGrid") ? component.Find(list) : nullptr;
            if (sizes && sizes->value.kind == Kind::List) {
                std::vector<long long> scaled;
                for (const dfm::Value& value : sizes->value.values) {
                    scaled.push_back(by(value.number));
                }
                assignments.push_back({list, [scaled](std::string_view indent, std::string_view lineEnd) {
                                           std::string text = "(";
                                           for (const long long value : scaled) {
                                               text += std::string(lineEnd) + std::string(indent) + "  " + std::to_string(value);
                                           }
                                           return text + ")";
                                       }});
            }
        }
        change(selection, std::move(assignments));
        for (const auto& [className, collection, name] : kScaledItems) {
            const dfm::Property* items = component.own && component.Is(className) ? component.own->Find(collection) : nullptr;
            for (size_t i = 0; items && items->value.kind == Kind::Collection && i < items->value.items.size(); ++i) {
                const dfm::Item& item = items->value.items[i];
                const std::optional<long long> before =
                    NumberOf(ItemClass(component.like, collection, item), item.Find(name), name);
                if (before && *before > 0 && by(*before) != *before) { // a negative one is a kind of automatic width
                    change({selection.path, {{collection, i}}},
                           {Number(ItemClass(component.like, collection, item), nullptr, name, by(*before))});
                }
            }
        }
    });
    for (Change& placed : ChangesFor(placing)) {
        change(std::move(placed.selection), std::move(placed.assignments));
    }
    const Model scaled = reload(Apply(model, std::move(changes)));

    // Then what follows: labels and fields take the size of their text, aligned controls that of their parent, and
    // anchored ones what the rounding has left over.
    changes.clear();
    Placing following;
    const Layout after(scaled, {}, measure, {}, true);
    ForEach(*scaled.root, [&](const Component& component) {
        const Component* before = model.FindPath(Model::PathOf(component));
        const Box* box = after.Find(&component);
        const Box* was = before ? layout.Find(before) : nullptr;
        if (!box || !was || box->icon) {
            return;
        }
        if (Width(box->client) != Width(was->client) || Height(box->client) != Height(was->client)) {
            following.parents.push_back({&component, {0, 0, Width(was->client), Height(was->client)},
                                         {0, 0, Width(box->client), Height(box->client)}});
        }
        if (!component.parent) {
            const long long line = component.Integer(L"TextHeight", 0);
            if (line > 0 && line != LineHeight(component, measure)) {
                change({Model::PathOf(component), {}}, {Number(nullptr, component.Inherited(L"TextHeight"), L"TextHeight",
                                                                LineHeight(component, measure))});
            }
            return;
        }
        if (IsPage(component)) {
            return;
        }
        const RECT old  = layout.InParent(*before);
        const RECT from{by(old.left), by(old.top), by(old.right), by(old.bottom)};
        RECT to = from;
        const std::optional<SIZE> own      = OwnSize(*before, old, measure);
        const std::optional<SIZE> adjusted = OwnSize(component, from, measure);
        if (own && adjusted && own->cy == Height(old)) { // and not one that someone else has set
            if (own->cx == Width(old)) {
                if (EqualNoCase(component.Name(L"Alignment"), L"taRightJustify")) {
                    to.left = to.right - adjusted->cx;
                }
                to.right = to.left + adjusted->cx;
            }
            to.bottom = to.top + adjusted->cy;
        }
        const RECT itself = EqualAlign(component, L"alNone") ? to : from;
        if (!EqualAlign(component, L"alNone")) {
            to = after.InParent(component);
        } else if (const Box* parent = after.Find(component.parent); parent && !OrdersItsControls(*component.parent)) {
            const Box* parentWas = layout.Find(before->parent);
            const SIZE now       = Inner(*component.parent, parent->client);
            const SIZE then      = Inner(*before->parent, parentWas->client);
            const auto follow = [&component](LONG& low, LONG& high, LONG more, const wchar_t* first, const wchar_t* last) {
                if (component.Has(L"Anchors", last, false)) {
                    high += more;
                    low += component.Has(L"Anchors", first, true) ? 0 : more;
                }
            };
            follow(to.left, to.right, now.cx - by(then.cx), L"akLeft", L"akRight");
            follow(to.top, to.bottom, now.cy - by(then.cy), L"akTop", L"akBottom");
        }
        if (!EqualRect(&from, &itself)) {
            following.direct.push_back({&component, from, itself});
        }
        if (!EqualRect(&itself, &to)) {
            following.others.push_back({&component, itself, to});
        }
        if (component.Is(L"TCustomListBox") && EqualNoCase(component.Name(L"Style", L"lbStandard"), L"lbStandard")) {
            const long long line = LineHeight(component, measure);
            if (NumberOf(component.like, component.Find(L"ItemHeight"), L"ItemHeight") != line) {
                change({Model::PathOf(component), {}},
                       {Number(component.like, component.Inherited(L"ItemHeight"), L"ItemHeight", line)});
            }
        }
    });
    for (Change& placed : ChangesFor(following)) {
        change(std::move(placed.selection), std::move(placed.assignments));
    }
    return changes.empty() ? scaled.document->file.text : Apply(scaled, std::move(changes));
}

} // namespace form
