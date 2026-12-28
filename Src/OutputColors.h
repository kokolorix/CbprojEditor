#pragma once

#include <windows.h>

#include <array>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

/// What a line in the output of a build is, as in the extension VSColorOutput for Visual Studio.
enum class OutputKind { Text, Success, Error, Warning, Information, Custom1, Custom2, Custom3, Custom4 };
constexpr size_t kOutputKinds = 9;

/// Such as "Warning".
const wchar_t* OutputKindName(OutputKind kind);

/// Lines with a match for the pattern are of this kind.
struct OutputRule {
    std::wstring pattern; ///< A regular expression, as ICU has them: nearly all of those of .NET work as well.
    OutputKind kind = OutputKind::Text;
    bool ignoreCase = true;

    bool operator==(const OutputRule&) const = default;
};

/// How the output of a build is colored.
struct OutputColors {
    std::vector<OutputRule> rules; ///< The first one that matches counts. Without any a line is OutputKind::Text.
    std::array<COLORREF, kOutputKinds> light{};
    std::array<COLORREF, kOutputKinds> dark{};

    bool operator==(const OutputColors&) const = default;
};

OutputColors DefaultOutputColors();

/// The defaults if there is no such file. Throws xml::Error if it cannot be read.
OutputColors ReadOutputColors(const std::filesystem::path& file);
/// Deletes the file for the defaults. One that cannot be read stays as it is. Returns the reason if that fails, otherwise
/// an empty string.
std::wstring WriteOutputColors(const std::filesystem::path& file, const OutputColors& colors);

/// What is wrong with a regular expression; empty if it can be used.
std::wstring PatternError(const std::wstring& pattern);

/// Finds out the kinds of lines. Rules with a pattern that is not valid are left out.
class OutputMatcher {
public:
    OutputMatcher();
    explicit OutputMatcher(const std::vector<OutputRule>& rules);
    ~OutputMatcher();
    OutputMatcher(OutputMatcher&&) noexcept;
    OutputMatcher& operator=(OutputMatcher&&) noexcept;

    /// @param line  With or without its end.
    OutputKind Match(std::wstring_view line) const;

private:
    struct Rule;
    std::vector<Rule> rules_;
};
