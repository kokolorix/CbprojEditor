#include "Completion.h"

#include <algorithm>
#include <tuple>

#include "CppText.h"

namespace symbols {
namespace {

constexpr size_t kMaxDeclaration = 600; // bytes
constexpr size_t kMaxComment     = 500;

char Lower(char c)
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

bool IsSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::string_view Trim(std::string_view text)
{
    while (!text.empty() && IsSpace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && IsSpace(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

struct Part {
    size_t begin = 0;
    size_t end = 0;
};

/// The end of the declaration: that of the parameters, or where the value or the body of something else begins.
size_t EndOf(std::string_view code, size_t at, bool function)
{
    int depth = 0;
    for (size_t i = at; i < code.size(); ++i) {
        const char c = code[i];
        if (c == '(' || c == '[') {
            ++depth;
        } else if (c == ')' || c == ']') {
            if (--depth <= 0 && c == ')' && function) {
                const std::string_view behind = Trim(code.substr(i + 1, 20));
                return behind.starts_with("const") ? code.find("const", i) + 5 : i + 1;
            }
        } else if (depth == 0 && (c == ';' || c == '{' || c == '=' || c == ',' || c == '}')) {
            return i;
        }
    }
    return code.size();
}

/// The text of comments, without their marks and lines such as "//-----". Only what comes before the first tag of Doxygen
/// but @brief.
void AddComment(std::string& comment, std::string_view text, bool& ended)
{
    if (text.ends_with("*/")) {
        text.remove_suffix(2);
    }
    while (!text.empty() && !ended) {
        const size_t end = std::min(text.find('\n'), text.size());
        std::string_view line = Trim(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
        while (!line.empty() && (line.front() == '/' || line.front() == '*' || line.front() == '!' || line.front() == '<')) {
            line.remove_prefix(1);
        }
        line = Trim(line);
        if (line.starts_with("@brief") || line.starts_with("\\brief")) {
            line = Trim(line.substr(6));
        } else if (line.starts_with('@') || line.starts_with('\\')) {
            ended = true;
            break;
        }
        // "void ShowMessage(...)/* overload */;" in the headers of C++Builder
        if (line != "overload" && std::ranges::any_of(line, [](char c) { return cpp::IsWord(c); })) {
            comment += (comment.empty() ? "" : " ") + std::string(line);
        }
    }
}

} // namespace

std::optional<size_t> Matches(std::string_view name, std::string_view typed)
{
    if (typed.size() > name.size()) {
        return std::nullopt;
    }
    if (name.starts_with(typed)) {
        return 0;
    }
    const auto same = [](char a, char b) { return Lower(a) == Lower(b); };
    if (std::ranges::equal(name.substr(0, typed.size()), typed, same)) {
        return 1;
    }
    if (typed.size() < 2) {
        return std::nullopt;
    }
    // The beginnings of its words: "BC" and "ButCli" in "ButtonClick"
    const auto isBegin = [&name](size_t i) {
        const auto upper = [](char c) { return c >= 'A' && c <= 'Z'; };
        return i == 0 || (upper(name[i]) && (!upper(name[i - 1]) || (i + 1 < name.size() && name[i + 1] >= 'a' && name[i + 1] <= 'z'))) ||
               (name[i - 1] == '_' && name[i] != '_');
    };
    if (same(name.front(), typed.front())) {
        size_t found = 1;
        bool on = true; // the letter before was one of them
        for (size_t i = 1; i < name.size() && found < typed.size(); ++i) {
            on = same(name[i], typed[found]) && (on || isBegin(i));
            found += on ? 1 : 0;
        }
        if (found == typed.size()) {
            return 2;
        }
    }
    const auto part = std::ranges::search(name, typed, same);
    return part.empty() ? std::nullopt : std::optional<size_t>(isBegin(static_cast<size_t>(part.begin() - name.begin())) ? 3 : kPart);
}

bool IsBefore(std::string_view a, std::string_view b)
{
    const size_t count = std::min(a.size(), b.size());
    for (size_t i = 0; i < count; ++i) {
        if (Lower(a[i]) != Lower(b[i])) {
            return Lower(a[i]) < Lower(b[i]);
        }
    }
    return a.size() != b.size() ? a.size() < b.size() : a < b;
}

void Sort(std::vector<Completion>& items, std::string_view typed)
{
    const auto key = [typed](const Completion& item) { return std::tuple(item.name != typed, item.rank, typed.empty() ? 0 : item.distance); }; // without letters by the alphabet
    std::ranges::sort(items, [&key](const Completion& a, const Completion& b) {
        const auto left  = key(a);
        const auto right = key(b);
        return left != right ? left < right : IsBefore(a.name, b.name);
    });
}

Description DescriptionAt(std::string_view text, size_t at, std::string_view name)
{
    Description description;
    if (at >= text.size() || !text.substr(at).starts_with(name)) {
        return description;
    }
    // The strings belong to it, such as default values, but not the comments.
    std::string code(text.size(), ' ');
    std::vector<Part> comments;
    cpp::ForEachPart(text, [&](cpp::Part part, std::string_view piece) {
        const auto begin = static_cast<size_t>(piece.data() - text.data());
        if (part == cpp::Part::Comment) {
            comments.push_back({begin, begin + piece.size()});
        } else if (part != cpp::Part::Directive) {
            std::ranges::copy(piece, code.begin() + static_cast<std::ptrdiff_t>(begin));
        }
    });
    size_t begin = at;
    for (int depth = 0; begin > 0; --begin) {
        const char c = code[begin - 1];
        depth += c == ')' || c == '>' ? 1 : c == '(' || c == '<' ? -1 : 0;
        const bool label = c == ':' && (begin < 2 || code[begin - 2] != ':') && code[begin] != ':';
        if (c == ';' || c == '{' || c == '}' || (label && depth == 0)) {
            break;
        }
    }
    while (begin < at && IsSpace(code[begin])) {
        ++begin;
    }
    const size_t bracket = code.find_first_not_of(" \t\r\n", at + name.size());
    const bool function  = bracket != code.npos && code[bracket] == '(';
    const size_t end     = EndOf(code, at + name.size(), function);

    // In one line
    std::string& line = description.declaration;
    size_t open = std::string::npos;
    for (size_t i = begin; i < std::min(end, begin + kMaxDeclaration); ++i) {
        if (function && i == bracket) {
            while (!line.empty() && line.back() == ' ') {
                line.pop_back();
            }
            open = line.size();
        }
        if (!IsSpace(code[i])) {
            line += code[i];
        } else if (!line.empty() && line.back() != ' ' && line.back() != '(') {
            line += ' ';
        }
    }
    line = Trim(line);
    if (open != std::string::npos) {
        int depth = 0;
        size_t first = open + 1;
        char quote   = 0;
        for (size_t i = open; i < line.size(); ++i) {
            const char c = line[i];
            if (quote || c == '"' || c == '\'') {
                quote = !quote ? c : c == quote && line[i - 1] != '\\' ? 0 : quote;
                continue;
            }
            if (c == '(' || c == '<' || c == '[' || c == '{') {
                ++depth;
            } else if (c == ')' || c == '>' || c == ']' || c == '}') {
                --depth;
            }
            if ((c == ',' && depth == 1) || (c == ')' && depth == 0)) {
                first += first < i && line[first] == ' ' ? 1 : 0;
                if (first < i && line.compare(first, i - first, "void") != 0) {
                    description.parameters.emplace_back(first, i);
                }
                first = i + 1;
                if (depth == 0) {
                    break;
                }
            }
        }
    }

    // The comments directly before it, and one behind it in the same line
    std::vector<Part> own;
    size_t next = begin;
    for (auto it = comments.rbegin(); it != comments.rend(); ++it) {
        if (it->end > next) {
            continue;
        }
        const std::string_view between = text.substr(it->end, next - it->end);
        const size_t start = text.rfind('\n', it->begin) + 1; // npos + 1 is 0
        if (!Trim(between).empty() || std::ranges::count(between, '\n') != 1 ||
            !Trim(text.substr(start, it->begin - start)).empty()) { // that of what is before it
            break;
        }
        own.insert(own.begin(), *it);
        next = it->begin;
    }
    const size_t lineEnd = std::min(text.find('\n', end), text.size());
    for (const Part& part : comments) {
        if (own.empty() && part.begin >= end && part.begin < lineEnd) {
            own.push_back(part);
            break;
        }
    }
    bool ended = false;
    for (const Part& part : own) {
        AddComment(description.comment, text.substr(part.begin, part.end - part.begin), ended);
    }
    if (description.comment.size() > kMaxComment) {
        size_t cut = description.comment.rfind(' ', kMaxComment);
        description.comment.resize(cut == std::string::npos ? 0 : cut);
        description.comment += " ...";
    }
    return description;
}

} // namespace symbols
