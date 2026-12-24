#include "Unit.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <optional>
#include <regex>

#include "Project.h"
#include "TextFile.h"
#include "Xml.h"

namespace fs = std::filesystem;

namespace {

bool IsDigit(char c)
{
    return c >= '0' && c <= '9';
}

/// Letters beyond ASCII count, whatever the encoding is.
bool IsWord(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || IsDigit(c) || c == '_' ||
           static_cast<unsigned char>(c) >= 0x80;
}

char Lower(char c)
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

size_t FindNoCase(std::string_view text, std::string_view what)
{
    const auto found = std::ranges::search(text, what, [](char a, char b) { return Lower(a) == Lower(b); });
    return what.empty() || found.empty() ? std::string_view::npos : static_cast<size_t>(found.begin() - text.begin());
}

bool StartsWithNoCase(std::string_view text, std::string_view start)
{
    return text.size() >= start.size() &&
           std::ranges::equal(text.substr(0, start.size()), start, {}, Lower, Lower);
}

bool IsForm(const fs::path& file)
{
    const std::wstring extension = file.extension().wstring();
    return EqualNoCase(extension, L".dfm") || EqualNoCase(extension, L".fmx");
}

// --- Encoding ---

/// The code page of a text without the need to decode it. Letters beyond ASCII only count as UTF-8 if
/// the text has such already or a byte order mark, as C++Builder reads the file as ANSI otherwise.
UINT CodePageOf(std::string_view bytes)
{
    const bool ascii = std::ranges::none_of(bytes, [](char c) { return static_cast<unsigned char>(c) >= 0x80; });
    return !ascii && IsUtf8(bytes) ? CP_UTF8 : GetACP();
}

std::string Encode(const std::wstring& text, UINT codePage)
{
    if (codePage == CP_UTF8) {
        return ToUtf8(text);
    }
    const int length = static_cast<int>(text.size());
    BOOL lost = FALSE;
    std::string result(static_cast<size_t>(WideCharToMultiByte(codePage, WC_NO_BEST_FIT_CHARS, text.data(), length,
                                                               nullptr, 0, nullptr, &lost)),
                       '\0');
    if (lost) {
        throw xml::Error(L"\"" + text + L"\" has characters that the encoding of the source files does not have.");
    }
    WideCharToMultiByte(codePage, 0, text.data(), length, result.data(), static_cast<int>(result.size()), nullptr,
                        nullptr);
    return result;
}

std::wstring Decode(std::string_view text, UINT codePage)
{
    const int length = static_cast<int>(text.size());
    std::wstring result(static_cast<size_t>(MultiByteToWideChar(codePage, 0, text.data(), length, nullptr, 0)), L'\0');
    MultiByteToWideChar(codePage, 0, text.data(), length, result.data(), static_cast<int>(result.size()));
    return result;
}

void CheckEditable(const fs::path& file, std::string_view bytes)
{
    if (bytes.starts_with("\xFF\xFE") || bytes.starts_with("\xFE\xFF")) {
        throw xml::Error(file.wstring() + L" is in UTF-16, which cannot be changed.");
    }
}

// --- C++ ---

enum class Part { Code, Comment, String, Directive };

/// Splits C++ into its parts and passes them on in order. A directive goes to the end of its line,
/// with the strings in it but without a comment.
void ForEachPart(std::string_view text, const std::function<void(Part, std::string_view)>& take)
{
    size_t start = 0;
    size_t at = 0;
    Part part = Part::Code;
    bool lineStart = true;
    const auto flush = [&](size_t end) {
        if (end > start) {
            take(part, text.substr(start, end - start));
        }
        start = end;
    };
    const auto pass = [&](Part other, size_t end) {
        const Part before = part;
        flush(at);
        part = other;
        at = std::min(end, text.size());
        flush(at);
        part = before;
    };
    while (at < text.size()) {
        const char c = text[at];
        const std::string_view rest = text.substr(at);
        if (rest.starts_with("//")) {
            size_t end = at;
            do { // a backslash at the end continues it
                end = text.find('\n', end + 1);
            } while (end != std::string_view::npos &&
                     (text[end - 1] == '\\' || (text[end - 1] == '\r' && text[end - 2] == '\\')));
            pass(Part::Comment, end);
        } else if (rest.starts_with("/*")) {
            const size_t end = text.find("*/", at + 2);
            pass(Part::Comment, end == std::string_view::npos ? end : end + 2);
        } else if (c == '\n') {
            const bool continued = at > 0 && (text[at - 1] == '\\' || (at > 1 && text[at - 1] == '\r' && text[at - 2] == '\\'));
            ++at;
            if (part == Part::Directive && !continued) {
                flush(at);
                part = Part::Code;
            }
            lineStart = true;
        } else if (c == '#' && lineStart && part == Part::Code) {
            flush(at);
            part = Part::Directive;
            ++at;
        } else if (part == Part::Directive) {
            // An apostrophe in #error is no character.
            const size_t end = c == '"' ? text.find_first_of("\"\n", at + 1) : at;
            at = end == std::string_view::npos ? text.size() : text[end] == '\n' ? end : end + 1;
        } else if (c == '"' && at > 0 && text[at - 1] == 'R' &&
                   (at < 2 || !IsWord(text[at - 2]) || std::string_view("uUL8").find(text[at - 2]) != std::string_view::npos)) {
            const size_t open = text.find('(', at);
            const std::string close = open == std::string_view::npos
                                          ? std::string()
                                          : ")" + std::string(text.substr(at + 1, open - at - 1)) + "\"";
            const size_t end = close.empty() ? close.npos : text.find(close, open);
            pass(Part::String, end == std::string_view::npos ? end : end + close.size());
        } else if (c == '"' || (c == '\'' && !(at > 0 && IsDigit(text[at - 1])))) {
            size_t end = at + 1;
            while (end < text.size() && text[end] != c && text[end] != '\n') {
                end += text[end] == '\\' ? 2 : 1;
            }
            pass(Part::String, end + 1);
            lineStart = false;
        } else {
            lineStart = lineStart && (c == ' ' || c == '\t' || c == '\r');
            ++at;
        }
    }
    flush(at);
}

using Words = std::map<std::string, std::string, std::less<>>;

/// The stem of the unit's files in the encoding of the text.
struct Stem {
    std::string from;
    std::string to;
};

/// Whether a text starts with the name of a file of the unit, such as "Window.cpp".
bool IsUnitFile(std::string_view text, const std::string& stem)
{
    if (!StartsWithNoCase(text, stem) || text.size() <= stem.size() || text[stem.size()] != '.') {
        return false;
    }
    for (const std::string_view extension : {".cpp", ".hpp", ".h", ".dfm", ".fmx", ".obj"}) {
        const std::string_view rest = text.substr(stem.size());
        if (StartsWithNoCase(rest, extension) && (rest.size() == extension.size() || !IsWord(rest[extension.size()]))) {
            return true;
        }
    }
    return false;
}

/// Replaces whole words, and the stem of the unit's file names if it is given.
void Rename(std::string& result, std::string_view text, const Words& words, const Stem* stem)
{
    size_t at = 0;
    while (at < text.size()) {
        // With a folder before it, it is another file.
        const bool other = at > 0 && (IsWord(text[at - 1]) || text[at - 1] == '\\' || text[at - 1] == '/');
        if (stem && !other && IsUnitFile(text.substr(at), stem->from)) {
            result += stem->to;
            at += stem->from.size();
            continue;
        }
        if (!IsWord(text[at])) {
            result += text[at++];
            continue;
        }
        size_t end = at;
        while (end < text.size() && IsWord(text[end])) {
            ++end;
        }
        const std::string_view word = text.substr(at, end - at);
        const auto found = words.find(word);
        result += found != words.end() ? std::string_view(found->second) : word;
        at = end;
    }
}

std::string RenameSource(std::string_view text, const Words& words, const Stem& stem)
{
    std::string result;
    result.reserve(text.size() + 256);
    ForEachPart(text, [&](Part part, std::string_view piece) {
        switch (part) {
        case Part::String:
            result += piece;
            break;
        case Part::Code:
            Rename(result, piece, words, nullptr);
            break;
        default:
            Rename(result, piece, words, &stem);
        }
    });
    return result;
}

/// The code alone, with a space for each comment and string.
std::string CodeOnly(std::string_view text)
{
    std::string code;
    ForEachPart(text, [&code](Part part, std::string_view piece) {
        if (part == Part::Code) {
            code += piece;
        } else {
            code += ' ';
        }
    });
    return code;
}

/// The words and single characters of code.
std::vector<std::string_view> Tokens(std::string_view code)
{
    std::vector<std::string_view> tokens;
    for (size_t at = 0; at < code.size();) {
        size_t end = at;
        while (end < code.size() && IsWord(code[end])) {
            ++end;
        }
        end = std::max(end, at + 1);
        if (std::string_view(" \t\r\n\f").find(code[at]) == std::string_view::npos) {
            tokens.push_back(code.substr(at, end - at));
        }
        at = end;
    }
    return tokens;
}

/// The classes and structures defined in a text, without those inside of others.
std::vector<std::string> DefinedClasses(std::string_view text)
{
    const std::string code = CodeOnly(text);
    const std::vector<std::string_view> tokens = Tokens(code);
    std::vector<std::string> classes;
    std::vector<bool> braces; // whether each open one is that of a namespace or extern "C"
    const auto outside = [&braces] { return std::ranges::all_of(braces, std::identity()); };
    bool scope = false; // the next brace opens a namespace
    for (size_t i = 0; i < tokens.size(); ++i) {
        const std::string_view token = tokens[i];
        if (token == "{") {
            braces.push_back(scope);
            scope = false;
        } else if (token == "}") {
            if (!braces.empty()) {
                braces.pop_back();
            }
        } else if (token == ";" || token == "(") {
            scope = false;
        } else if (token == "namespace" || token == "extern") {
            scope = true;
        } else if ((token == "class" || token == "struct") && outside() && (i == 0 || tokens[i - 1] != "enum")) {
            std::string_view name;
            size_t at = i + 1;
            for (; at < tokens.size(); ++at) {
                if (tokens[at] == "__declspec" && at + 1 < tokens.size() && tokens[at + 1] == "(") {
                    while (at < tokens.size() && tokens[at] != ")") {
                        ++at;
                    }
                } else if (!IsWord(tokens[at].front())) {
                    break;
                } else if (tokens[at] != "final") {
                    name = tokens[at];
                }
            }
            if (at < tokens.size() && tokens[at] == ":") {
                while (at < tokens.size() && tokens[at] != "{" && tokens[at] != ";") {
                    ++at;
                }
            }
            if (at < tokens.size() && tokens[at] == "{" && !name.empty()) {
                if (std::ranges::find(classes, name) == classes.end()) {
                    classes.emplace_back(name);
                }
                scope = false;
                i = at - 1; // the brace comes next
            }
        }
    }
    return classes;
}

/// The name in "#ifndef X" and "#define X" at the start of a header; empty if it has none.
std::string IncludeGuard(std::string_view text)
{
    std::vector<std::string> first;
    ForEachPart(text, [&first](Part part, std::string_view piece) {
        if (first.size() < 2 && part == Part::Directive) {
            std::string line;
            for (const std::string_view token : Tokens(piece)) {
                line += (line.empty() ? "" : " ") + std::string(token);
            }
            if (!line.empty() && line != "# pragma once") {
                first.push_back(line);
            }
        }
    });
    constexpr std::string_view open = "# ifndef ";
    if (first.size() < 2 || !first[0].starts_with(open)) {
        return {};
    }
    std::string name = first[0].substr(open.size());
    return first[1] == "# define " + name ? name : std::string();
}

std::string Upper(std::string text)
{
    std::ranges::transform(text, text.begin(),
                           [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - ('a' - 'A')) : c; });
    return text;
}

/// A file name as a part of an identifier.
std::string AsWord(std::string name)
{
    std::ranges::replace_if(name, [](char c) { return !IsWord(c) || static_cast<unsigned char>(c) >= 0x80; }, '_');
    return name;
}

/// With another file name the guard has to be another one, too, or one of the headers would be skipped
/// where both are included.
std::string NewGuard(const std::string& guard, const Stem& stem)
{
    const std::string to = AsWord(stem.to);
    const size_t at = FindNoCase(guard, stem.from);
    if (at == std::string::npos) {
        return (IsDigit(to.front()) ? "_" : "") + to + "H";
    }
    const std::string result =
        guard.substr(0, at) + (Upper(guard) == guard ? Upper(to) : to) + guard.substr(at + stem.from.size());
    return (IsDigit(result.front()) ? "_" : "") + result;
}

// --- Forms ---

/// Where the data of a binary form starts; as a resource it follows a header.
size_t BinaryStart(std::string_view bytes)
{
    const size_t start = bytes.substr(0, 1024).find("TPF0");
    return start < 512 ? start : std::string_view::npos;
}

struct Range {
    size_t begin = 0;
    size_t end = 0;
};

/// The places of the class and the name in a binary form, each after a byte with its length.
std::optional<std::array<Range, 2>> BinaryNames(std::string_view bytes)
{
    size_t at = BinaryStart(bytes);
    if (at == std::string_view::npos) {
        return std::nullopt;
    }
    at += 4;
    // A flag, as an inherited form has it, comes before the class.
    if (at < bytes.size() && (static_cast<unsigned char>(bytes[at]) & 0xF0) == 0xF0) {
        ++at;
    }
    std::array<Range, 2> names;
    for (Range& name : names) {
        if (at >= bytes.size()) {
            return std::nullopt;
        }
        name = {at + 1, at + 1 + static_cast<unsigned char>(bytes[at])};
        at = name.end;
    }
    return at <= bytes.size() ? std::optional(names) : std::nullopt;
}

std::string RenameBinaryForm(const std::string& bytes, const unit::Unit& unit, const unit::Names& names)
{
    const std::array<Range, 2> places = *BinaryNames(bytes);
    const size_t start = BinaryStart(bytes);
    const auto counted = [](const std::string& text) { return static_cast<char>(text.size()) + text; };
    const std::string data = bytes.substr(start, places[0].begin - 1 - start) + counted(names.className) +
                             counted(names.Form()) + bytes.substr(places[1].end);
    if (start == 0) {
        return data;
    }
    // FF 0A 00, the class in capitals with a zero, 30 10 and the size of the data in four bytes.
    const std::string before = std::string("\xFF\x0A\x00", 3) + Upper(unit.className) + std::string("\0\x30\x10", 3);
    if (start != before.size() + 4 || !StartsWithNoCase(bytes, before)) {
        throw xml::Error(L"The form is in a binary format that is not known.");
    }
    std::string size;
    for (int shift = 0; shift < 32; shift += 8) {
        size += static_cast<char>(data.size() >> shift & 0xFF);
    }
    return std::string("\xFF\x0A\x00", 3) + Upper(names.className) + std::string("\0\x30\x10", 3) + size + data;
}

/// The first line, a caption that is still the name of the form, and references to the form or its
/// components from within.
std::string RenameTextForm(const std::string& text, const unit::Unit& unit, const unit::Names& names)
{
    const Words words{{unit.form, names.Form()}, {unit.className, names.className}};
    std::string result;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size() - 1) + 1;
        const std::string_view line = std::string_view(text).substr(at, end - at);
        const size_t indent = std::min(line.find_first_not_of(" \t"), line.size());
        const std::string caption = "Caption = '" + unit.form + "'";
        if (at == 0) {
            Rename(result, line, words, nullptr);
        } else if (indent == 2 && line.substr(indent).starts_with(caption) &&
                   line.find_first_not_of("\r\n", indent + caption.size()) == std::string_view::npos) {
            result += "  Caption = '" + names.Form() + "'";
            result += line.substr(indent + caption.size());
        } else if (const size_t place = line.find(" = " + unit.form + "."); place != std::string_view::npos &&
                   line.substr(0, place).find('\'') == std::string_view::npos) {
            result += line.substr(0, place + 3);
            result += names.Form();
            result += line.substr(place + 3 + unit.form.size());
        } else {
            result += line;
        }
        at = end;
    }
    return result;
}

// --- New files ---

// "$-" is a separator line, "$U" the unit, "$G" its include guard, "$C" the class, "$F" the form, "$B" the
// class it derives from and "$P" the class group.

constexpr char kFormHeader[] = R"($-

#ifndef $G
#define $G
$-
#include <System.Classes.hpp>
#include <Vcl.Controls.hpp>
#include <Vcl.StdCtrls.hpp>
#include <Vcl.Forms.hpp>
$-
class $C : public $B
{
__published:	// IDE-managed Components
private:	// User declarations
public:		// User declarations
	__fastcall $C(TComponent* Owner);
};
$-
extern PACKAGE $C *$F;
$-
#endif
)";

constexpr char kFormSource[] = R"($-

#include <vcl.h>
#pragma hdrstop

#include "$U.h"
$-
#pragma package(smart_init)
#pragma resource "*.dfm"
$C *$F;
$-
__fastcall $C::$C(TComponent* Owner)
	: $B(Owner)
{
}
$-
)";

constexpr char kForm[] = R"(object $F: $C
  Left = 0
  Top = 0
  Caption = '$F'
  ClientHeight = 441
  ClientWidth = 624
  Color = clBtnFace
  Font.Charset = DEFAULT_CHARSET
  Font.Color = clWindowText
  Font.Height = -12
  Font.Name = 'Segoe UI'
  Font.Style = []
  TextHeight = 15
end
)";

constexpr char kFrame[] = R"(object $F: $C
  Left = 0
  Top = 0
  Width = 640
  Height = 480
  TabOrder = 0
end
)";

constexpr char kDataModuleHeader[] = R"($-

#ifndef $G
#define $G
$-
#include <System.Classes.hpp>
$-
class $C : public $B
{
__published:	// IDE-managed Components
private:	// User declarations
public:		// User declarations
	__fastcall $C(TComponent* Owner);
};
$-
extern PACKAGE $C *$F;
$-
#endif
)";

constexpr char kDataModuleSource[] = R"($-

#pragma hdrstop

#include "$U.h"
$-
#pragma package(smart_init)
#pragma classgroup "$P"
#pragma resource "*.dfm"
$C *$F;
$-
__fastcall $C::$C(TComponent* Owner)
	: $B(Owner)
{
}
$-
)";

constexpr char kDataModule[] = R"(object $F: $C
  Height = 480
  Width = 640
end
)";

constexpr char kHeader[] = R"($-

#ifndef $G
#define $G
$-
#endif
)";

constexpr char kUnitSource[] = R"($-

#pragma hdrstop

#include "$U.h"
$-
#pragma package(smart_init)
)";

constexpr char kCppSource[] = R"($-

#pragma hdrstop
$-
#pragma package(smart_init)
)";

constexpr char kCSource[] = R"($-

)";

constexpr char kThreadHeader[] = R"($-

#ifndef $G
#define $G
$-
#include <System.Classes.hpp>
$-
class $C : public TThread
{
private:
protected:
	void __fastcall Execute();
public:
	__fastcall $C(bool CreateSuspended);
};
$-
#endif
)";

constexpr char kThreadSource[] = R"($-

#include <System.hpp>
#pragma hdrstop

#include "$U.h"
#pragma package(smart_init)
$-
// Properties and methods of VCL objects may only be used in a method that is called by Synchronize():
//
//     Synchronize(&UpdateCaption);
$-
__fastcall $C::$C(bool CreateSuspended)
	: TThread(CreateSuspended)
{
}
$-
void __fastcall $C::Execute()
{
	// The code of the thread goes here.
}
$-
)";

/// Puts in the values and the line ends of Windows.
std::string Fill(std::string_view pattern, const std::map<char, std::string>& values)
{
    std::string result;
    for (size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] == '$') {
            result += values.at(pattern[++i]);
        } else {
            result += pattern[i] == '\n' ? "\r\n" : std::string(1, pattern[i]);
        }
    }
    return result;
}

// --- Main source ---

struct UseForm {
    size_t begin = 0;   ///< Of the line.
    size_t end = 0;     ///< Behind the line with its line end.
    size_t rest = 0;    ///< Behind the macro with its semicolon.
    bool alone = false; ///< Nothing but the macro and comments is on the line.
    std::string indent;
    std::string path;   ///< As in the text.
    std::string form;
    std::string type;   ///< The comment such as "/* TFrame: File Type */" with the space before it.
};

std::vector<UseForm> FindUseForms(const std::string& text)
{
    static const std::regex macro(R"re(^([ \t]*)USEFORM[ \t]*\([ \t]*"([^"\r\n]*)"[ \t]*,[ \t]*(\w+)[ \t]*\)[ \t]*;?)re");
    static const std::regex type(R"(^[ \t]*/\* *\w+: File Type *\*/)");
    static const std::regex comments(R"(^([ \t]*/\*[^*\r\n]*\*/)*[ \t]*(//[^\r\n]*)?\r?\n?$)");
    std::vector<UseForm> result;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size() - 1) + 1;
        const std::string line = text.substr(at, end - at);
        std::smatch match;
        if (line.find("USEFORM") != std::string::npos && std::regex_search(line, match, macro)) {
            UseForm use{at, end, at + static_cast<size_t>(match.length()), false, match[1], match[2], match[3], {}};
            const std::string rest = match.suffix();
            use.alone = std::regex_match(rest, comments);
            if (std::regex_search(rest, match, type)) {
                use.type = match.str();
            }
            result.push_back(std::move(use));
        }
        at = end;
    }
    return result;
}

bool Stands(const UseForm& use, const fs::path& directory, const fs::path& source, UINT codePage)
{
    std::string path = use.path;
    for (size_t at = 0; (at = path.find("\\\\", at)) != std::string::npos; ++at) {
        path.erase(at, 1);
    }
    return EqualNoCase((directory / Decode(path, codePage)).lexically_normal().native(),
                       source.lexically_normal().native());
}

/// Behind the includes and pragmas at the start of a source.
size_t BehindDirectives(const std::string& text)
{
    size_t behind = 0;
    size_t at = 0;
    bool done = false;
    ForEachPart(text, [&](Part part, std::string_view piece) {
        at += piece.size();
        if (part == Part::Directive) {
            behind = done ? behind : at;
        } else if (part != Part::Comment && piece.find_first_not_of(" \t\r\n\xEF\xBB\xBF") != std::string_view::npos) {
            done = true;
        }
    });
    // A comment behind the last one ends its line.
    if (behind > 0 && text[behind - 1] != '\n') {
        const size_t end = text.find('\n', behind);
        behind = end == std::string::npos ? text.size() : end + 1;
    }
    return behind;
}

} // namespace

namespace unit {

Form ReadForm(std::string_view bytes)
{
    if (const auto names = BinaryNames(bytes)) {
        const auto [className, name] = *names;
        return {std::string(bytes.substr(name.begin, name.end - name.begin)),
                std::string(bytes.substr(className.begin, className.end - className.begin))};
    }
    static const std::regex pattern(R"(^(?:\xEF\xBB\xBF)?\s*(?:object|inherited|inline)\s+([^\s:]+)\s*:\s*([^\s\[]+))");
    std::smatch match;
    const std::string line(bytes.substr(0, std::min(bytes.find('\n'), size_t{1024})));
    return std::regex_search(line, match, pattern) ? Form{match[1].str(), match[2].str()} : Form{};
}

std::string DesignClass(std::string_view header, std::string_view className)
{
    const std::string code = CodeOnly(header);
    static const std::regex pattern(R"(class\s+(?:PACKAGE\s+|DELPHICLASS\s+)?(\w+)\s*(?:final\s*)?:\s*public\s+([\w:]+))");
    for (std::sregex_iterator it(code.begin(), code.end(), pattern), end; it != end; ++it) {
        if ((*it)[1].str() != className) {
            continue;
        }
        std::string base = (*it)[2].str();
        base = base.substr(base.rfind(':') + 1); // npos + 1 is 0
        for (const char* known : {"TFrame", "TDataModule", "TDSServerModule", "TWebModule", "TService"}) {
            if (base == known) {
                return base;
            }
        }
    }
    return {};
}

Unit Read(const fs::path& source, const Reader& read)
{
    Unit unit;
    unit.name = source.stem().wstring();
    std::string header;
    for (const fs::path& extension : {source.extension(), fs::path(L".h"), fs::path(L".hpp"), fs::path(L".dfm"),
                                      fs::path(L".fmx")}) {
        fs::path path = source;
        path.replace_extension(extension);
        File file{path, {}};
        if (!read(path, file.bytes)) {
            if (unit.files.empty()) {
                throw xml::Error(L"The file does not exist.");
            }
            continue;
        }
        CheckEditable(path, file.bytes);
        if (IsForm(path)) {
            const Form form = ReadForm(file.bytes);
            if (form.name.empty() || form.className != "T" + form.name) {
                throw xml::Error(L"The form is not understood: " + path.wstring());
            }
            if (!unit.form.empty() && unit.form != form.name) {
                throw xml::Error(L"The unit has two forms with different names.");
            }
            unit.form = form.name;
            unit.className = form.className;
        } else if (!unit.files.empty()) {
            header += file.bytes;
        }
        unit.files.push_back(std::move(file));
    }

    unit.others = DefinedClasses(header.empty() ? unit.files.front().bytes : header);
    if (unit.className.empty() && !unit.others.empty()) {
        // The one named like the unit, otherwise the first.
        const std::string name = Encode(unit.name, CodePageOf(unit.files.front().bytes));
        unit.className = unit.others.front();
        for (const std::string& other : unit.others) {
            if (StartsWithNoCase(other, name) && other.size() == name.size()) {
                unit.className = other;
                break;
            }
            if (other.size() == name.size() + 1 && StartsWithNoCase(std::string_view(other).substr(1), name)) {
                unit.className = other;
            }
        }
    }
    std::erase(unit.others, unit.className);
    return unit;
}

std::string SuggestClass(const Unit& unit, const std::wstring& name)
{
    const std::string from = ToUtf8(unit.name);
    const std::string to = ToUtf8(name);
    const std::string& present = unit.className;
    // The longest part that both have in common.
    size_t inUnit = 0;
    size_t inClass = 0;
    size_t length = 0;
    for (size_t i = 0; i < from.size(); ++i) {
        for (size_t j = 0; j < present.size(); ++j) {
            size_t same = 0;
            while (i + same < from.size() && j + same < present.size() &&
                   Lower(from[i + same]) == Lower(present[j + same])) {
                ++same;
            }
            if (same > length) {
                inUnit = i;
                inClass = j;
                length = same;
            }
        }
    }
    if (length < 3) {
        return present;
    }
    // What stands around it in the file name has to be in the new one as well.
    const std::string_view before = std::string_view(from).substr(0, inUnit);
    const std::string_view behind = std::string_view(from).substr(inUnit + length);
    std::string part = to;
    if (to.size() > before.size() + behind.size() && StartsWithNoCase(to, before) &&
        StartsWithNoCase(std::string_view(to).substr(to.size() - behind.size()), behind)) {
        part = to.substr(before.size(), to.size() - before.size() - behind.size());
    }
    std::erase_if(part, [](char c) { return !IsWord(c) || static_cast<unsigned char>(c) >= 0x80; });
    return present.substr(0, inClass) + part + present.substr(inClass + length);
}

std::vector<File> Clone(const Unit& unit, const Names& names)
{
    const auto stemFor = [&](const std::string& bytes) {
        const UINT codePage = CodePageOf(bytes);
        return Stem{Encode(unit.name, codePage), Encode(names.unit, codePage)};
    };
    Words words;
    if (!unit.className.empty()) {
        words[unit.className] = names.className;
    }
    if (!unit.form.empty()) {
        words[unit.form] = names.Form();
    }

    std::vector<File> result;
    for (size_t i = 0; i < unit.files.size(); ++i) {
        const File& file = unit.files[i];
        File copy;
        copy.path = file.path.parent_path() / (names.unit + file.path.extension().wstring());
        if (IsForm(file.path)) {
            copy.bytes = BinaryNames(file.bytes) ? RenameBinaryForm(file.bytes, unit, names)
                                                 : RenameTextForm(file.bytes, unit, names);
        } else {
            const Stem stem = stemFor(file.bytes);
            Words all = words;
            if (const std::string guard = i > 0 ? IncludeGuard(file.bytes) : std::string(); !guard.empty()) {
                all[guard] = NewGuard(guard, stem);
            }
            copy.bytes = RenameSource(file.bytes, all, stem);
        }
        result.push_back(std::move(copy));
    }
    return result;
}

bool HasClass(Kind kind)
{
    return HasForm(kind) || kind == Kind::Thread;
}

bool HasForm(Kind kind)
{
    return kind == Kind::Form || kind == Kind::Frame || kind == Kind::DataModule;
}

std::vector<File> Create(Kind kind, const fs::path& path, const std::string& className, const std::string& classGroup)
{
    const std::string name = Encode(path.filename().wstring(), GetACP()); // C++Builder reads the source as ANSI
    std::string guard = AsWord(name) + "H";
    if (IsDigit(guard.front())) {
        guard.insert(0, "_");
    }
    const std::map<char, std::string> values{
        {'-', "//" + std::string(75, '-')},
        {'U', name},
        {'G', guard},
        {'C', className},
        {'F', HasForm(kind) ? className.substr(1) : std::string()},
        {'B', kind == Kind::Frame ? "TFrame" : kind == Kind::DataModule ? "TDataModule" : "TForm"},
        {'P', classGroup},
    };
    std::vector<File> files;
    const auto add = [&](const wchar_t* extension, std::string_view pattern) {
        fs::path file = path;
        file += extension; // the name may have a dot
        files.push_back({file, Fill(pattern, values)});
    };
    switch (kind) {
    case Kind::Form:
    case Kind::Frame:
        add(L".cpp", kFormSource);
        add(L".h", kFormHeader);
        add(L".dfm", kind == Kind::Form ? kForm : kFrame);
        break;
    case Kind::DataModule:
        add(L".cpp", kDataModuleSource);
        add(L".h", kDataModuleHeader);
        add(L".dfm", kDataModule);
        break;
    case Kind::Unit:
        add(L".cpp", kUnitSource);
        add(L".h", kHeader);
        break;
    case Kind::Cpp:
        add(L".cpp", kCppSource);
        break;
    case Kind::C:
        add(L".c", kCSource);
        break;
    case Kind::Header:
        add(L".h", kHeader);
        break;
    case Kind::Thread:
        add(L".cpp", kThreadSource);
        add(L".h", kThreadHeader);
        break;
    }
    return files;
}

std::string AddUseForm(const std::string& text, const fs::path& directory, const fs::path& source,
                       const std::string& form, const std::string& designClass, const fs::path& like)
{
    CheckEditable(directory, text);
    const UINT codePage = CodePageOf(text);
    const std::vector<UseForm> uses = FindUseForms(text);
    const UseForm* neighbor = uses.empty() ? nullptr : &uses.back();
    std::string path;
    std::string type = designClass.empty() ? std::string() : " /* " + designClass + ": File Type */";
    std::string indent;
    for (const UseForm& use : uses) {
        if (Stands(use, directory, source, codePage)) {
            return text;
        }
        if (!like.empty() && Stands(use, directory, like, codePage)) {
            neighbor = &use;
            path = use.path.substr(0, use.path.find_last_of("\\/") + 1); // npos + 1 is 0
            path += Encode(source.filename().wstring(), codePage);
            type = use.type;
        }
    }
    if (path.empty()) {
        const fs::path relative = source.lexically_normal().lexically_relative(directory.lexically_normal());
        path = Encode((relative.empty() ? source : relative).wstring(), codePage); // C++Builder does not escape it
    }
    size_t at = 0;
    if (neighbor) {
        at = neighbor->end;
        indent = neighbor->indent;
    } else {
        at = BehindDirectives(text);
    }
    const std::string end = text.find("\r\n") != std::string::npos || text.find('\n') == std::string::npos ? "\r\n" : "\n";
    const std::string line = indent + "USEFORM(\"" + path + "\", " + form + ");" + type;
    const bool open = at > 0 && text[at - 1] != '\n'; // the last line of the file, without an end
    return text.substr(0, at) + (open ? end + line : line + end) + text.substr(at);
}

std::string RemoveUseForm(const std::string& text, const fs::path& directory, const fs::path& source)
{
    if (text.find("USEFORM") == std::string::npos) {
        return text;
    }
    CheckEditable(directory, text);
    const UINT codePage = CodePageOf(text);
    std::string result = text;
    std::vector<std::string> forms;
    const std::vector<UseForm> uses = FindUseForms(text);
    for (auto use = uses.rbegin(); use != uses.rend(); ++use) {
        if (Stands(*use, directory, source, codePage)) {
            const size_t begin = use->begin + (use->alone ? 0 : use->indent.size());
            result.erase(begin, (use->alone ? use->end : use->rest) - begin);
            forms.push_back(use->form);
        }
    }
    for (const std::string& form : forms) {
        const std::regex create(R"(^[ \t]*(?:\w+::)*Application->CreateForm\([ \t]*__classid\([ \t]*T)" + form +
                                R"([ \t]*\)[ \t]*,[ \t]*&[ \t]*)" + form + R"([ \t]*\)[ \t]*;[ \t]*(//[^\r\n]*)?\r?\n?$)");
        char last = ';'; // of the lines before
        for (size_t at = 0; at < result.size();) {
            const size_t end = std::min(result.find('\n', at), result.size() - 1) + 1;
            const std::string line = result.substr(at, end - at);
            // Behind a condition without braces the next statement would take its place.
            if ((last == ';' || last == '{' || last == '}') && line.find("CreateForm") != std::string::npos &&
                std::regex_match(line, create)) {
                result.erase(at, end - at);
                continue;
            }
            const std::string code = CodeOnly(line);
            if (const size_t back = code.find_last_not_of(" \t\r\n"); back != std::string::npos) {
                last = code[back];
            }
            at = end;
        }
    }
    return result;
}

} // namespace unit
