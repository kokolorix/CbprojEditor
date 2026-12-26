#pragma once

#include <windows.h>

#include <filesystem>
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

/// The code page of a text without the need to decode it. Letters beyond ASCII only count as UTF-8 if
/// the text has such already or a byte order mark, as C++Builder reads the file as ANSI otherwise.
UINT CodePageOf(std::string_view bytes);

/// Throws xml::Error if the code page does not have a character.
std::string Encode(const std::wstring& text, UINT codePage);
std::wstring Decode(std::string_view text, UINT codePage);

/// Throws xml::Error if the text is in UTF-16.
void CheckEditable(const std::filesystem::path& file, std::string_view bytes);

} // namespace cpp
