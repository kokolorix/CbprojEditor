#pragma once

#include <windows.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "ActionBars.h"
#include "FormModel.h"

/// Where the components of a form are, as the VCL would place them. All sizes are in the pixels of the
/// form, before any scaling.
namespace form {

constexpr int kFrameWidth  = 16; ///< What a form with Width and Height has more than its client area.
constexpr int kFrameHeight = 39;

/// Which page of a page control is shown, if it is not the one that the form names.
using Pages = std::map<std::vector<std::wstring>, std::wstring>;

struct Box {
    const Component* component = nullptr;
    RECT bounds{};  ///< From the corner of the form's client area.
    RECT client{};  ///< Where its children are placed, without a border.
    RECT visible{}; ///< The part of the bounds that its parents do not cut off.
    bool icon = false; ///< Not visual, with the name below.
};

/// Something on a bar of an action manager.
struct ActionBox {
    ActionItem item;
    const Component* bar = nullptr;
    RECT bounds{};  ///< From the corner of the form's client area.
    RECT visible{};
};

/// From where a control follows its anchors. The VCL keeps that until the control itself is placed. So one that
/// has met its smallest size is back at its place when the parent is as large as before.
struct Anchoring {
    RECT origin{};
    SIZE parent{};     ///< The size of its parent then.
    RECT last{};       ///< What it has become. If the file has another place now, this one does not count any more.
    SIZE lastParent{};
};
using Anchorings = std::map<std::vector<std::wstring>, Anchoring>; ///< By Model::PathOf().

/// The size that a component can have; 0 where there is no limit.
struct Limits {
    SIZE smallest{};
    SIZE largest{};

    SIZE Clamp(SIZE size) const;
};

class Layout {
public:
    /// The width of a text in the font of the component, and the height of a line.
    using Measure = std::function<SIZE(const Component& component, const std::wstring& text)>;

    /// What is different from the file.
    struct Moved {
        std::map<const Component*, RECT> places; ///< In their parents; for the form its client area.
        const Layout* from = nullptr;            ///< How it was before, for the anchors of the others.
        const Anchorings* anchorings = nullptr;
    };

    Layout() = default;
    /// @param all  Also the pages that are behind, without a visible part.
    Layout(const Model& model, const Pages& pages, const Measure& measure, const Moved& moved = {}, bool all = false);

    /// nullptr if it is not shown, such as a menu item or a control on a page behind.
    const Box* Find(const Component* component) const;
    /// From the back to the front.
    const std::vector<Box>& Boxes() const { return boxes_; }
    /// Without those that are not visual.
    void DropIcons();
    /// The bounds in the parent.
    RECT InParent(const Component& component) const;
    /// From its constraints and those of what is in it; for the form those of its client area.
    Limits LimitsOf(const Component& component) const;
    /// Whether the size of the parent, and nothing else, decides about its place.
    bool FollowsParent(const Component& component) const;
    /// From where the control follows the parent, see Anchoring.
    Anchoring AnchoringOf(const Component& component, const Anchorings* anchorings) const;
    /// What is at the point; the form itself if it is nothing else.
    const Component* At(POINT point) const;
    SIZE Client() const { return client_; }
    /// On the bars that are shown.
    const std::vector<ActionBox>& Actions() const { return actions_; }
    /// The item at the point, unless a control covers it; nullptr if there is none.
    const ActionBox* ActionAt(POINT point) const;
    /// The one that a selection means.
    const ActionBox* FindAction(const Component& manager, const std::vector<std::pair<std::wstring, size_t>>& path) const;
    /// The tabs of a page control or a ribbon, which belong to its pages in their order.
    std::vector<std::pair<const Component*, RECT>> Tabs(const Component& pageControl) const;
    /// The page of a page control that is shown; nullptr if it has none.
    const Component* ActivePage(const Component& pageControl) const;
    /// The menu that the form shows, or nullptr.
    const Component* Menu() const { return menu_; }

private:
    void PlaceInRibbon(const Component& parent, const RECT& client, std::map<const Component*, RECT>& places);
    /// Also the controls in it.
    void PlaceActions(const Component& bar, const RECT& client, const RECT& visible, std::map<const Component*, RECT>& places);
    void Place(const Component& parent, const RECT& client, const RECT& visible);
    /// The control in a parent that has another size now.
    RECT Anchored(const Component& child, const RECT& client) const;
    RECT ClientOf(const Component& component, const RECT& bounds) const;
    RECT AlignArea(const Component& component, const RECT& client) const;
    void PlaceToolButtons(const Component& toolbar, const RECT& client, std::map<const Component*, RECT>& places) const;

    const Pages* pages_ = nullptr;
    Measure measure_;
    Moved moved_; ///< Only its places outlast the constructor.
    bool all_ = false;
    std::vector<Box> boxes_;
    std::vector<ActionBox> actions_;
    std::map<const Component*, size_t> index_;
    SIZE client_{};
    const Component* menu_ = nullptr;
};

/// A page control or a ribbon.
bool HasPages(const Component& component);
/// A page that only its parent shows, when it is the active one.
bool IsPage(const Component& component);
/// The value of Align, such as "alTop"; for some classes it is not alNone if it is not set.
std::wstring AlignOf(const Component& component);
/// The Caption or that of the action.
std::wstring CaptionOf(const Component& component);
/// The component that a property names, such as Images; nullptr if it is not on the form.
const Component* Reference(const Component& component, std::wstring_view property);
/// Whether the component is drawn as an icon, and how large that is.
constexpr int kIconSize = 28;

} // namespace form
