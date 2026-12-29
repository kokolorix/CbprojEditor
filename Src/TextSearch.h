#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "CodeStyles.h"
#include "FindBar.h"

/// The matches of a search in a Scintilla control, for the view that has it and a FindBar.
class TextSearch {
public:
    using Range = std::pair<sptr_t, sptr_t>; ///< Positions of the start and the end.
    /// Whether a line counts.
    using LineFilter = std::function<bool(sptr_t line)>;

    TextSearch() = default;
    explicit TextSearch(const Sci& sci) : sci_(sci) {}

    /// Forgets the matches, after the text has been replaced.
    void Reset();
    /// Removes their marks as well.
    void Clear();
    /// Finds all matches; the selection stays as it is.
    ///
    /// @param mark   Whether they get marks.
    /// @param lines  Matches that begin in other lines are left out; empty for all lines.
    void Run(const FindBar& query, bool mark, const LineFilter& lines = {});

    bool Empty() const { return matches_.empty(); }
    bool InvalidRegex() const { return invalidRegex_; }

    /// There has to be a match for these. After the last one comes the first one.
    void SelectFromSelection(); ///< One at the start of the selection stays.
    void SelectNext(bool forward);

    /// Such as "2 of 7"; empty if there is nothing to search for.
    std::wstring Status(const FindBar& query) const;
    bool Problem(const FindBar& query) const;

    /// For each line of the text whether it has a match, also one that goes over several lines.
    std::vector<bool> MatchingLines() const;

private:
    void Select(size_t index);

    Sci sci_;
    std::vector<Range> matches_; ///< In the order of the text.
    size_t current_ = static_cast<size_t>(-1); ///< The selected match, or one that does not exist.
    bool invalidRegex_ = false;
};

/// Shows these lines and hides the others. Returns how many are shown.
sptr_t ShowLines(const Sci& sci, const std::vector<bool>& shown);

/// In UTF-8.
std::string TextOf(const Sci& sci, sptr_t start, sptr_t end);

/// Copies the selection without the lines that are hidden.
void CopyVisibleLines(const Sci& sci, HWND owner);
