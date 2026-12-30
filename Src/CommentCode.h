#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "CodeStyles.h"

/// Comments code out and in again. All places are bytes from the start of the text.
namespace comments {

/// What is selected; empty for the caret.
struct Range {
    size_t begin = 0;
    size_t end = 0;
};

struct Edit {
    size_t at = 0;
    size_t removed = 0;
    std::string inserted;
};

struct Result {
    std::vector<Edit> edits; ///< In order, without overlaps.
    std::wstring problem;    ///< Why there are none; empty if there is just nothing to do.
};

/// Whether the language has comments for single lines, or for a part of the text.
bool HasLine(Language language);
bool HasBlock(Language language);

/// Comments out the lines of the ranges, or takes the marks away if all of these lines have them. Empty
/// lines stay as they are.
Result ToggleLines(Language language, std::string_view text, const std::vector<Range>& ranges);
/// Puts each range in a comment, without the white space around it. A single caret stands for its line.
Result AddBlock(Language language, std::string_view text, const std::vector<Range>& ranges);
/// Takes the marks away from all block comments that the ranges touch.
Result RemoveBlock(Language language, std::string_view text, const std::vector<Range>& ranges);

/// Where a place is after the edits. One where something is inserted stays before it or goes after it.
size_t Moved(size_t position, const std::vector<Edit>& edits, bool after);

} // namespace comments
