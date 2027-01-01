#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ClaudeClient.h"
#include "Continuation.h"
#include "LineDiff.h"

/// The change that Claude suggests next, judging by what the user has just changed, such as the other names in a line that
/// was copied. All texts are in UTF-8.
namespace nextedit {

/// Lines that take the place of others. Either can be none, but not both.
struct Edit {
    size_t line = 0;  ///< The first one, from 0. With a count of 0 the new ones come before it.
    size_t count = 0;
    std::vector<std::string> lines; ///< Without line ends.

    bool operator==(const Edit&) const = default;
};

/// What the user has changed lately: how the text was before that.
class Recent {
public:
    void Reset(std::string text);
    /// What differs now. Forgets the oldest changes if there are many.
    std::vector<LineChange> Changes(const std::string& text);
    const std::string& Before() const { return before_; }

private:
    std::string before_;
    std::optional<std::string> next_; ///< Takes its place later.
};

/// @param place    Where the user is, as for the code that follows there.
/// @param before   The text before the changes.
/// @param changes  What makes the text of the place out of it.
claude::Request RequestFor(const continuation::Place& place, std::string_view before, const std::vector<LineChange>& changes);

/// Only the lines that really change; nothing if there is no change, or none that makes sense, such as one that takes
/// back what the user did. The arguments are those of the request.
std::optional<Edit> EditOf(std::string_view answer, const continuation::Place& place, std::string_view before,
                           const std::vector<LineChange>& changes);

/// The same in bytes.
struct Replacement {
    size_t begin = 0;
    size_t end = 0;
    std::string text;
    size_t caret = 0; ///< At the end of the last new line, or where the lines were.
};
Replacement ReplacementFor(const Edit& edit, std::string_view text, std::string_view lineEnd);

/// The words that differ between two lines, each from its first byte to the one after the last.
using Spans = std::vector<std::pair<size_t, size_t>>;
std::pair<Spans, Spans> Differences(std::string_view before, std::string_view after);

} // namespace nextedit
