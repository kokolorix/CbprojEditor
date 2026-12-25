#include "ActionBars.h"

#include <algorithm>
#include <tuple>

#include "FormLayout.h"
#include "Project.h"

namespace form {
namespace {

constexpr int kEdge       = 4;  // around the items of a group
constexpr int kRowHeight  = 22;
constexpr int kLargeHeight = 66;
constexpr int kIconOnly   = 24;
constexpr int kLargeWidth = 42;

std::wstring NameIn(const dfm::Owner& owner, std::wstring_view property)
{
    const dfm::Property* found = owner.Find(property);
    return found && found->value.kind == dfm::Value::Kind::Name ? found->value.text : std::wstring();
}

bool BooleanIn(const dfm::Owner& owner, std::wstring_view property, bool standard)
{
    const std::wstring name = NameIn(owner, property);
    return name.empty() ? standard : EqualNoCase(name, L"True");
}

long long IntegerIn(const dfm::Owner& owner, std::wstring_view property, long long standard)
{
    const dfm::Property* found = owner.Find(property);
    return found && found->value.kind == dfm::Value::Kind::Integer ? found->value.number : standard;
}

const Component* Named(const Component& root, const std::wstring& name)
{
    const Component* found = nullptr;
    if (!name.empty()) {
        ForEach(root, [&](const Component& component) {
            if (!found && EqualNoCase(component.name, name)) {
                found = &component;
            }
        });
    }
    return found;
}

const Component& RootOf(const Component& component)
{
    const Component* root = &component;
    while (root->parent) {
        root = root->parent;
    }
    return *root;
}

/// The item of an action manager that belongs to the bar.
struct Source {
    const Component* manager = nullptr;
    const dfm::Item* item = nullptr;
    size_t index = 0;
};

Source SourceOf(const Component& bar)
{
    Source source;
    if (bar.name.empty()) {
        return source;
    }
    ForEach(RootOf(bar), [&](const Component& manager) {
        const dfm::Property* bars = !source.item && manager.Is(L"TCustomActionManager") ? manager.Find(L"ActionBars") : nullptr;
        if (!bars) {
            return;
        }
        for (size_t i = 0; i < bars->value.items.size(); ++i) {
            if (EqualNoCase(NameIn(bars->value.items[i], L"ActionBar"), bar.name)) {
                source = {&manager, &bars->value.items[i], i};
                return;
            }
        }
    });
    return source;
}

bool IsRibbonBar(const Component& bar)
{
    return bar.Is(L"TCustomRibbonGroup") || bar.Is(L"TCustomRibbonQuickAccessToolbar") || bar.Is(L"TRibbonApplicationMenuBar");
}

ActionItem Read(const Component& bar, const Source& source, size_t index)
{
    const Component& root = RootOf(bar);
    const bool ribbon     = IsRibbonBar(bar);
    const dfm::Item& stored = source.item->Find(L"Items")->value.items[index];
    ActionItem item;
    item.item    = &stored;
    item.manager = source.manager;
    item.path    = {{L"ActionBars", source.index}, {L"Items", index}};
    item.action  = Named(root, NameIn(stored, L"Action"));
    item.control = Named(root, NameIn(stored, L"CommandProperties.ContainedControl"));
    item.image   = IntegerIn(stored, L"ImageIndex", -1);
    item.large   = ribbon && EqualNoCase(NameIn(stored, L"CommandProperties.ButtonSize"), L"bsLarge");
    item.newColumn  = BooleanIn(stored, L"NewCol", false);
    item.newRow     = BooleanIn(stored, L"NewRow", false);
    item.width      = static_cast<int>(IntegerIn(stored, L"CommandProperties.Width", 0));
    item.labelWidth = static_cast<int>(IntegerIn(stored, L"CommandProperties.LabelWidth", -1));
    if (item.action) {
        item.checked = item.action->Boolean(L"Checked", false);
        item.enabled = item.action->Boolean(L"Enabled", true);
    }

    std::wstring caption;
    if (const dfm::Property* own = stored.Find(L"Caption")) {
        caption = own->value.text;
    } else if (item.action) {
        caption = item.action->Text(L"Caption");
    }
    const std::wstring style = NameIn(stored, L"CommandStyle");
    for (const auto& [name, kind] : {std::pair{L"csCheckBox", ActionItem::Kind::Check},
                                     {L"csRadioButton", ActionItem::Kind::Radio},
                                     {L"csText", ActionItem::Kind::Text},
                                     {L"csSeparator", ActionItem::Kind::Separator},
                                     {L"csComboBox", ActionItem::Kind::Combo},
                                     {L"csControl", ActionItem::Kind::Control}}) {
        if (ribbon && EqualNoCase(style, name)) {
            item.kind = kind;
        }
    }
    if (caption == L"-" && item.kind == ActionItem::Kind::Button) {
        item.kind = ActionItem::Kind::Separator;
    }
    if (item.kind != ActionItem::Kind::Separator) {
        item.caption = WithoutKeys(caption);
        item.label   = caption;
    }

    const std::wstring options = NameIn(*source.item, L"Items.CaptionOptions");
    const bool all  = EqualNoCase(options, L"coAll") && !ribbon;
    const bool none = EqualNoCase(options, L"coNone") && !ribbon;
    if (item.kind == ActionItem::Kind::Button && item.image >= 0 && (none || (!all && !BooleanIn(stored, L"ShowCaption", true)))) {
        item.caption.clear();
    }
    if (!BooleanIn(stored, L"ShowGlyph", true) || item.kind == ActionItem::Kind::Text) {
        item.image = -1;
    }
    if (item.kind == ActionItem::Kind::Button) {
        const std::wstring type = NameIn(stored, L"CommandProperties.ButtonType");
        const dfm::Property* menu = stored.Find(L"Items");
        item.split = ribbon && EqualNoCase(type, L"btSplit");
        item.drop  = ribbon ? item.split || EqualNoCase(type, L"btDropDown") : !bar.Is(L"TCustomActionMainMenuBar") && menu && !menu->value.items.empty();
    }
    const bool largeImages = item.large || !BooleanIn(*source.item, L"Items.SmallIcons", true);
    item.images = largeImages ? Reference(*source.manager, L"LargeImages") : nullptr;
    if (!item.images) {
        item.images = Reference(*source.manager, L"Images");
    }
    return item;
}

/// In a ribbon.
SIZE SizeOf(const ActionItem& item, const Component& bar, const MeasureItem& measure)
{
    const auto text = [&](const std::wstring& caption) {
        return measure && !caption.empty() ? static_cast<int>(measure(bar, caption).cx) : 0;
    };
    const int caption = text(item.caption);
    switch (item.kind) {
    case ActionItem::Kind::Check: return {caption + 30, kRowHeight};
    case ActionItem::Kind::Radio: return {caption + 29, kRowHeight};
    case ActionItem::Kind::Text: return {caption + 12, kRowHeight};
    case ActionItem::Kind::Separator: return {kEdge, 3};
    case ActionItem::Kind::Combo: return {std::max(item.width, 0), kRowHeight};
    case ActionItem::Kind::Control: {
        const int control = item.control ? static_cast<int>(item.control->Integer(L"Width", 0)) : 0;
        const int label   = item.labelWidth >= 0 ? item.labelWidth : caption + (control > 0 ? 15 : 14);
        const int height  = item.control ? static_cast<int>(item.control->Integer(L"Height", kRowHeight)) : 19;
        return {control > 0 && item.width > 0 ? item.width : label + control, std::clamp(height, 1, kRowHeight)};
    }
    case ActionItem::Kind::Button: break;
    }
    if (item.large) {
        const std::vector<std::wstring> lines = LargeLines(item.caption, text);
        int width = 0;
        for (size_t i = 0; i < lines.size(); ++i) {
            width = std::max(width, text(lines[i]) + (item.drop && i == 1 ? 18 : 10));
        }
        return {std::max(width, kLargeWidth), kLargeHeight};
    }
    const int arrow = item.split ? 11 : item.drop ? 8 : 0;
    if (caption == 0) {
        return {kIconOnly + arrow, kRowHeight};
    }
    return {caption + (item.image >= 0 ? 29 : 9) + arrow, kRowHeight};
}

void PlaceInGroup(const Component& group, std::vector<PlacedItem>& items, const MeasureItem& measure)
{
    const int rows = std::clamp(static_cast<int>(group.Integer(L"Rows", 3)), 1, 3);
    const int top  = 2 + (3 - rows) * 8;
    if (EqualNoCase(group.Name(L"GroupAlign"), L"gaHorizontal")) {
        int x = kEdge;
        int y = top;
        for (PlacedItem& placed : items) {
            const SIZE size = SizeOf(placed.item, group, measure);
            if (placed.item.newRow && x > kEdge) {
                x = kEdge;
                y += kRowHeight;
            }
            placed.bounds = {x, y, x + size.cx, y + size.cy};
            x += size.cx;
        }
        return;
    }
    int x      = kEdge;
    int y      = top;
    int used   = 0; // rows of the column
    int widest = 0;
    for (PlacedItem& placed : items) {
        const SIZE size = SizeOf(placed.item, group, measure);
        const bool separator = placed.item.kind == ActionItem::Kind::Separator;
        if (used > 0 && (placed.item.large || placed.item.newColumn || separator || used >= rows)) {
            x += widest;
            y      = top;
            used   = 0;
            widest = 0;
        }
        placed.bounds = {x, placed.item.large ? 2 : y, x + size.cx, (placed.item.large ? 2 : y) + size.cy};
        widest = std::max<int>(widest, size.cx);
        y += size.cy;
        used += placed.item.large ? rows : separator ? 0 : 1;
    }
    for (PlacedItem& placed : items) { // a line as wide as its column
        if (placed.item.kind == ActionItem::Kind::Separator) {
            for (const PlacedItem& other : items) {
                if (other.bounds.left == placed.bounds.left) {
                    placed.bounds.right = std::max(placed.bounds.right, other.bounds.right);
                }
            }
        }
    }
}

/// A toolbar or a menu bar as they are without a ribbon.
void PlaceInBar(const Component& bar, std::vector<PlacedItem>& items, int width, const MeasureItem& measure)
{
    const bool menu  = bar.Is(L"TCustomActionMainMenuBar");
    const int margin = static_cast<int>(bar.Integer(L"HorzMargin", 1));
    const int top    = static_cast<int>(bar.Integer(L"VertMargin", 1));
    const int space  = static_cast<int>(bar.Integer(L"Spacing", 0));
    const Source source = SourceOf(bar);
    const bool above    = source.item && EqualNoCase(NameIn(*source.item, L"GlyphLayout"), L"blGlyphTop");
    int x = margin;
    int y = top;
    for (PlacedItem& placed : items) {
        const ActionItem& item = placed.item;
        const int text   = measure && !item.caption.empty() ? static_cast<int>(measure(bar, item.caption).cx) : 0;
        const bool image = item.image >= 0 && !menu;
        int itemWidth  = text + (image && !above ? 29 : 9);
        int itemHeight = menu ? 23 : above ? 41 : 24;
        if (item.kind == ActionItem::Kind::Separator) {
            itemWidth = 13;
        } else if (above) {
            itemWidth = std::max(text + 25, 23);
        } else if (text == 0) {
            itemWidth = 23;
        }
        itemWidth += item.drop && !menu ? 9 : 0;
        if (x > margin && x + itemWidth > width) {
            x = margin;
            y += itemHeight;
        }
        placed.bounds = {x, y, x + itemWidth, y + itemHeight};
        x += itemWidth + space;
    }
}

} // namespace

bool IsActionBar(const Component& component)
{
    return component.Is(L"TCustomActionBar");
}

bool IsRibbonPage(const Component& component)
{
    return component.Is(L"TCustomRibbonPage") && component.parent && component.parent->Is(L"TCustomRibbon");
}

std::wstring WithoutKeys(const std::wstring& caption)
{
    std::wstring result;
    for (size_t i = 0; i < caption.size(); ++i) {
        if (caption[i] == L'&' && (i + 1 >= caption.size() || caption[++i] == L'\0')) {
            break;
        }
        result += caption[i];
    }
    return result;
}

std::vector<std::wstring> LargeLines(const std::wstring& caption, const std::function<int(const std::wstring&)>& width)
{
    std::vector<std::wstring> best{caption};
    int least = width(caption);
    for (size_t at = caption.find(L' '); at != std::wstring::npos; at = caption.find(L' ', at + 1)) {
        std::vector<std::wstring> lines{caption.substr(0, at), caption.substr(at + 1)};
        if (const int widest = std::max(width(lines[0]), width(lines[1])); widest < least) {
            least = widest;
            best  = std::move(lines);
        }
    }
    return best;
}

std::vector<ActionItem> ItemsOf(const Component& bar)
{
    std::vector<ActionItem> result;
    const Source source = IsActionBar(bar) ? SourceOf(bar) : Source();
    const dfm::Property* items = source.item ? source.item->Find(L"Items") : nullptr;
    if (!items) {
        return result;
    }
    for (size_t i = 0; i < items->value.items.size(); ++i) {
        result.push_back(Read(bar, source, i)); // also what is not visible, as C++Builder does
    }
    return result;
}

std::vector<PlacedItem> PlaceItems(const Component& bar, int width, const MeasureItem& measure)
{
    std::vector<PlacedItem> items;
    for (ActionItem& item : ItemsOf(bar)) {
        items.push_back({std::move(item), {}});
    }
    if (bar.Is(L"TRibbonApplicationMenuBar")) {
        items.resize(std::min<size_t>(items.size(), 1)); // the round button
        for (PlacedItem& placed : items) {
            placed.bounds = {0, 0, 44, 44};
        }
    } else if (bar.Is(L"TCustomRibbonQuickAccessToolbar")) {
        int x = 0;
        for (PlacedItem& placed : items) {
            placed.item.caption.clear();
            placed.bounds = {x, 1, x + kIconOnly, 1 + kRowHeight};
            x += kIconOnly;
        }
    } else if (bar.Is(L"TCustomRibbonGroup")) {
        PlaceInGroup(bar, items, measure);
    } else {
        PlaceInBar(bar, items, width, measure);
    }
    return items;
}

int WidthOf(const Component& bar, const std::vector<PlacedItem>& items)
{
    LONG right = 0;
    for (const PlacedItem& placed : items) {
        right = std::max(right, placed.bounds.right);
    }
    if (bar.Is(L"TCustomRibbonQuickAccessToolbar")) {
        return static_cast<int>(right) + 27; // the button for more
    }
    return items.empty() ? static_cast<int>(bar.Integer(L"Width", 100)) : static_cast<int>(right) + kEdge;
}

std::vector<RibbonTab> TabsOf(const Component& ribbon)
{
    std::vector<RibbonTab> tabs;
    const dfm::Property* stored = ribbon.Find(L"Tabs");
    if (!stored) {
        return tabs;
    }
    for (const dfm::Item& item : stored->value.items) {
        if (!BooleanIn(item, L"Visible", true)) {
            continue;
        }
        const dfm::Property* caption = item.Find(L"Caption");
        const std::wstring page = NameIn(item, L"Page");
        const auto child = std::ranges::find_if(ribbon.children, [&page](const auto& other) {
            return !page.empty() && EqualNoCase(other->name, page);
        });
        tabs.push_back({caption ? WithoutKeys(caption->value.text) : L"", child != ribbon.children.end() ? child->get() : nullptr});
    }
    return tabs;
}

std::vector<const Component*> GroupsOf(const Component& page)
{
    std::vector<const Component*> groups;
    for (const auto& child : page.children) {
        if (child->Is(L"TCustomRibbonGroup")) {
            groups.push_back(child.get());
        }
    }
    std::ranges::stable_sort(groups, {}, [](const Component* group) { return group->Integer(L"GroupIndex", 0); });
    return groups;
}

} // namespace form
