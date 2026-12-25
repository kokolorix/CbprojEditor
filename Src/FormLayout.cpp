#include "FormLayout.h"

#include <algorithm>
#include <utility>

#include "Project.h"

namespace form {
namespace {

constexpr int kToolWidth    = 23;
constexpr int kToolHeight   = 22;

int Width(const RECT& rect)
{
    return rect.right - rect.left;
}

int Height(const RECT& rect)
{
    return rect.bottom - rect.top;
}

/// Only for a component whose file does not tell it, such as one whose ancestor was not found.
SIZE StandardSize(const Component& component)
{
    for (const auto& [name, size] : {std::pair{L"TCustomMemo", SIZE{185, 89}},
                                     {L"TCustomEdit", SIZE{121, 21}},
                                     {L"TCustomComboBox", SIZE{145, 21}},
                                     {L"TBitBtn", SIZE{75, 25}},
                                     {L"TCustomButton", SIZE{75, 25}},
                                     {L"TSpeedButton", SIZE{23, 22}},
                                     {L"TButtonControl", SIZE{97, 17}},
                                     {L"TCustomLabel", SIZE{65, 13}},
                                     {L"TToolBar", SIZE{150, 29}},
                                     {L"TSplitter", SIZE{3, 100}},
                                     {L"TCustomStatusBar", SIZE{0, 19}},
                                     {L"TCustomPanel", SIZE{185, 41}}}) {
        if (component.Is(name)) {
            return size;
        }
    }
    return {150, 100};
}

RECT StoredBounds(const Component& component)
{
    const SIZE standard = StandardSize(component);
    RECT rect{};
    rect.left   = static_cast<LONG>(component.Integer(L"Left", 0));
    rect.top    = static_cast<LONG>(component.Integer(L"Top", 0));
    rect.right  = rect.left + static_cast<LONG>(component.Integer(L"Width", standard.cx));
    rect.bottom = rect.top + static_cast<LONG>(component.Integer(L"Height", standard.cy));
    if (component.Is(L"TCustomRibbon")) { // the VCL does not make it higher, whatever is stored
        rect.bottom = std::min<LONG>(rect.bottom, rect.top + kRibbonHeight);
    }
    return rect;
}

RECT MarginsOf(const Component& component)
{
    if (!component.Boolean(L"AlignWithMargins", false)) {
        return {};
    }
    return {static_cast<LONG>(component.Integer(L"Margins.Left", 3)), static_cast<LONG>(component.Integer(L"Margins.Top", 3)),
            static_cast<LONG>(component.Integer(L"Margins.Right", 3)),
            static_cast<LONG>(component.Integer(L"Margins.Bottom", 3))};
}

/// The size as the constraints of the component itself allow it.
Limits OwnLimits(const Component& component)
{
    const auto limit = [&component](const wchar_t* name) {
        return std::max(static_cast<LONG>(component.Integer(name, 0)), 0L);
    };
    return {{limit(L"Constraints.MinWidth"), limit(L"Constraints.MinHeight")},
            {limit(L"Constraints.MaxWidth"), limit(L"Constraints.MaxHeight")}};
}

/// Such as a flow panel, which places its controls itself.
bool PlacesItsControls(const Component& parent)
{
    return parent.Is(L"TToolBar") || parent.Is(L"TCustomFlowPanel") || parent.Is(L"TCustomGridPanel") ||
           parent.Is(L"TCoolBar") || parent.Is(L"TCustomCategoryPanelGroup") || parent.Is(L"TCustomRibbon");
}

/// The child that is there although its parent is not a control: only those directly on a form or a frame.
bool ShowsIcon(const Component& component)
{
    const Component* parent = component.parent;
    return !component.control && parent &&
           (!parent->parent || parent->Is(L"TCustomFrame") || (parent->control && component.Find(L"Left")));
}

} // namespace

bool HasPages(const Component& component)
{
    return component.Is(L"TCustomTabControl") || component.Is(L"TCustomRibbon");
}

bool IsPage(const Component& component)
{
    return (component.Is(L"TTabSheet") && component.parent && component.parent->Is(L"TCustomTabControl")) ||
           IsRibbonPage(component);
}

std::wstring AlignOf(const Component& component)
{
    std::wstring standard = L"alNone";
    if (component.like) {
        if (const vcl::Property* property = component.like->Find(L"Align"); property && property->standard) {
            standard = vcl::ToText(*property->type, *property->standard);
        }
    }
    return component.Name(L"Align", standard);
}

const Component* Reference(const Component& component, std::wstring_view property)
{
    const std::wstring name = component.Name(property);
    if (name.empty()) {
        return nullptr;
    }
    // In the frame that it belongs to, then on the form.
    for (const Component* scope = component.parent; scope; scope = scope->parent) {
        if (scope->parent && !scope->Is(L"TCustomFrame")) {
            continue;
        }
        const Component* found = nullptr;
        ForEach(*scope, [&](const Component& other) {
            if (!found && EqualNoCase(other.name, name)) {
                found = &other;
            }
        });
        if (found) {
            return found;
        }
    }
    return nullptr;
}

std::wstring CaptionOf(const Component& component)
{
    if (component.Find(L"Caption")) {
        return component.Text(L"Caption");
    }
    const Component* action = Reference(component, L"Action");
    return action ? action->Text(L"Caption") : std::wstring();
}

Layout::Layout(const Model& model, const Pages& pages, const Measure& measure, const Moved& moved, bool all)
    : pages_(&pages), measure_(measure), moved_(moved), all_(all)
{
    const Component& root = *model.root;
    client_.cx = static_cast<LONG>(root.Integer(L"ClientWidth", 0));
    client_.cy = static_cast<LONG>(root.Integer(L"ClientHeight", 0));
    const bool framed = root.Is(L"TCustomForm") && !EqualNoCase(root.Name(L"BorderStyle"), L"bsNone");
    if (client_.cx <= 0) {
        client_.cx = static_cast<LONG>(root.Integer(L"Width", 320)) - (framed && root.Find(L"Width") ? kFrameWidth : 0);
    }
    if (client_.cy <= 0) {
        client_.cy = static_cast<LONG>(root.Integer(L"Height", 240)) - (framed && root.Find(L"Height") ? kFrameHeight : 0);
    }
    if (const auto now = moved_.places.find(&root); now != moved_.places.end()) {
        client_ = {Width(now->second), Height(now->second)};
    }
    client_.cx = std::max(client_.cx, 1L);
    client_.cy = std::max(client_.cy, 1L);
    if (root.Is(L"TCustomForm")) {
        menu_ = Reference(root, L"Menu");
        if (!menu_ && !root.children.empty()) { // Reference() starts at the parent, which the form does not have
            const std::wstring name = root.Name(L"Menu");
            ForEach(root, [&](const Component& other) {
                if (!menu_ && !name.empty() && EqualNoCase(other.name, name)) {
                    menu_ = &other;
                }
            });
        }
    }
    const RECT area{0, 0, client_.cx, client_.cy};
    index_[&root] = 0;
    boxes_.push_back({&root, area, area, area, false});
    Place(root, area, area);
    pages_           = &pages;
    moved_.from       = nullptr;
    moved_.anchorings = nullptr;
}

const Box* Layout::Find(const Component* component) const
{
    const auto it = index_.find(component);
    return it != index_.end() ? &boxes_[it->second] : nullptr;
}

void Layout::DropIcons()
{
    std::erase_if(boxes_, [](const Box& box) { return box.icon; });
    index_.clear();
    for (size_t i = 0; i < boxes_.size(); ++i) {
        index_[boxes_[i].component] = i;
    }
}

RECT Layout::InParent(const Component& component) const
{
    const Box* box = Find(&component);
    const Box* parent = Find(component.parent);
    if (!box) {
        return StoredBounds(component);
    }
    RECT rect = box->bounds;
    if (parent) {
        OffsetRect(&rect, -parent->client.left, -parent->client.top);
    }
    return rect;
}

SIZE Limits::Clamp(SIZE size) const
{
    const auto clamp = [](LONG value, LONG least, LONG most) {
        return most > 0 && value > most ? most : least > 0 && value < least ? least : value;
    };
    return {clamp(size.cx, smallest.cx, largest.cx), clamp(size.cy, smallest.cy, largest.cy)};
}

/// As TWinControl.CalcConstraints, except for the smallest size of an anchored control: what the VCL makes of that
/// is no limit but only stops a large step.
Limits Layout::LimitsOf(const Component& component) const
{
    constexpr LONG kAny = 100'000;
    Limits limits      = OwnLimits(component);
    const Box* const box = Find(&component);
    if (!box) {
        return limits;
    }
    const bool root = !component.parent;
    if (root && component.Is(L"TCustomForm") && !EqualNoCase(component.Name(L"BorderStyle"), L"bsNone")) {
        for (const auto& [size, frame] : {std::pair{&SIZE::cx, kFrameWidth}, {&SIZE::cy, kFrameHeight}}) {
            for (SIZE* limit : {&limits.smallest, &limits.largest}) {
                limit->*size = limit->*size > 0 ? std::max(limit->*size - frame, 1L) : 0;
            }
        }
    }
    const RECT area = AlignArea(component, box->client);
    if (IsRectEmpty(&area)) {
        return limits;
    }
    std::vector<std::pair<const Component*, Limits>> children;
    for (const auto& child : component.children) {
        if (const Box* inner = child->control && !IsPage(*child) ? Find(child.get()) : nullptr; inner && !inner->icon) {
            children.emplace_back(child.get(), LimitsOf(*child));
        }
    }
    for (const bool vertical : {false, true}) {
        LONG SIZE::*const size = vertical ? &SIZE::cy : &SIZE::cx;
        const auto length = [vertical](const RECT& rect) { return static_cast<LONG>(vertical ? Height(rect) : Width(rect)); };
        const LONG inside = length(area);
        const LONG border = length(box->bounds) - inside;
        LONG least = limits.smallest.*size > 0 ? limits.smallest.*size - border : 0;
        LONG most  = limits.largest.*size > 0 ? limits.largest.*size - border : root ? kAny : 0;
        LONG mostLeast = 0;
        LONG mostMost  = 0;
        LONG others    = 0; // what is beside those, such as a panel on the left
        for (const auto& [child, own] : children) {
            const std::wstring align = AlignOf(*child);
            const RECT margin        = MarginsOf(*child);
            const LONG margins       = vertical ? margin.top + margin.bottom : margin.left + margin.right;
            const LONG now           = length(Find(child)->bounds);
            LONG childLeast = own.smallest.*size > 0 ? own.smallest.*size + margins : 0;
            LONG childMost  = own.largest.*size > 0 ? own.largest.*size + margins : 0;
            if (EqualNoCase(align, L"alNone")) {
                if (!child->Has(L"Anchors", vertical ? L"akTop" : L"akLeft", true) ||
                    !child->Has(L"Anchors", vertical ? L"akBottom" : L"akRight", false)) {
                    continue;
                }
                childLeast = 0;
                childMost  = childMost > 0 ? inside + own.largest.*size - now : 0;
            } else if (!EqualNoCase(align, L"alClient") && !EqualNoCase(align, vertical ? L"alLeft" : L"alTop") &&
                       !EqualNoCase(align, vertical ? L"alRight" : L"alBottom")) {
                others += now + margins;
                continue;
            }
            if (childLeast > least) {
                least     = childLeast;
                mostLeast = std::max(mostLeast, least);
            }
            if (childMost > 0 && childMost < most) {
                most     = childMost;
                mostMost = std::max(mostMost, most);
            }
        }
        if (mostLeast > 0) {
            least = std::max(least, mostLeast + others);
        }
        if (mostMost > 0) {
            most = std::max(most, mostMost + others);
        }
        limits.smallest.*size = least > 0 ? least + border : 0;
        limits.largest.*size  = most > 0 && most < kAny ? most + border : 0;
    }
    return limits;
}

bool Layout::FollowsParent(const Component& component) const
{
    const Box* box = Find(&component);
    return box && !box->icon && component.parent && !IsPage(component) && !PlacesItsControls(*component.parent) &&
           !component.Is(L"TCustomRibbon") && !component.Is(L"TCustomRibbonGroup") &&
           std::ranges::none_of(actions_, [&component](const ActionBox& action) { return action.item.control == &component; });
}

Anchoring Layout::AnchoringOf(const Component& component, const Anchorings* anchorings) const
{
    const Box* parent = Find(component.parent);
    const RECT stored = StoredBounds(component);
    const SIZE size   = parent ? SIZE{Width(parent->client), Height(parent->client)} : SIZE{};
    if (anchorings) {
        if (const auto known = anchorings->find(Model::PathOf(component)); known != anchorings->end()) {
            const Anchoring& before = known->second;
            if (EqualRect(&before.last, &stored) && before.lastParent.cx == size.cx && before.lastParent.cy == size.cy) {
                return before;
            }
        }
    }
    return {stored, size, stored, size};
}

RECT Layout::Anchored(const Component& child, const RECT& client) const
{
    const Box* const before = moved_.from ? moved_.from->Find(child.parent) : nullptr;
    if (!before || (Width(before->client) == Width(client) && Height(before->client) == Height(client)) ||
        PlacesItsControls(*child.parent)) {
        return StoredBounds(child);
    }
    const Anchoring from = moved_.from->AnchoringOf(child, moved_.anchorings);
    const Component& parent = *child.parent;
    // As TWinControl.ArrangeControl. Without an anchor on both sides the middle keeps its share.
    const auto arrange = [](LONG& low, LONG& high, int was, int is, bool near_, bool far_) {
        const int size = high - low;
        if (far_) {
            low += near_ ? 0 : is - was;
            high += is - was;
        } else if (!near_ && was > 0) {
            low  = MulDiv(low + size / 2, is, was) - size / 2;
            high = low + size;
        }
    };
    const int paddingX = static_cast<int>(parent.Integer(L"Padding.Left", 0) + parent.Integer(L"Padding.Right", 0));
    const int paddingY = static_cast<int>(parent.Integer(L"Padding.Top", 0) + parent.Integer(L"Padding.Bottom", 0));
    RECT rect = from.origin;
    arrange(rect.left, rect.right, from.parent.cx - paddingX, Width(client) - paddingX,
            child.Has(L"Anchors", L"akLeft", true), child.Has(L"Anchors", L"akRight", false));
    arrange(rect.top, rect.bottom, from.parent.cy - paddingY, Height(client) - paddingY,
            child.Has(L"Anchors", L"akTop", true), child.Has(L"Anchors", L"akBottom", false));
    SIZE size = OwnLimits(child).Clamp({std::max(Width(rect), 0), std::max(Height(rect), 0)});
    if (child.Is(L"TCustomComboBox") && !EqualNoCase(child.Name(L"Style"), L"csSimple")) {
        size.cy = Height(from.origin); // which Windows decides
    }
    return {rect.left, rect.top, rect.left + size.cx, rect.top + size.cy};
}

const Component* Layout::At(POINT point) const
{
    for (auto box = boxes_.rbegin(); box != boxes_.rend(); ++box) {
        if (PtInRect(&box->visible, point)) {
            return box->component;
        }
    }
    return boxes_.empty() ? nullptr : boxes_.front().component;
}

const ActionBox* Layout::ActionAt(POINT point) const
{
    const Component* at = At(point);
    const auto it = std::ranges::find_if(actions_, [&](const ActionBox& action) {
        return action.bar == at && PtInRect(&action.visible, point);
    });
    return it != actions_.end() ? &*it : nullptr;
}

const ActionBox* Layout::FindAction(const Component& manager, const std::vector<std::pair<std::wstring, size_t>>& path) const
{
    const auto it = std::ranges::find_if(actions_, [&](const ActionBox& action) {
        return action.item.manager == &manager && action.item.path == path;
    });
    return it != actions_.end() ? &*it : nullptr;
}

const Component* Layout::ActivePage(const Component& control) const
{
    const auto chosen = pages_ ? pages_->find(Model::PathOf(control)) : Pages::const_iterator();
    std::wstring name = pages_ && chosen != pages_->end() ? chosen->second : control.Name(L"ActivePage");
    if (name.empty() && control.Is(L"TCustomRibbon")) {
        const std::vector<RibbonTab> tabs = TabsOf(control);
        const long long active = control.Integer(L"TabIndex", 0);
        if (active >= 0 && active < std::ssize(tabs) && tabs[static_cast<size_t>(active)].page) {
            return tabs[static_cast<size_t>(active)].page;
        }
        const auto shown = std::ranges::find_if(tabs, [](const RibbonTab& tab) { return tab.page != nullptr; });
        if (shown != tabs.end()) {
            return shown->page;
        }
    }
    const Component* first = nullptr;
    for (const auto& page : control.children) {
        if (!IsPage(*page)) {
            continue;
        }
        if (EqualNoCase(page->name, name)) {
            return page.get();
        }
        first = first ? first : page.get();
    }
    return first;
}

std::vector<std::pair<const Component*, RECT>> Layout::Tabs(const Component& control) const
{
    std::vector<std::pair<const Component*, RECT>> tabs;
    const Box* box = Find(&control);
    if (!box || !measure_) {
        return tabs;
    }
    if (control.Is(L"TCustomRibbon")) {
        if (control.Boolean(L"HideTabs", false)) {
            return tabs;
        }
        LONG x = box->bounds.left + kRibbonFirstTab;
        for (const RibbonTab& tab : TabsOf(control)) {
            const LONG width = measure_(control, tab.caption).cx;
            tabs.emplace_back(tab.page, RECT{x, box->bounds.top + 28, x + width + 18, box->bounds.top + kRibbonHeader});
            x += width + 23;
        }
        return tabs;
    }
    const bool below = EqualNoCase(control.Name(L"TabPosition"), L"tpBottom");
    const int height = static_cast<int>(measure_(control, L"X").cy) + 8;
    const int fixed  = static_cast<int>(control.Integer(L"TabWidth", 0));
    int x = box->bounds.left + 2;
    for (const auto& page : control.children) {
        if (!IsPage(*page)) {
            continue;
        }
        const int width = fixed > 0 ? fixed : static_cast<int>(measure_(control, CaptionOf(*page)).cx) + 12;
        const int top   = below ? box->bounds.bottom - height - 2 : box->bounds.top + 2;
        tabs.emplace_back(page.get(), RECT{x, top, x + width, top + height});
        x += width;
    }
    return tabs;
}

/// Without the border, where the coordinates of the children begin.
RECT Layout::ClientOf(const Component& component, const RECT& bounds) const
{
    RECT client = bounds;
    if (component.Is(L"TScrollBox")) {
        if (!EqualNoCase(component.Name(L"BorderStyle"), L"bsNone")) {
            InflateRect(&client, -2, -2);
        }
    } else if (component.Is(L"TCustomPanel") && EqualNoCase(component.Name(L"BorderStyle"), L"bsSingle")) {
        InflateRect(&client, component.Boolean(L"Ctl3D", true) ? -2 : -1, component.Boolean(L"Ctl3D", true) ? -2 : -1);
    }
    return client;
}

/// Where the aligned children go.
RECT Layout::AlignArea(const Component& component, const RECT& client) const
{
    RECT area = client;
    if (component.Is(L"TCustomPanel")) {
        int border = static_cast<int>(component.Integer(L"BorderWidth", 0));
        const int bevel = static_cast<int>(component.Integer(L"BevelWidth", 1));
        border += EqualNoCase(component.Name(L"BevelInner", L"bvNone"), L"bvNone") ? 0 : bevel;
        border += EqualNoCase(component.Name(L"BevelOuter", L"bvRaised"), L"bvNone") ? 0 : bevel;
        InflateRect(&area, -border, -border);
    } else if (component.Is(L"TCustomGroupBox")) {
        area.top += measure_ ? measure_(component, L"X").cy : 13;
        InflateRect(&area, -2, -2);
    } else if (component.Is(L"TCustomForm") && component.Find(L"BorderWidth") && component.parent) {
        const int border = static_cast<int>(component.Integer(L"BorderWidth", 0));
        InflateRect(&area, -border, -border);
    }
    area.left += static_cast<LONG>(component.Integer(L"Padding.Left", 0));
    area.top += static_cast<LONG>(component.Integer(L"Padding.Top", 0));
    area.right -= static_cast<LONG>(component.Integer(L"Padding.Right", 0));
    area.bottom -= static_cast<LONG>(component.Integer(L"Padding.Bottom", 0));
    return area;
}

/// A toolbar places its buttons one after the other.
void Layout::PlaceToolButtons(const Component& toolbar, const RECT& client,
                              std::map<const Component*, RECT>& places) const
{
    const int height    = static_cast<int>(toolbar.Integer(L"ButtonHeight", kToolHeight));
    const int standard  = static_cast<int>(toolbar.Integer(L"ButtonWidth", kToolWidth));
    const bool captions = toolbar.Boolean(L"ShowCaptions", false);
    const bool list     = toolbar.Boolean(L"List", false);
    const bool wrap     = toolbar.Boolean(L"Wrapable", true);
    int x = client.left + static_cast<int>(toolbar.Integer(L"Indent", 0));
    int y = client.top;
    if (toolbar.Has(L"EdgeBorders", L"ebTop", false)) {
        y += 2;
    }
    for (const auto& child : toolbar.children) {
        if (!child->control) {
            continue;
        }
        int width = standard;
        if (!child->Is(L"TToolButton")) {
            width = Width(StoredBounds(*child));
        } else if (const std::wstring style = child->Name(L"Style");
                   EqualNoCase(style, L"tbsSeparator") || EqualNoCase(style, L"tbsDivider")) {
            width = static_cast<int>(child->Integer(L"Width", 8));
        } else {
            if (captions && list && (child->Boolean(L"AutoSize", false) || !child->Find(L"Width")) && measure_) {
                width = std::max<int>(width, measure_(toolbar, CaptionOf(*child)).cx + kToolWidth + 6);
            } else if (child->Find(L"Width")) {
                width = static_cast<int>(child->Integer(L"Width", width));
            }
            width += EqualNoCase(style, L"tbsDropDown") ? 15 : 0;
        }
        if (wrap && x + width > client.right && x > client.left) {
            x = client.left;
            y += height;
        }
        places[child.get()] = {x, y, x + width, y + height};
        x += width;
        if (child->Boolean(L"Wrap", false)) {
            x = client.left;
            y += height;
        }
    }
}

/// A ribbon has its bars in the title, and a page its groups side by side.
void Layout::PlaceInRibbon(const Component& parent, const RECT& client, std::map<const Component*, RECT>& places)
{
    if (parent.Is(L"TCustomRibbon")) {
        for (const auto& child : parent.children) {
            if (child->Is(L"TRibbonApplicationMenuBar")) {
                places[child.get()] = {client.left, client.top, client.left + 44, client.top + 44};
            } else if (child->Is(L"TCustomRibbonQuickAccessToolbar")) {
                const int width = WidthOf(*child, PlaceItems(*child, 0, measure_));
                places[child.get()] = {client.left + 49, client.top + 1, client.left + 49 + width, client.top + 25};
            }
        }
        return;
    }
    LONG x = client.left + 4;
    for (const Component* group : GroupsOf(parent)) {
        const int width = WidthOf(*group, PlaceItems(*group, 0, measure_));
        places[group] = {x, client.top + kRibbonGroupTop, x + width, client.bottom - 4};
        x += width + 2;
    }
}

void Layout::PlaceActions(const Component& bar, const RECT& client, const RECT& visible, std::map<const Component*, RECT>& places)
{
    for (PlacedItem& placed : PlaceItems(bar, Width(client), measure_)) {
        ActionBox box{std::move(placed.item), &bar, placed.bounds, {}};
        OffsetRect(&box.bounds, client.left, client.top);
        IntersectRect(&box.visible, &box.bounds, &visible);
        if (const Component* control = box.item.control; control && control->parent == &bar) {
            const int height = Height(StoredBounds(*control));
            const int label  = box.item.labelWidth >= 0 ? box.item.labelWidth
                               : measure_              ? static_cast<int>(measure_(bar, box.item.caption).cx) + 15
                                                       : 0;
            const LONG left = std::min(box.bounds.right, box.bounds.left + label);
            places[control] = {left, box.bounds.top, box.bounds.right, box.bounds.top + height};
        }
        actions_.push_back(std::move(box));
    }
}

/// Places the children as TWinControl.AlignControls does: top, bottom, left, right, then the rest.
void Layout::Place(const Component& parent, const RECT& client, const RECT& visible)
{
    std::map<const Component*, RECT> places;
    RECT area = AlignArea(parent, client);

    std::vector<const Component*> controls;
    for (const auto& child : parent.children) {
        if (child->control && !IsPage(*child)) {
            controls.push_back(child.get());
        }
    }
    if (parent.Is(L"TToolBar")) {
        PlaceToolButtons(parent, client, places);
    } else {
        for (const Component* child : controls) {
            // What the file says is right for the size that the parent has there, as in C++Builder.
            const auto now = moved_.places.find(child);
            RECT rect = now != moved_.places.end() ? now->second : Anchored(*child, client);
            OffsetRect(&rect, client.left, client.top);
            places[child] = rect;
        }
        for (const wchar_t* align : {L"alTop", L"alBottom", L"alLeft", L"alRight", L"alClient"}) {
            std::vector<const Component*> aligned;
            std::ranges::copy_if(controls, std::back_inserter(aligned), [align](const Component* child) {
                return EqualNoCase(AlignOf(*child), align);
            });
            const std::wstring_view side = align;
            std::ranges::stable_sort(aligned, [&](const Component* a, const Component* b) {
                const RECT& first  = places[a];
                const RECT& second = places[b];
                return side == L"alTop"      ? first.top < second.top
                       : side == L"alBottom" ? first.bottom > second.bottom
                       : side == L"alLeft"   ? first.left < second.left
                       : side == L"alRight"  ? first.right > second.right
                                             : false;
            });
            for (const Component* child : aligned) {
                RECT& rect = places[child];
                const Limits limits = OwnLimits(*child);
                const SIZE own      = limits.Clamp({Width(rect), Height(rect)});
                const int width     = own.cx;
                const int height    = own.cy;
                const RECT margin = MarginsOf(*child);
                RECT inner{area.left + margin.left, area.top + margin.top, area.right - margin.right,
                           area.bottom - margin.bottom};
                const SIZE most = limits.Clamp({std::max(Width(inner), 0), std::max(Height(inner), 0)});
                if (side != L"alRight") {
                    inner.right = inner.left + most.cx;
                }
                if (side != L"alBottom") {
                    inner.bottom = inner.top + most.cy;
                }
                if (side == L"alTop") {
                    rect     = {inner.left, inner.top, inner.right, inner.top + height};
                    area.top = rect.bottom + margin.bottom;
                } else if (side == L"alBottom") {
                    rect        = {inner.left, inner.bottom - height, inner.right, inner.bottom};
                    area.bottom = rect.top - margin.top;
                } else if (side == L"alLeft") {
                    rect      = {inner.left, inner.top, inner.left + width, inner.bottom};
                    area.left = rect.right + margin.right;
                } else if (side == L"alRight") {
                    rect       = {inner.right - width, inner.top, inner.right, inner.bottom};
                    area.right = rect.left - margin.left;
                } else {
                    rect = inner;
                }
                rect.right  = std::max(rect.right, rect.left);
                rect.bottom = std::max(rect.bottom, rect.top);
            }
        }
    }
    if (parent.Is(L"TCustomRibbon") || IsRibbonPage(parent)) {
        PlaceInRibbon(parent, client, places);
    } else if (IsActionBar(parent)) {
        PlaceActions(parent, client, visible, places);
    }

    const auto add = [&](const Component& child, const RECT& bounds, bool icon, bool behind = false) {
        Box box{&child, bounds, icon ? bounds : ClientOf(child, bounds), {}, icon};
        if (!behind) {
            IntersectRect(&box.visible, &bounds, &visible);
        }
        index_[&child] = boxes_.size();
        boxes_.push_back(box);
        if (!icon) {
            RECT inner{};
            IntersectRect(&inner, &box.client, &box.visible);
            Place(child, box.client, inner);
        }
    };
    // Graphic controls are behind those that have a window.
    for (const bool graphic : {true, false}) {
        for (const Component* child : controls) {
            const bool behind = child->Is(L"TGraphicControl") && !parent.Is(L"TToolBar");
            if (behind == graphic) {
                add(*child, places[child], false);
            }
        }
    }
    if (parent.Is(L"TCustomRibbon")) {
        if (const Component* page = ActivePage(parent)) {
            add(*page, {client.left, client.top + kRibbonHeader, client.right - 1, std::max(client.bottom, client.top + kRibbonHeader)}, false);
        }
    } else if (parent.Is(L"TCustomTabControl")) {
        const Component* const active = ActivePage(parent);
        for (const auto& child : parent.children) {
            const Component* const page = child.get();
            if (page != active && !(all_ && active && IsPage(*page))) {
                continue;
            }
            const bool below = EqualNoCase(parent.Name(L"TabPosition"), L"tpBottom");
            const int tabs   = (measure_ ? static_cast<int>(measure_(parent, L"X").cy) : 13) + 11;
            RECT rect = client;
            InflateRect(&rect, -4, -4);
            (below ? rect.bottom : rect.top) = below ? client.bottom - tabs : client.top + tabs;
            rect.bottom = std::max(rect.bottom, rect.top);
            rect.right  = std::max(rect.right, rect.left);
            add(*page, rect, false, page != active);
        }
    }
    for (const auto& child : parent.children) {
        if (ShowsIcon(*child)) {
            const RECT stored = StoredBounds(*child);
            RECT rect{stored.left, stored.top, stored.left + kIconSize, stored.top + kIconSize};
            if (const auto now = moved_.places.find(child.get()); now != moved_.places.end()) {
                rect = now->second;
            }
            OffsetRect(&rect, client.left, client.top);
            add(*child, rect, true);
        }
    }
}

} // namespace form
