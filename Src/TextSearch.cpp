#include "TextSearch.h"

#include <algorithm>
#include <format>

#include "Clipboard.h"
#include "TextFile.h"

namespace {

constexpr size_t kMaxMatches = 100000;
constexpr size_t kNoMatch    = static_cast<size_t>(-1);

} // namespace

void TextSearch::Reset()
{
    matches_.clear();
    current_      = kNoMatch;
    invalidRegex_ = false;
}

void TextSearch::Clear()
{
    Reset();
    sci_(SCI_SETINDICATORCURRENT, kFindIndicator);
    sci_(SCI_INDICATORCLEARRANGE, 0, sci_(SCI_GETLENGTH));
}

void TextSearch::Run(const FindBar& query, bool mark, const LineFilter& lines)
{
    Clear();
    const std::string text = ToUtf8(query.Text());
    const sptr_t length    = sci_(SCI_GETLENGTH);
    sci_(SCI_SETSEARCHFLAGS, (query.MatchCase() ? SCFIND_MATCHCASE : 0) | (query.WholeWord() ? SCFIND_WHOLEWORD : 0) |
                                 (query.Regex() ? SCFIND_REGEXP | SCFIND_CXX11REGEX : 0));
    sci_(SCI_SETSTATUS, SC_STATUS_OK);
    sptr_t position = 0;
    while (!text.empty() && position <= length && matches_.size() < kMaxMatches) {
        sci_(SCI_SETTARGETRANGE, static_cast<uptr_t>(position), length);
        if (sci_(SCI_SEARCHINTARGET, text.size(), text.c_str()) < 0) {
            invalidRegex_ = sci_(SCI_GETSTATUS) == SC_STATUS_WARN_REGEX;
            sci_(SCI_SETSTATUS, SC_STATUS_OK);
            break;
        }
        const sptr_t start = sci_(SCI_GETTARGETSTART);
        const sptr_t end   = sci_(SCI_GETTARGETEND);
        if (end > start) {
            if (!lines || lines(sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(start)))) {
                matches_.emplace_back(start, end);
            }
            position = end;
        } else if (position = sci_(SCI_POSITIONAFTER, static_cast<uptr_t>(start)); position <= start) {
            break; // an empty match, such as of "^", at the end of the text
        }
    }
    if (mark) {
        for (const auto& [start, end] : matches_) {
            sci_(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(start), end - start);
        }
    }
}

void TextSearch::SelectFromSelection()
{
    const auto match = std::ranges::lower_bound(matches_, sci_(SCI_GETSELECTIONSTART), {}, &Range::first);
    Select(match == matches_.end() ? 0 : static_cast<size_t>(match - matches_.begin()));
}

void TextSearch::SelectNext(bool forward)
{
    size_t index = 0;
    if (forward) {
        const auto next = std::ranges::lower_bound(matches_, sci_(SCI_GETSELECTIONEND), {}, &Range::first);
        index = next == matches_.end() ? 0 : static_cast<size_t>(next - matches_.begin());
    } else {
        const auto after = std::ranges::upper_bound(matches_, sci_(SCI_GETSELECTIONSTART), {}, &Range::second);
        index = (after == matches_.begin() ? matches_.size() : static_cast<size_t>(after - matches_.begin())) - 1;
    }
    Select(index);
}

void TextSearch::Select(size_t index)
{
    current_ = index;
    const auto [start, end] = matches_[index];
    sci_(SCI_ENSUREVISIBLEENFORCEPOLICY, static_cast<uptr_t>(sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(start))));
    sci_(SCI_SETSEL, static_cast<uptr_t>(start), end);
    sci_(SCI_SCROLLRANGE, static_cast<uptr_t>(end), start);
}

std::wstring TextSearch::Status(const FindBar& query) const
{
    if (invalidRegex_) {
        return L"Invalid expression";
    }
    if (query.Text().empty()) {
        return {};
    }
    if (matches_.empty()) {
        return L"No results";
    }
    const std::wstring total = std::to_wstring(matches_.size()) + (matches_.size() < kMaxMatches ? L"" : L"+");
    return current_ < matches_.size() ? std::format(L"{} of {}", current_ + 1, total)
                                      : total + (matches_.size() == 1 ? L" result" : L" results");
}

bool TextSearch::Problem(const FindBar& query) const
{
    return invalidRegex_ || (matches_.empty() && !query.Text().empty());
}

std::vector<bool> TextSearch::MatchingLines() const
{
    std::vector<bool> lines(static_cast<size_t>(sci_(SCI_GETLINECOUNT)));
    for (const auto& [start, end] : matches_) {
        const sptr_t last = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(end - 1));
        for (sptr_t line = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(start)); line <= last; ++line) {
            lines[static_cast<size_t>(line)] = true;
        }
    }
    return lines;
}

sptr_t ShowLines(const Sci& sci, const std::vector<bool>& shown)
{
    const auto lines = static_cast<sptr_t>(shown.size());
    sptr_t count = 0;
    for (sptr_t line = 0; line < lines;) {
        const bool show = shown[static_cast<size_t>(line)];
        sptr_t end = line + 1;
        while (end < lines && shown[static_cast<size_t>(end)] == show) {
            ++end;
        }
        sci(show ? SCI_SHOWLINES : SCI_HIDELINES, static_cast<uptr_t>(line), end - 1);
        count += show ? end - line : 0;
        line = end;
    }
    return count;
}

std::string TextOf(const Sci& sci, sptr_t start, sptr_t end)
{
    std::string text(static_cast<size_t>(end - start) + 1, '\0'); // with the terminator
    Sci_TextRangeFull range{{start, end}, text.data()};
    sci(SCI_GETTEXTRANGEFULL, 0, &range);
    text.pop_back();
    return text;
}

void CopyVisibleLines(const Sci& sci, HWND owner)
{
    std::vector<TextSearch::Range> selections;
    for (sptr_t i = 0; i < sci(SCI_GETSELECTIONS); ++i) {
        const auto n = static_cast<uptr_t>(i);
        selections.emplace_back(sci(SCI_GETSELECTIONNSTART, n), sci(SCI_GETSELECTIONNEND, n));
    }
    std::ranges::sort(selections);
    std::string text;
    for (const auto& [start, end] : selections) {
        if (!text.empty()) {
            text += "\r\n";
        }
        const sptr_t last = sci(SCI_LINEFROMPOSITION, static_cast<uptr_t>(end));
        for (sptr_t line = sci(SCI_LINEFROMPOSITION, static_cast<uptr_t>(start)); line <= last; ++line) {
            if (sci(SCI_GETLINEVISIBLE, static_cast<uptr_t>(line))) {
                const sptr_t from = std::max(start, sci(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line)));
                text += TextOf(sci, from, line < last ? sci(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line + 1)) : end);
            }
        }
    }
    if (!text.empty()) {
        CopyToClipboard(owner, FromUtf8(text));
    }
}
