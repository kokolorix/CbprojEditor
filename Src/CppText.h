#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

/// C++ as text, in any encoding that has ASCII as its first half.
namespace cpp {

/// Letters beyond ASCII count, whatever the encoding is.
bool IsWord(char c);

enum class Part { Code, Comment, String, Directive };

/// Splits C++ into its parts and passes them on in order. A directive goes to the end of its line,
/// with the strings in it but without a comment.
void ForEachPart(std::string_view text, const std::function<void(Part, std::string_view)>& take);

/// The text with spaces in place of everything that is not code, so that all places stay the same.
std::string Masked(std::string_view text);

struct Token {
    std::string_view text;
    size_t at = 0;
    size_t End() const { return at + text.size(); }
};

/// The words and single characters of code, but "::" and "->" as one.
std::vector<Token> Tokens(std::string_view code);

} // namespace cpp
