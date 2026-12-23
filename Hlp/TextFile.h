#pragma once

#include <windows.h>

#include <filesystem>
#include <string>
#include <string_view>

enum class LineEnds { CrLf, Lf, Cr, Mixed };

/// Where something is in a text.
struct TextPosition {
    size_t line = 0;   ///< From 0.
    size_t column = 0; ///< From 0, in UTF-16 units.
    size_t length = 0; ///< Likewise.
};

/// A text file as UTF-8, with what is needed to write it back the way it was.
struct TextFile {
    std::string text;       ///< UTF-8, without a byte order mark.
    UINT codePage = CP_UTF8; ///< Of the file: CP_UTF8, 1200 or 1201 for UTF-16 LE or BE, or the ANSI code page.
    bool byteOrderMark = false;
    LineEnds lineEnds = LineEnds::CrLf;
    std::wstring error;     ///< Why there is no text; empty if there is one.
};

/// Reads a text file. Without a byte order mark it is UTF-8 if it is valid as such, otherwise it
/// has the ANSI code page of the system, as C++Builder writes it. A binary file is an error.
TextFile ReadTextFile(const std::filesystem::path& file);
/// Likewise for the content of a file.
TextFile DecodeTextFile(std::string bytes);

std::string ToUtf8(std::wstring_view text);
std::wstring FromUtf8(std::string_view text);

/// Such as "UTF-8 with BOM" or "ANSI (1252)".
std::wstring EncodingName(const TextFile& file);
