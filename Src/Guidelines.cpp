#include "Guidelines.h"

#include <algorithm>
#include <cstdlib>
#include <tuple>

#include "Project.h"

namespace form {
namespace {

constexpr LONG kReach = 8;       // from there on an edge moves to a line
constexpr LONG kMargin = 3;      // the defaults of the VCL
constexpr LONG kFormPadding = 5; // what C++Builder takes for a form without a padding

/// One direction of a rectangle.
struct Range {
    LONG from = 0;
    LONG to = 0;
};

Range Along(const RECT& rect, bool vertical)
{
    return vertical ? Range{rect.top, rect.bottom} : Range{rect.left, rect.right};
}

RECT MarginsOf(const Component& component) // also without AlignWithMargins
{
    const auto side = [&component](const wchar_t* name) { return static_cast<LONG>(component.Integer(name, kMargin)); };
    return {side(L"Margins.Left"), side(L"Margins.Top"), side(L"Margins.Right"), side(L"Margins.Bottom")};
}

RECT PaddingOf(const Component& component)
{
    const LONG standard = component.parent ? 0 : kFormPadding;
    const auto side = [&](const wchar_t* name) {
        const LONG value = static_cast<LONG>(component.Integer(name, 0));
        return value > 0 ? value : standard > 0 ? standard : -1;
    };
    return {side(L"Padding.Left"), side(L"Padding.Top"), side(L"Padding.Right"), side(L"Padding.Bottom")};
}

/// Where C++Builder sees the line of the text, from the upper edge; nothing for the classes without one.
std::optional<LONG> BaselineOf(const Component& component, LONG height, const Guidelines::Measure& measure)
{
    const auto is = [&component](const wchar_t* type) { return component.Is(type); };
    const auto name = [&component](const wchar_t* property, const wchar_t* value) {
        return EqualNoCase(component.Name(property), value);
    };
    const auto middle = [height](const Guidelines::FontSize& font) { return (height - font.height) / 2 + font.ascent; };
    if (is(L"TCustomButton") || is(L"TBitBtn") || is(L"TCustomCheckBox") || is(L"TRadioButton")) {
        return middle(measure(component));
    }
    if (is(L"TCustomEdit")) {
        return measure(component).ascent + (component.Boolean(L"Ctl3D", true) ? 4 : 3);
    }
    if (is(L"TCustomCombo")) {
        return measure(component).ascent + 4;
    }
    if (is(L"TCustomLabel")) {
        const Guidelines::FontSize font = measure(component);
        return name(L"Layout", L"tlCenter")   ? middle(font) + 1
               : name(L"Layout", L"tlBottom") ? height - font.height + font.ascent + 1
                                              : font.ascent + 1;
    }
    if (is(L"TCustomPanel") && component.Boolean(L"ShowCaption", true) && !CaptionOf(component).empty()) {
        const Guidelines::FontSize font = measure(component);
        return name(L"VerticalAlignment", L"taAlignTop")      ? font.ascent + 2
               : name(L"VerticalAlignment", L"taAlignBottom") ? height - font.height + font.ascent
                                                              : middle(font) + 1;
    }
    return std::nullopt;
}

} // namespace

Guidelines::Guidelines(const Layout& layout, const Component& parent, const Components& moved, const Component* control,
                       const Measure& measure)
    : margins_{kMargin, kMargin, kMargin, kMargin}
{
    for (const Box& box : layout.Boxes()) {
        const Component& component = *box.component;
        if (&component == &parent) {
            client_  = box.client;
            padding_ = PaddingOf(component);
        }
        const LONG height = box.bounds.bottom - box.bounds.top;
        if (&component == control) {
            margins_  = MarginsOf(component);
            baseline_ = BaselineOf(component, height, measure);
        }
        bool other = component.parent && !box.icon && !IsRectEmpty(&box.visible);
        for (const Component* at = &component; at && other; at = at->parent) {
            other = std::ranges::find(moved, at) == moved.end();
        }
        if (other) {
            Item item{box.bounds, MarginsOf(component), BaselineOf(component, height, measure)};
            if (item.baseline) {
                *item.baseline += box.bounds.top;
            }
            items_.push_back(item);
        }
    }
}

/// All lines that are not further away from the edges.
std::vector<Guidelines::Match> Guidelines::Near(const RECT& box, int edges, bool vertical, LONG reach) const
{
    using Kind = Guideline::Kind;
    std::vector<Match> matches;
    // Lines of edges and texts run across this direction, those of distances along it.
    const auto add = [&](Kind kind, bool end, LONG edge, LONG target, LONG at, LONG from, LONG to) {
        if (std::abs(target - edge) <= reach) {
            const bool distance = kind == Kind::Margin || kind == Kind::Padding;
            matches.push_back({{kind, distance == vertical, end, at, from, to}, target - edge});
        }
    };
    const bool first  = edges & (vertical ? kTop : kLeft);
    const bool second = edges & (vertical ? kBottom : kRight);
    const Range own         = Along(box, vertical);
    const Range across      = Along(box, !vertical);
    const Range margin      = Along(margins_, vertical);
    const Range marginCross = Along(margins_, !vertical);

    for (const Item& item : items_) {
        const Range other      = Along(item.bounds, vertical);
        const Range otherCross = Along(item.bounds, !vertical);
        const Range space      = Along(item.margins, vertical);
        const Range spaceCross = Along(item.margins, !vertical);
        const LONG from = std::min(across.from, otherCross.from);
        const LONG to   = std::max(across.to, otherCross.to);
        if (first) {
            add(Kind::Edge, false, own.from, other.from, other.from, from, to);
        }
        if (second) {
            add(Kind::Edge, true, own.to, other.to, other.to, from, to);
        }
        if (vertical && item.baseline && baseline_ && edges == kAll) {
            add(Kind::Baseline, false, own.from + *baseline_, *item.baseline, *item.baseline, from, to);
        }
        // A distance is one only between controls beside each other that do not overlap.
        if (across.from - marginCross.from > otherCross.to + spaceCross.to ||
            across.to + marginCross.to < otherCross.from - spaceCross.from) {
            continue;
        }
        const LONG middle = (std::max(across.from, otherCross.from) + std::min(across.to, otherCross.to)) / 2;
        if (first && own.from >= other.to) {
            add(Kind::Margin, false, own.from, other.to + space.to + margin.from, middle, other.to, own.from);
        }
        if (second && own.to <= other.from) {
            add(Kind::Margin, false, own.to, other.from - space.from - margin.to, middle, own.to, other.from);
        }
    }
    const Range client  = Along(client_, vertical);
    const Range padding = Along(padding_, vertical);
    const LONG middle   = (across.from + across.to) / 2;
    if (first && padding.from >= 0 && own.from >= client.from + margin.from) {
        add(Kind::Padding, false, own.from, client.from + padding.from + margin.from, middle, client.from, own.from);
    }
    if (second && padding.to >= 0 && own.to <= client.to - margin.to) {
        add(Kind::Padding, false, own.to, client.to - padding.to - margin.to, middle, own.to, client.to);
    }
    return matches;
}

std::optional<LONG> Guidelines::Shift(const RECT& box, int edges, bool vertical) const
{
    // As in C++Builder a distance goes first, then the text, then an edge, even if that is nearer.
    const auto rank = [](const Match& match) {
        const Guideline::Kind kind = match.line.kind;
        return std::tuple(kind == Guideline::Kind::Edge ? 2 : kind == Guideline::Kind::Baseline ? 1 : 0,
                          std::abs(match.shift), match.shift);
    };
    const std::vector<Match> matches = Near(box, edges, vertical, kReach);
    const auto best = std::ranges::min_element(matches, {}, rank);
    return best != matches.end() ? std::optional(best->shift) : std::nullopt;
}

std::vector<Guideline> Guidelines::Find(const RECT& box, int edges) const
{
    std::vector<Guideline> lines;
    for (const bool vertical : {false, true}) {
        for (const Match& match : Near(box, edges, vertical, 0)) {
            if (std::ranges::find(lines, match.line) == lines.end()) {
                lines.push_back(match.line);
            }
        }
    }
    return lines;
}

} // namespace form
