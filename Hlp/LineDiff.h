#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

/// Lines that were replaced by other ones. One of the numbers can be 0: then lines were only added or removed.
struct LineChange {
    size_t before = 0; ///< The first line, from 0.
    size_t beforeCount = 0;
    size_t after = 0;  ///< Likewise in the new text; with a count of 0 the line that follows what was removed.
    size_t afterCount = 0;

    bool operator==(const LineChange&) const = default;
};

/// What makes one text out of the other, line by line, in their order. The lines end with '\n'; what follows the last one
/// is a line as well. Where too much differs, everything there counts as changed.
std::vector<LineChange> CompareLines(std::string_view before, std::string_view after);
