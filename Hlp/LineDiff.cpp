#include "LineDiff.h"

#include <algorithm>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <utility>

namespace {

constexpr int kMaxSteps = 1000; // lines that differ between two that are the same; the time grows with the square

using Lines = std::span<const uint32_t>; // each number stands for a text

class Comparison {
public:
    Comparison(Lines before, Lines after) : before_(before), after_(after) {}

    std::vector<LineChange> Run()
    {
        Compare(0, before_.size(), 0, after_.size());
        return std::move(changes_);
    }

private:
    /// Adds the change, or makes the last one longer.
    void Add(size_t before, size_t beforeEnd, size_t after, size_t afterEnd)
    {
        if (before == beforeEnd && after == afterEnd) {
            return;
        }
        if (!changes_.empty()) {
            LineChange& last = changes_.back();
            if (last.before + last.beforeCount == before && last.after + last.afterCount == after) {
                last.beforeCount += beforeEnd - before;
                last.afterCount += afterEnd - after;
                return;
            }
        }
        changes_.push_back({before, beforeEnd - before, after, afterEnd - after});
    }

    /// Splits at the lines that are in both texts exactly once, as those belong together.
    void Compare(size_t before, size_t beforeEnd, size_t after, size_t afterEnd)
    {
        while (before < beforeEnd && after < afterEnd && before_[before] == after_[after]) {
            ++before;
            ++after;
        }
        while (before < beforeEnd && after < afterEnd && before_[beforeEnd - 1] == after_[afterEnd - 1]) {
            --beforeEnd;
            --afterEnd;
        }
        if (before == beforeEnd || after == afterEnd) {
            Add(before, beforeEnd, after, afterEnd);
            return;
        }
        for (const auto& [i, j] : Anchors(before, beforeEnd, after, afterEnd)) {
            Shortest(before, i, after, j);
            before = i + 1;
            after  = j + 1;
        }
        Shortest(before, beforeEnd, after, afterEnd);
    }

    /// The longest row of such lines with the same order in both texts.
    std::vector<std::pair<size_t, size_t>> Anchors(size_t before, size_t beforeEnd, size_t after, size_t afterEnd) const
    {
        struct Places {
            size_t before = 0, after = 0;
            int beforeCount = 0, afterCount = 0;
        };
        std::unordered_map<uint32_t, Places> places;
        for (size_t i = before; i < beforeEnd; ++i) {
            Places& place = places[before_[i]];
            place.before = i;
            ++place.beforeCount;
        }
        for (size_t j = after; j < afterEnd; ++j) {
            if (const auto place = places.find(after_[j]); place != places.end()) {
                place->second.after = j;
                ++place->second.afterCount;
            }
        }
        struct Card {
            size_t before, after;
            size_t previous; ///< Index into cards.
        };
        constexpr size_t kNone = static_cast<size_t>(-1);
        std::vector<Card> cards;
        std::vector<size_t> tops; // for each length the card with the smallest place at which such a row ends
        for (size_t i = before; i < beforeEnd; ++i) {
            const Places& place = places[before_[i]];
            if (place.beforeCount != 1 || place.afterCount != 1) {
                continue;
            }
            const auto top = std::ranges::lower_bound(tops, place.after, {}, [&cards](size_t card) { return cards[card].after; });
            cards.push_back({i, place.after, top == tops.begin() ? kNone : *(top - 1)});
            if (top == tops.end()) {
                tops.push_back(cards.size() - 1);
            } else {
                *top = cards.size() - 1;
            }
        }
        std::vector<std::pair<size_t, size_t>> anchors;
        for (size_t card = tops.empty() ? kNone : tops.back(); card != kNone; card = cards[card].previous) {
            anchors.emplace_back(cards[card].before, cards[card].after);
        }
        std::ranges::reverse(anchors);
        return anchors;
    }

    /// The fewest lines to remove and to add, as Myers finds them.
    void Shortest(size_t before, size_t beforeEnd, size_t after, size_t afterEnd)
    {
        const int n = static_cast<int>(beforeEnd - before);
        const int m = static_cast<int>(afterEnd - after);
        if (n == 0 || m == 0) {
            Add(before, beforeEnd, after, afterEnd);
            return;
        }
        const int limit = std::min(n + m, kMaxSteps);
        std::vector<int> ends(static_cast<size_t>(2 * limit + 3)); // on each diagonal, how far one gets
        std::vector<std::vector<int>> steps;                     // these before each step
        const auto end = [&](std::vector<int>& of, int diagonal) -> int& { return of[static_cast<size_t>(diagonal + limit + 1)]; };
        int d = 0;
        for (bool found = false; !found; ++d) {
            if (d > limit) {
                Add(before, beforeEnd, after, afterEnd);
                return;
            }
            steps.emplace_back(ends.begin() + (limit + 1 - d - 1), ends.begin() + (limit + 1 + d + 2));
            for (int k = -d; k <= d && !found; k += 2) {
                const bool down = k == -d || (k != d && end(ends, k - 1) < end(ends, k + 1));
                int x = down ? end(ends, k + 1) : end(ends, k - 1) + 1;
                int y = x - k;
                while (x < n && y < m && before_[before + static_cast<size_t>(x)] == after_[after + static_cast<size_t>(y)]) {
                    ++x;
                    ++y;
                }
                end(ends, k) = x;
                found = x >= n && y >= m;
            }
        }
        // Back from the end; what is left between the lines that are the same has changed.
        std::vector<LineChange> parts;
        int x = n;
        int y = m;
        for (int step = d - 1; step > 0; --step) {
            const std::vector<int>& past = steps[static_cast<size_t>(step)]; // of the diagonals from -step - 1 on
            const auto at   = [&](int diagonal) { return past[static_cast<size_t>(diagonal + step + 1)]; };
            const int k     = x - y;
            const bool down = k == -step || (k != step && at(k - 1) < at(k + 1));
            const int fromX = down ? at(k + 1) : at(k - 1);
            const int fromY = fromX - (down ? k + 1 : k - 1);
            parts.push_back({before + static_cast<size_t>(fromX), down ? 0u : 1u, after + static_cast<size_t>(fromY), down ? 1u : 0u});
            x = fromX;
            y = fromY;
        }
        for (auto part = parts.rbegin(); part != parts.rend(); ++part) {
            Add(part->before, part->before + part->beforeCount, part->after, part->after + part->afterCount);
        }
    }

    Lines before_;
    Lines after_;
    std::vector<LineChange> changes_;
};

} // namespace

std::vector<LineChange> CompareLines(std::string_view before, std::string_view after)
{
    std::unordered_map<std::string_view, uint32_t> numbers;
    const auto linesOf = [&numbers](std::string_view text) {
        std::vector<uint32_t> lines;
        for (size_t start = 0;;) {
            const size_t end = text.find('\n', start);
            lines.push_back(numbers.try_emplace(text.substr(start, end - start), static_cast<uint32_t>(numbers.size())).first->second);
            if (end == std::string_view::npos) {
                return lines;
            }
            start = end + 1;
        }
    };
    const std::vector<uint32_t> old = linesOf(before);
    const std::vector<uint32_t> now = linesOf(after);
    return Comparison(old, now).Run();
}
