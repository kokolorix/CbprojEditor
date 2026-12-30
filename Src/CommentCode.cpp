#include "CommentCode.h"

#include <algorithm>
#include <functional>
#include <optional>
#include <set>

#include "CppText.h"

namespace comments {
namespace {

constexpr std::string_view kSpace = " \t\r\n";

struct Marks {
    std::string_view line;    ///< At the start of a commented line; empty if the language has none.
    std::string_view lineEnd; ///< At its end, for a language that has only block comments.
    std::string_view open;    ///< Around a block; empty if the language has none.
    std::string_view close;
    std::string_view never;   ///< Must not be within a block.
};

Marks MarksOf(Language language)
{
    switch (language) {
    case Language::Cpp:
        return {"//", "", "/*", "*/", "*/"};
    case Language::Pascal: // the other ones, { }, are likely to be in the code
        return {"//", "", "(*", "*)", "*)"};
    case Language::Xml:
        return {"<!--", "-->", "<!--", "-->", "--"};
    case Language::Ini:
        return {";", "", "", "", ""};
    case Language::Batch:
        return {"rem ", "", "", "", ""};
    case Language::PowerShell:
        return {"#", "", "<#", "#>", "#>"};
    default:
        return {};
    }
}

struct Comment {
    size_t begin = 0;
    size_t end = 0;
    size_t open = 0;  ///< Length of the mark at its start; 0 if it goes to the end of the line.
    size_t close = 0; ///< 0 as well if the end is missing.
};

/// The next comment or string of the languages other than C++, from a place outside of both.
struct Token {
    std::string_view open;
    std::string_view close; ///< Empty for the end of the line, which is not part of it.
    bool comment = true;
    bool oneLine = false; ///< A string that ends with the line at the latest.
    char escape = '\0';
};

std::vector<Token> TokensOf(Language language)
{
    switch (language) {
    case Language::Pascal:
        return {{"//", ""}, {"{", "}"}, {"(*", "*)"}, {"'", "'", false, true}};
    case Language::Xml:
        return {{"<!--", "-->"}, {"<![CDATA[", "]]>", false}};
    case Language::PowerShell:
        return {{"<#", "#>"},
                {"@'", "\n'@", false},
                {"@\"", "\n\"@", false},
                {"#", ""},
                {"'", "'", false},
                {"\"", "\"", false, false, '`'}};
    default:
        return {};
    }
}

std::vector<Comment> CommentsOf(Language language, std::string_view text)
{
    std::vector<Comment> comments;
    if (language == Language::Cpp) {
        cpp::ForEachPart(text, [&](cpp::Part part, std::string_view piece) {
            if (part == cpp::Part::Comment) {
                const auto begin = static_cast<size_t>(piece.data() - text.data());
                const bool block = piece.starts_with("/*");
                const bool closed = block && piece.size() >= 4 && piece.ends_with("*/");
                comments.push_back({begin, begin + piece.size(), block ? 2u : 0u, closed ? 2u : 0u});
            }
        });
        return comments;
    }
    const std::vector<Token> tokens = TokensOf(language);
    size_t at = 0;
    while (at < text.size()) {
        const std::string_view rest = text.substr(at);
        const auto token = std::ranges::find_if(tokens, [&](const Token& t) { return rest.starts_with(t.open); });
        if (token == tokens.end()) {
            ++at;
            continue;
        }
        size_t end = at + token->open.size();
        bool closed = false;
        if (token->close.empty()) {
            end = std::min(text.find_first_of("\r\n", end), text.size());
        } else {
            while (end < text.size() && !closed && !(token->oneLine && text[end] == '\n')) {
                if (text.substr(end).starts_with(token->close)) {
                    closed = true;
                    end += token->close.size();
                } else {
                    end += token->escape != '\0' && text[end] == token->escape ? 2 : 1;
                }
            }
            end = std::min(end, text.size());
        }
        if (token->comment && !(rest.starts_with("{$") || rest.starts_with("(*$"))) { // these are directives of Pascal
            comments.push_back({at, end, token->close.empty() ? 0 : token->open.size(), closed ? token->close.size() : 0});
        }
        at = end;
    }
    return comments;
}

size_t LineStart(std::string_view text, size_t at)
{
    while (at > 0 && text[at - 1] != '\n' && !(text[at - 1] == '\r' && (at >= text.size() || text[at] != '\n'))) {
        --at;
    }
    return at;
}

/// Without the line end.
size_t LineEnd(std::string_view text, size_t at)
{
    return std::min(text.find_first_of("\r\n", at), text.size());
}

/// Without the white space at both ends; empty if there is nothing else.
Range Trimmed(std::string_view text, Range range)
{
    const std::string_view part = text.substr(range.begin, range.end - range.begin);
    const size_t first = part.find_first_not_of(kSpace);
    if (first == std::string_view::npos) {
        return {range.begin, range.begin};
    }
    return {range.begin + first, range.begin + part.find_last_not_of(kSpace) + 1};
}

/// The lines that have anything but white space, without that around it.
std::vector<Range> LinesOf(std::string_view text, const std::vector<Range>& ranges)
{
    std::set<size_t> starts;
    for (const Range& range : ranges) {
        size_t at = LineStart(text, range.begin);
        // A selection that ends at the start of a line has nothing of it.
        do {
            starts.insert(at);
            at = LineEnd(text, at);
            at += text.substr(at).starts_with("\r\n") ? 2 : 1;
        } while (at < range.end);
    }
    std::vector<Range> lines;
    for (const size_t start : starts) {
        if (const Range line = Trimmed(text, {start, LineEnd(text, start)}); line.end > line.begin) {
            lines.push_back(line);
        }
    }
    return lines;
}

bool StartsWith(std::string_view text, std::string_view mark) // "REM" as well
{
    return text.size() >= mark.size() && std::ranges::equal(text.substr(0, mark.size()), mark, [](char a, char b) {
               return (a >= 'A' && a <= 'Z' ? a - 'A' + 'a' : a) == b;
           });
}

std::wstring Wide(std::string_view ascii)
{
    return {ascii.begin(), ascii.end()};
}

} // namespace

bool HasLine(Language language)
{
    return !MarksOf(language).line.empty();
}

bool HasBlock(Language language)
{
    return !MarksOf(language).open.empty();
}

Result ToggleLines(Language language, std::string_view text, const std::vector<Range>& ranges)
{
    const Marks marks = MarksOf(language);
    if (marks.line.empty()) {
        return {{}, L"This file has no comments"};
    }
    const std::vector<Range> lines = LinesOf(text, ranges);
    const auto textOf = [text](const Range& line) { return text.substr(line.begin, line.end - line.begin); };
    const auto commented = [&](const Range& line) {
        const std::string_view content = textOf(line);
        return StartsWith(content, marks.line) &&
               (marks.lineEnd.empty() ||
                (content.size() >= marks.line.size() + marks.lineEnd.size() && content.ends_with(marks.lineEnd) &&
                 content.find(marks.never, marks.line.size()) == content.size() - marks.lineEnd.size()));
    };
    Result result;
    if (std::ranges::all_of(lines, commented)) {
        for (const Range& line : lines) {
            result.edits.push_back({line.begin, marks.line.size(), {}});
            if (!marks.lineEnd.empty()) {
                result.edits.push_back({line.end - marks.lineEnd.size(), marks.lineEnd.size(), {}});
            }
        }
        return result;
    }
    // The marks stand below each other, where the indentation of all lines is still the same.
    std::optional<std::string_view> indent;
    for (const Range& line : lines) {
        const size_t start = LineStart(text, line.begin);
        const std::string_view own = text.substr(start, line.begin - start);
        indent = indent ? own.substr(0, static_cast<size_t>(std::ranges::mismatch(own, *indent).in1 - own.begin())) : own;
    }
    for (const Range& line : lines) {
        if (!marks.lineEnd.empty() &&
            (std::string(textOf(line)) + std::string(marks.lineEnd)).find(marks.never) < line.end - line.begin) {
            return {{}, L"A comment cannot contain \"" + Wide(marks.never) + L"\""};
        }
        result.edits.push_back({LineStart(text, line.begin) + indent->size(), 0, std::string(marks.line)});
        if (!marks.lineEnd.empty()) {
            result.edits.push_back({line.end, 0, std::string(marks.lineEnd)});
        }
    }
    return result;
}

Result AddBlock(Language language, std::string_view text, const std::vector<Range>& ranges)
{
    const Marks marks = MarksOf(language);
    if (marks.open.empty()) {
        return {{}, L"This file has no block comments"};
    }
    const std::vector<Comment> present = CommentsOf(language, text);
    Result result;
    for (const Range& range : ranges) {
        const bool line = ranges.size() == 1 && range.begin == range.end;
        const Range part = Trimmed(text, line ? Range{LineStart(text, range.begin), LineEnd(text, range.begin)} : range);
        if (part.begin == part.end) {
            continue;
        }
        const std::string content(text.substr(part.begin, part.end - part.begin));
        if ((content + std::string(marks.close)).find(marks.never) < content.size()) {
            return {{}, L"A block comment cannot contain \"" + Wide(marks.never) + L"\""};
        }
        for (const Comment& comment : present) {
            const auto within = [&comment](size_t at) { return comment.begin < at && at < comment.end; };
            if (within(part.begin) || within(part.end)) {
                return {{}, L"The selection begins or ends within a comment"};
            }
        }
        result.edits.push_back({part.begin, 0, std::string(marks.open)});
        result.edits.push_back({part.end, 0, std::string(marks.close)});
    }
    return result;
}

Result RemoveBlock(Language language, std::string_view text, const std::vector<Range>& ranges)
{
    if (!HasBlock(language)) {
        return {{}, L"This file has no block comments"};
    }
    Result result;
    std::vector<bool> done(ranges.size()); // a caret between two comments is for the first one
    for (const Comment& comment : CommentsOf(language, text)) {
        if (comment.close == 0) {
            continue;
        }
        bool touched = false;
        for (size_t i = 0; i < ranges.size(); ++i) {
            const Range& range = ranges[i];
            const bool caret = range.begin == range.end;
            if (caret ? !done[i] && comment.begin <= range.begin && range.begin <= comment.end
                      : comment.begin < range.end && range.begin < comment.end) {
                touched = true;
                done[i] = true;
            }
        }
        if (touched) {
            result.edits.push_back({comment.begin, comment.open, {}});
            result.edits.push_back({comment.end - comment.close, comment.close, {}});
        }
    }
    if (result.edits.empty()) {
        result.problem = L"There is no block comment here";
    }
    return result;
}

size_t Moved(size_t position, const std::vector<Edit>& edits, bool after)
{
    size_t moved = position;
    for (const Edit& edit : edits) {
        if (edit.at > position || (edit.at == position && !after)) {
            break;
        }
        moved -= std::min(edit.removed, position - edit.at);
        moved += edit.inserted.size();
    }
    return moved;
}

} // namespace comments
