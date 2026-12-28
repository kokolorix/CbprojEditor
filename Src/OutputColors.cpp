#include "OutputColors.h"

#define SUPPRESS_LEGACY_ICU_HEADER_WARNINGS // icu.h needs a newer Windows 10, see icuin.lib below
#include <icui18n.h>

#include <algorithm>
#include <cwchar>
#include <format>
#include <iterator>
#include <optional>
#include <system_error>
#include <utility>

#include "Project.h"
#include "TextFile.h"
#include "Xml.h"

#pragma comment(lib, "icuin.lib") // part of Windows

namespace {

constexpr wchar_t kRoot[] = L"CbprojEditor";

// By the values of OutputKind.
constexpr const wchar_t* kNames[]{L"Text",     L"Success",  L"Error",    L"Warning", L"Information",
                                  L"Custom 1", L"Custom 2", L"Custom 3", L"Custom 4"};
static_assert(std::size(kNames) == kOutputKinds);

/// For one line, in steps of about a millisecond. A pattern that takes longer does not match.
constexpr int32_t kTimeLimit = 20;

struct CloseRegex {
    void operator()(URegularExpression* regex) const { uregex_close(regex); }
};
using Regex = std::unique_ptr<URegularExpression, CloseRegex>;

const UChar* IcuText(std::wstring_view text)
{
    return reinterpret_cast<const UChar*>(text.data());
}

Regex Compile(const std::wstring& pattern, bool ignoreCase, UErrorCode& status)
{
    status = U_ZERO_ERROR;
    Regex regex(uregex_open(IcuText(pattern), static_cast<int32_t>(pattern.size()),
                            ignoreCase ? static_cast<uint32_t>(UREGEX_CASE_INSENSITIVE) : 0u, nullptr, &status));
    if (U_FAILURE(status)) {
        return nullptr;
    }
    uregex_setTimeLimit(regex.get(), kTimeLimit, &status);
    return regex;
}

/// "#RRGGBB", or nothing if it is something else.
std::optional<COLORREF> ParseColor(std::wstring_view text)
{
    if (text.size() != 7 || text.front() != L'#' ||
        text.find_first_not_of(L"0123456789abcdefABCDEF", 1) != std::wstring_view::npos) {
        return std::nullopt;
    }
    const unsigned long value = std::wcstoul(std::wstring(text.substr(1)).c_str(), nullptr, 16);
    return RGB(value >> 16 & 0xFF, value >> 8 & 0xFF, value & 0xFF);
}

std::wstring ColorText(COLORREF color)
{
    return std::format(L"#{:02X}{:02X}{:02X}", GetRValue(color), GetGValue(color), GetBValue(color));
}

std::optional<size_t> KindFromName(std::wstring_view name)
{
    const auto found = std::ranges::find_if(kNames, [name](const wchar_t* other) { return EqualNoCase(other, name); });
    return found == std::end(kNames) ? std::nullopt : std::optional(static_cast<size_t>(found - std::begin(kNames)));
}

xml::Node MakeNode(const wchar_t* name)
{
    xml::Node node;
    node.name = name;
    return node;
}

} // namespace

const wchar_t* OutputKindName(OutputKind kind)
{
    return kNames[static_cast<size_t>(kind)];
}

OutputColors DefaultOutputColors()
{
    using enum OutputKind;
    OutputColors colors;
    // Made from those of VSColorOutput. As the whole line gets the color, a pattern needs no ".*" at its ends.
    colors.rules = {
        {LR"(\+\+\+>)", Custom1, false},
        {LR"([tc]sc\.exe)", Text, false},
        {LR"(=====|-----|Projects build report|Status    \| Project \[Config\|platform\])", Custom4, false},
        {LR"(\b0 error.+\b0 warning)", Success},
        {LR"(^\s*0 error\(s\)\s*$)", Success},
        {LR"(^\s*0 warning\(s\)\s*$)", Success},
        {LR"(\b0 failed|Succeeded)", Success},
        // Not the switch /errorReport, a file such as Error.cpp, or a warning that has one of the words in its text.
        {LR"(^(?!.*(warning\s[a-z]+\d+:|: warning:|\[\w+ warning\])).*((?<!/)error(?!')|fail|crit|failed|exception)[^\w.\-+])", Error},
        {LR"(exception:|stack trace:|EXEC : error)", Error},
        {LR"(^\s+at\s)", Error},
        {LR"((\W|^)(warning|warn)\W)", Warning},
        {LR"((\W|^)(information|info)\W)", Information},
        {LR"(Could not find file)", Error},
        {LR"(failed)", Error},
        {LR"(\*\*\*\*)", Custom2, false},
        {LR"(CPU Load|Number of threads:.+)", Custom1, false},
        {L"\u2713", Success, false}, // a check mark
        {L"\u25EF", Custom2, false}, // a large circle
    };
    // The light ones are those of VSColorOutput, the dark ones the same hues on a dark background.
    colors.light = {RGB(128, 128, 128), RGB(0, 128, 0),    RGB(255, 0, 0),   RGB(218, 165, 32), RGB(0, 0, 139),
                    RGB(255, 140, 0),   RGB(238, 130, 238), RGB(128, 0, 128), RGB(128, 128, 0)};
    colors.dark  = {RGB(170, 170, 170), RGB(106, 190, 106), RGB(255, 110, 110), RGB(229, 192, 80), RGB(110, 170, 240),
                    RGB(255, 160, 70),  RGB(238, 140, 238), RGB(190, 140, 230), RGB(190, 190, 90)};
    return colors;
}

OutputColors ReadOutputColors(const std::filesystem::path& file)
{
    OutputColors colors = DefaultOutputColors();
    std::error_code error;
    if (!std::filesystem::exists(file, error)) {
        return colors;
    }
    const xml::Node root = xml::Load(file, xml::Space::Keep); // a pattern can begin with a space
    if (root.name != kRoot) {
        throw xml::Error(L"The file is not one of CbprojEditor.");
    }
    if (const xml::Node* list = root.Child(L"Colors")) {
        for (const xml::Node& node : list->children) {
            if (const std::optional<size_t> kind = KindFromName(node.Attribute(L"Kind"))) {
                colors.light[*kind] = ParseColor(node.Attribute(L"Light")).value_or(colors.light[*kind]);
                colors.dark[*kind]  = ParseColor(node.Attribute(L"Dark")).value_or(colors.dark[*kind]);
            }
        }
    }
    if (const xml::Node* list = root.Child(L"Rules")) {
        colors.rules.clear();
        for (const xml::Node& node : list->children) {
            if (const std::optional<size_t> kind = KindFromName(node.Attribute(L"Kind")); kind && node.name == L"Rule") {
                colors.rules.push_back({node.text, static_cast<OutputKind>(*kind),
                                        !EqualNoCase(node.Attribute(L"IgnoreCase"), L"false")});
            }
        }
    }
    return colors;
}

std::wstring WriteOutputColors(const std::filesystem::path& file, const OutputColors& colors)
{
    try {
        ReadOutputColors(file);
    } catch (const xml::Error& error) {
        return error.Message();
    }
    std::error_code error;
    if (colors == DefaultOutputColors()) {
        std::filesystem::remove(file, error);
        return error ? L"The file cannot be deleted." : std::wstring();
    }
    xml::Node list = MakeNode(L"Colors");
    for (size_t i = 0; i < kOutputKinds; ++i) {
        xml::Node node = MakeNode(L"Color");
        node.attributes = {{L"Kind", kNames[i]}, {L"Light", ColorText(colors.light[i])}, {L"Dark", ColorText(colors.dark[i])}};
        list.children.push_back(std::move(node));
    }
    xml::Node rules = MakeNode(L"Rules");
    for (const OutputRule& rule : colors.rules) {
        xml::Node node = MakeNode(L"Rule");
        node.attributes = {{L"Kind", OutputKindName(rule.kind)}, {L"IgnoreCase", rule.ignoreCase ? L"true" : L"false"}};
        std::ranges::copy_if(rule.pattern, std::back_inserter(node.text), // without what XML does not have
                             [](wchar_t c) { return c >= L' ' || c == L'\t'; });
        rules.children.push_back(std::move(node));
    }
    xml::Node root = MakeNode(kRoot);
    root.children  = {std::move(list), std::move(rules)};
    std::filesystem::create_directories(file.parent_path(), error);
    return WriteFileBytes(file, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n" + xml::Write(root));
}

std::wstring PatternError(const std::wstring& pattern)
{
    if (pattern.empty()) {
        return L"This rule needs a pattern.";
    }
    UErrorCode status = U_ZERO_ERROR;
    if (Compile(pattern, false, status)) {
        return {};
    }
    switch (status) {
    case U_REGEX_MISMATCHED_PAREN:
        return L"The pattern is not valid: a parenthesis has no counterpart.";
    case U_REGEX_MISSING_CLOSE_BRACKET:
        return L"The pattern is not valid: the bracket ] is missing.";
    case U_REGEX_BAD_ESCAPE_SEQUENCE:
        return L"The pattern is not valid: there is no such character after a backslash.";
    case U_REGEX_LOOK_BEHIND_LIMIT:
        return L"The pattern is not valid: what (?<= or (?<! looks for needs a limited length, without * or +.";
    default:
        return L"The pattern is not a valid regular expression.";
    }
}

struct OutputMatcher::Rule {
    Regex regex;
    OutputKind kind;
};

OutputMatcher::OutputMatcher() = default;
OutputMatcher::~OutputMatcher() = default;
OutputMatcher::OutputMatcher(OutputMatcher&&) noexcept = default;
OutputMatcher& OutputMatcher::operator=(OutputMatcher&&) noexcept = default;

OutputMatcher::OutputMatcher(const std::vector<OutputRule>& rules)
{
    for (const OutputRule& rule : rules) {
        UErrorCode status = U_ZERO_ERROR;
        if (Regex regex = rule.pattern.empty() ? nullptr : Compile(rule.pattern, rule.ignoreCase, status)) {
            rules_.push_back({std::move(regex), rule.kind});
        }
    }
}

OutputKind OutputMatcher::Match(std::wstring_view line) const
{
    // Always with one line end, so that "failed[^\w]" also finds the word at the end of a line.
    std::wstring text(line.substr(0, line.find_last_not_of(L"\r\n") + 1)); // npos + 1 == 0 for an empty line
    text += L'\n';
    for (const Rule& rule : rules_) {
        UErrorCode status = U_ZERO_ERROR;
        uregex_setText(rule.regex.get(), IcuText(text), static_cast<int32_t>(text.size()), &status);
        if (uregex_find(rule.regex.get(), 0, &status) && U_SUCCESS(status)) {
            return rule.kind;
        }
    }
    return OutputKind::Text;
}
