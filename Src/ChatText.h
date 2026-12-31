#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

/// What the chat gets from a file.
namespace chat {

struct Excerpt {
    std::filesystem::path file;
    std::string name;  ///< Of the function, such as "TForm1::Button1Click(TObject*)"; empty for something else.
    std::string text;  ///< In UTF-8, with any line ends.
    size_t first = 0;  ///< The lines, from 1; 0 for the whole file.
    size_t last = 0;
};

/// As Markdown: the name of the file without its folder, the lines, and the text as a block of code. In UTF-8 with LF.
std::string Format(const Excerpt& excerpt);

/// The script that puts a text at the end of what is in the input field of the page, as if it was pasted. It sends
/// nothing. Its result is "done", "wait" if there is no such field (yet), or "failed".
std::wstring InsertScript(std::string_view text);

} // namespace chat
