#include "BuildMessage.h"

#include <algorithm>

namespace {

bool IsDigit(wchar_t c)
{
    return c >= L'0' && c <= L'9';
}

std::wstring_view Trimmed(std::wstring_view text)
{
    const size_t first = text.find_first_not_of(L" \t");
    return first == std::wstring_view::npos ? std::wstring_view()
                                            : text.substr(first, text.find_last_not_of(L" \t\r\n") - first + 1);
}

std::wstring_view WithoutNumber(std::wstring_view line)
{
    const size_t length = BuildNumber(line).size();
    return length > 0 ? line.substr(length + 1) : line;
}

/// Reads a number and goes on behind it; 0 if there is none.
size_t TakeNumber(std::wstring_view text, size_t& at)
{
    constexpr size_t kMax = 100'000'000;
    size_t number = 0;
    for (; at < text.size() && IsDigit(text[at]); ++at) {
        number = std::min(number * 10 + static_cast<size_t>(text[at] - L'0'), kMax);
    }
    return number;
}

bool IsFile(std::wstring_view text)
{
    return !text.empty() && text.find_first_of(L"<>|\"*?") == std::wstring_view::npos &&
           text.find(L':', 2) == std::wstring_view::npos && (text.size() < 2 || text[1] != L':' || text.size() > 3);
}

/// That in "... [C:\Folder\Name.vcxproj]" at the end of a line.
std::wstring_view ProjectAtEnd(std::wstring_view line)
{
    const size_t start = line.ends_with(L"proj]") ? line.rfind(L'[') : std::wstring_view::npos;
    return start == std::wstring_view::npos ? std::wstring_view() : line.substr(start + 1, line.size() - start - 2);
}

} // namespace

std::optional<BuildMessage> ParseBuildMessage(std::wstring_view line)
{
    line = Trimmed(WithoutNumber(Trimmed(line)));
    if (line.starts_with(L'[')) { // the name of the tool
        const size_t end = line.find(L"] ");
        if (end == std::wstring_view::npos) {
            return std::nullopt;
        }
        line = Trimmed(line.substr(end + 2));
    }
    for (size_t at = line.find_first_of(L"(:"); at != std::wstring_view::npos; at = line.find_first_of(L"(:", at + 1)) {
        const bool bracket = line[at] == L'(';
        size_t end = at + 1;
        BuildMessage message;
        message.line = TakeNumber(line, end);
        if (message.line == 0) {
            continue;
        }
        if (end < line.size() && line[end] == (bracket ? L',' : L':')) {
            size_t column = end + 1;
            if (const size_t number = TakeNumber(line, column); number > 0) {
                message.column = number;
                end = column;
            }
        }
        if (bracket) { // there can be more, such as the end of the place
            end = line.find_first_not_of(L"0123456789,-", end);
            if (end == std::wstring_view::npos || line[end] != L')') {
                continue;
            }
            end = std::min(line.find_first_not_of(L' ', end + 1), line.size());
        }
        const std::wstring_view file = Trimmed(line.substr(0, at));
        if (end < line.size() && line[end] == L':' && IsFile(file)) {
            message.file    = file;
            message.project = ProjectAtEnd(line);
            return message;
        }
    }
    return std::nullopt;
}

bool IsBuildError(std::wstring_view line)
{
    line = Trimmed(WithoutNumber(Trimmed(line)));
    if (line.starts_with(L'[')) { // "[bcc64x Error]", "[ilink32 Fatal Error]"
        return line.substr(0, line.find(L']')).ends_with(L" Error");
    }
    // The word stands behind the place or the name of the tool, and a number or a colon behind the word.
    for (const std::wstring_view word : {L": error", L": fatal error"}) {
        for (size_t at = line.find(word); at != std::wstring_view::npos; at = line.find(word, at + 1)) {
            const size_t end = at + word.size();
            if (end == line.size() || line[end] == L' ' || line[end] == L':') {
                return true;
            }
        }
    }
    return line.starts_with(L"error:") || line.starts_with(L"fatal error:");
}

std::wstring_view BuildNumber(std::wstring_view line)
{
    const size_t end = std::min(line.find_first_not_of(L"0123456789"), line.size());
    return end > 0 && end < line.size() && line[end] == L'>' ? line.substr(0, end) : std::wstring_view();
}
