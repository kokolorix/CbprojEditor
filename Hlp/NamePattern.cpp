#include "NamePattern.h"

#include <windows.h>

#include <algorithm>

namespace {

bool MatchesWildcards(std::wstring_view name, std::wstring_view pattern)
{
    size_t n = 0;
    size_t p = 0;
    size_t star  = std::wstring_view::npos; // the last one so far ...
    size_t retry = 0;                       // ... and where the text after it is tried next
    while (n < name.size()) {
        if (p < pattern.size() && pattern[p] == L'*') {
            star  = p++;
            retry = n;
        } else if (p < pattern.size() && (pattern[p] == L'?' || pattern[p] == name[n])) {
            ++p;
            ++n;
        } else if (star != std::wstring_view::npos) {
            p = star + 1;
            n = ++retry;
        } else {
            return false;
        }
    }
    return pattern.find_first_not_of(L'*', p) == std::wstring_view::npos;
}

} // namespace

std::wstring ToLower(std::wstring_view text)
{
    std::wstring result(text);
    CharLowerBuffW(result.data(), static_cast<DWORD>(result.size()));
    return result;
}

NamePattern::NamePattern(std::wstring_view text)
{
    while (!text.empty()) {
        const size_t end = std::min(text.find(L';'), text.size());
        std::wstring_view part = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        const size_t first = part.find_first_not_of(L' ');
        if (first == std::wstring_view::npos) {
            continue;
        }
        part = part.substr(first, part.find_last_not_of(L' ') - first + 1);
        parts_.push_back({ToLower(part), part.find_first_of(L"*?") != std::wstring_view::npos});
    }
}

bool NamePattern::HasWildcards() const
{
    return std::ranges::any_of(parts_, &Part::wildcards);
}

std::optional<std::pair<size_t, size_t>> NamePattern::Find(std::wstring_view name) const
{
    if (parts_.empty()) {
        return std::nullopt;
    }
    const std::wstring lower = ToLower(name);
    for (const Part& part : parts_) {
        if (!part.wildcards) {
            if (const size_t start = lower.find(part.text); start != std::wstring::npos) {
                return std::pair{start, part.text.size()};
            }
        } else if (MatchesWildcards(lower, part.text)) {
            return std::pair{size_t{0}, name.size()};
        }
    }
    return std::nullopt;
}
