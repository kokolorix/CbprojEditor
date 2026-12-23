#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/// A filter for file names as in Explorer: "*" stands for any characters and "?" for one, and
/// several patterns are separated by ";". A pattern with wildcards has to match the whole name, one
/// without them any part of it. Case is ignored.
class NamePattern {
public:
    NamePattern() = default;
    explicit NamePattern(std::wstring_view text);

    /// Nothing to look for; Find() then finds nothing.
    bool Empty() const { return parts_.empty(); }
    bool HasWildcards() const;
    /// Start and length of what matches in the name.
    std::optional<std::pair<size_t, size_t>> Find(std::wstring_view name) const;

private:
    struct Part {
        std::wstring text; ///< In lower case.
        bool wildcards;
    };
    std::vector<Part> parts_;
};

std::wstring ToLower(std::wstring_view text);
