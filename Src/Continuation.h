#pragma once

#include <string>
#include <string_view>

#include "ClaudeClient.h"

/// How Claude continues the code at the caret. All texts are in UTF-8.
namespace continuation {

/// What Claude gets to see.
struct Place {
    std::string name;     ///< Of the file, without its folder.
    std::string_view text;
    size_t caret = 0;
    std::string otherName; ///< Of the header for a source; empty if there is none.
    std::string other;     ///< Its text.
};
claude::Request RequestFor(const Place& place);

/// The code to insert, with "\n" between the lines; empty if there is none.
///
/// @param text    Of the file, with the caret where it was asked for.
/// @param cutOff  The answer ends anywhere, so its last line does not count.
std::string CodeOf(std::string_view answer, bool cutOff, std::string_view text, size_t caret);

/// Whole lines at the beginning of a text, as many as fit in that many bytes.
std::string_view FirstLines(std::string_view text, size_t most);

} // namespace continuation
