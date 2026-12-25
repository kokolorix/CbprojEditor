#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <vector>

#include "FormLayout.h"
#include "FormModel.h"

/// The guidelines of the designer: where a control lines up with others while the mouse moves it, sizes it or
/// draws a new one. Lines, distances and priorities are those of C++Builder. All places are in the pixels of the
/// form, from the corner of its client area.
namespace form {

struct Guideline {
    enum class Kind {
        Edge,     ///< The same edge of two controls.
        Baseline, ///< Their texts are on one line.
        Margin,   ///< The distance is that of their margins.
        Padding   ///< Likewise to the edge of the parent.
    };
    Kind kind = Kind::Edge;
    bool vertical = false;
    bool end = false; ///< It marks a right or a lower edge, so it is just before that place.
    LONG at = 0;
    LONG from = 0;
    LONG to = 0;
    bool operator==(const Guideline&) const = default;
};

class Guidelines {
public:
    enum Edge { kLeft = 1, kTop = 2, kRight = 4, kBottom = 8, kAll = 15 };

    struct FontSize {
        int height = 0;
        int ascent = 0;
    };
    using Measure = std::function<FontSize(const Component& component)>;

    /// Notes where the other controls are.
    ///
    /// @param parent   Of what is moved.
    /// @param moved    These do not count, nor does anything in them.
    /// @param control  The one whose edges are meant; nullptr for a new one.
    Guidelines(const Layout& layout, const Component& parent, const Components& moved, const Component* control,
               const Measure& measure);

    /// How far to move the edges so that they meet the best line that is near; nothing if none is.
    ///
    /// @param vertical  Up or down, instead of left or right.
    std::optional<LONG> Shift(const RECT& box, int edges, bool vertical) const;
    /// The lines that these edges are on.
    std::vector<Guideline> Find(const RECT& box, int edges) const;

private:
    struct Item {
        RECT bounds{};
        RECT margins{};
        std::optional<LONG> baseline;
    };
    /// How far a line is from one of the edges.
    struct Match {
        Guideline line;
        LONG shift = 0;
    };

    std::vector<Match> Near(const RECT& box, int edges, bool vertical, LONG reach) const;

    std::vector<Item> items_;
    RECT client_{};  ///< Of the parent.
    RECT padding_{}; ///< Negative on a side that has none.
    RECT margins_{};
    std::optional<LONG> baseline_; ///< From the upper edge.
};

} // namespace form
