#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "FormModel.h"

/// Ribbons, toolbars and menu bars that show the actions of an action manager. The form stores what is on them
/// in ActionBars of the manager, and the bars are empty themselves.
namespace form {

/// A button or something else on such a bar.
struct ActionItem {
    enum class Kind { Button, Check, Radio, Text, Separator, Combo, Control };

    const dfm::Item* item = nullptr;
    const Component* manager = nullptr;
    std::vector<std::pair<std::wstring, size_t>> path; ///< In the manager, as in Selection::items.
    const Component* action = nullptr;  ///< nullptr if it has none, or one of another form.
    const Component* control = nullptr; ///< The one that it contains.
    const Component* images = nullptr;
    long long image = -1;
    Kind kind = Kind::Button;
    std::wstring caption; ///< Without the signs for the keys; empty if it is not shown.
    std::wstring label;   ///< The caption with those signs.
    bool large = false;
    bool drop = false;    ///< With an arrow for a menu.
    bool split = false;   ///< Likewise, as a button of its own.
    bool checked = false;
    bool enabled = true;
    bool newColumn = false;
    bool newRow = false;
    int width = 0;        ///< That it asks for.
    int labelWidth = -1;
};

struct PlacedItem {
    ActionItem item;
    RECT bounds{}; ///< In the client area of the bar.
};

/// One of the tabs of a ribbon.
struct RibbonTab {
    std::wstring caption;
    const Component* page = nullptr;
};

using MeasureItem = std::function<SIZE(const Component& component, const std::wstring& text)>;

constexpr int kRibbonHeight     = 143;
constexpr int kRibbonHeader     = 50; ///< Title and tabs of a ribbon.
constexpr int kRibbonTitle      = 25;
constexpr int kRibbonFirstTab   = 48; ///< After the round button.
constexpr int kRibbonGroupTop   = 3;
constexpr int kRibbonGroupBelow = 18; ///< The caption of a group.

/// Whether an action manager says what is on the component: a ribbon group, a toolbar or a menu bar.
bool IsActionBar(const Component& component);
/// A page of a ribbon in it.
bool IsRibbonPage(const Component& component);

/// What is on a bar, in its order.
std::vector<ActionItem> ItemsOf(const Component& bar);
/// Likewise with the places that the VCL gives them.
///
/// @param width  Of the bar, unless it is a group of a ribbon, which is as wide as its items.
std::vector<PlacedItem> PlaceItems(const Component& bar, int width, const MeasureItem& measure);
/// How wide its items make a ribbon group or the quick access toolbar.
int WidthOf(const Component& bar, const std::vector<PlacedItem>& items);

/// Those that are visible.
std::vector<RibbonTab> TabsOf(const Component& ribbon);
/// The groups of a page from left to right.
std::vector<const Component*> GroupsOf(const Component& page);

/// The caption of a large button in one or two lines, as short as possible.
std::vector<std::wstring> LargeLines(const std::wstring& caption, const std::function<int(const std::wstring&)>& width);
/// "&Open && close" is shown as "Open & close".
std::wstring WithoutKeys(const std::wstring& caption);

} // namespace form
