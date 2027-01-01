#pragma once

#include <windows.h>

#include <filesystem>
#include <optional>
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
    bool chosen = false;    ///< By the user, see ChooseCodePage().
    LineEnds lineEnds = LineEnds::CrLf;
    std::wstring error;     ///< Why there is no text; empty if there is one.
};

/// The code page that the user has chosen for a file, or nothing to find it out from the content again. It is known
/// until the program ends, to all threads.
void ChooseCodePage(const std::filesystem::path& file, std::optional<UINT> codePage);
std::optional<UINT> ChosenCodePage(const std::filesystem::path& file);

/// Reads a text file. Unless the user has chosen something else, it is UTF-8 without a byte order mark if it is valid
/// as such, otherwise it has the ANSI code page of the system, as C++Builder writes it. A binary file is an error.
TextFile ReadTextFile(const std::filesystem::path& file);
/// Likewise for the content of a file, such as one that is not saved yet.
TextFile DecodeTextFile(const std::filesystem::path& file, std::string bytes);
/// Likewise for a content that has nothing to do with what the user has chosen.
TextFile DecodeTextFile(std::string bytes);
/// The content in this code page, with or without its byte order mark.
TextFile DecodeTextFile(std::string bytes, UINT codePage);
/// The bytes for a text in UTF-8, with the code page and the byte order mark of the file. A character
/// that the code page does not have becomes a question mark, see Encodable().
std::string EncodeTextFile(std::string_view text, const TextFile& file);
/// The text with a question mark for each character that the code page does not have.
std::string Encodable(std::string_view text, UINT codePage);

/// Reads the bytes as they are. Returns the reason if that fails, otherwise an empty string.
std::wstring ReadFileBytes(const std::filesystem::path& file, std::string& bytes);
/// Replaces the file, or makes a new one, in one step, so that it is never half written. The new bytes are written next to
/// it first. Returns the reason if that fails, otherwise an empty string; the file is then as it was.
std::wstring WriteFileBytes(const std::filesystem::path& file, std::string_view bytes);

bool IsUtf8(std::string_view bytes);
std::string ToUtf8(std::wstring_view text);
std::wstring FromUtf8(std::string_view text);

/// Such as "UTF-8 with BOM" or "ANSI (1252)".
std::wstring EncodingName(const TextFile& file);
