#include "UnitCode.h"

#include <algorithm>
#include <map>
#include <set>

#include "CppText.h"
#include "TextFile.h"
#include "Xml.h"

namespace code {
namespace {

using cpp::Token;

constexpr std::string_view kSeparator =
    "//---------------------------------------------------------------------------";

[[noreturn]] void Refuse(const std::wstring& reason)
{
    throw xml::Error(reason);
}

char Lower(char c)
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

std::string Lower(std::string text)
{
    std::ranges::transform(text, text.begin(), [](char c) { return Lower(c); });
    return text;
}

bool IsName(std::string_view token)
{
    return cpp::IsWord(token.front()) && !(token.front() >= '0' && token.front() <= '9');
}

std::string LineEndOf(std::string_view text)
{
    const size_t end = text.find('\n');
    return end == std::string_view::npos || (end > 0 && text[end - 1] == '\r') ? "\r\n" : "\n";
}

size_t LineStart(std::string_view text, size_t at)
{
    return at == 0 ? 0 : text.rfind('\n', at - 1) + 1; // npos + 1 is 0
}

/// Behind the line end.
size_t NextLine(std::string_view text, size_t at)
{
    const size_t end = text.find('\n', at);
    return end == std::string_view::npos ? text.size() : end + 1;
}

std::string_view IndentAt(std::string_view text, size_t at)
{
    const size_t start = LineStart(text, at);
    const size_t end   = std::min(text.find_first_not_of(" \t", start), text.size());
    return text.substr(start, end - start);
}

void CheckEncoding(std::string_view text)
{
    if (text.starts_with("\xFF\xFE") || text.starts_with("\xFE\xFF")) {
        Refuse(L"The file is in UTF-16, which cannot be changed.");
    }
}

// --- Directives ---

struct Directive {
    size_t begin = 0;
    size_t end = 0; ///< Without the line end.
    std::string word;
    std::string rest;
    std::vector<size_t> conditions; ///< The #if, #else and so on that it is in, by their places.
};

/// The conditions at each directive; together with their places also those of the code between them.
std::vector<Directive> Directives(std::string_view text)
{
    std::vector<Directive> result;
    std::vector<size_t> open;
    cpp::ForEachPart(text, [&](cpp::Part part, std::string_view piece) {
        if (part != cpp::Part::Directive) {
            return;
        }
        Directive directive;
        directive.begin = static_cast<size_t>(piece.data() - text.data());
        const size_t last = piece.find_last_not_of(" \t\r\n");
        directive.end = directive.begin + (last == std::string_view::npos ? 0 : last + 1);
        size_t at = piece.find_first_not_of(" \t", 1);
        if (piece.front() != '#' || at == std::string_view::npos) { // what follows a comment in it
            return;
        }
        size_t end = at;
        while (end < piece.size() && cpp::IsWord(piece[end])) {
            ++end;
        }
        directive.word = piece.substr(at, end - at);
        directive.rest = piece.substr(end, directive.end - directive.begin > end ? directive.end - directive.begin - end : 0);
        const bool closes = directive.word == "endif" || directive.word == "else" || directive.word.starts_with("elif");
        if (closes && !open.empty()) {
            open.pop_back();
        }
        directive.conditions = open;
        if (directive.word.starts_with("if") || (closes && directive.word != "endif")) {
            open.push_back(directive.begin);
        }
        result.push_back(std::move(directive));
    });
    return result;
}

std::vector<size_t> ConditionsAt(const std::vector<Directive>& directives, size_t at)
{
    std::vector<size_t> conditions;
    for (const Directive& directive : directives) {
        if (directive.begin >= at) {
            break;
        }
        conditions = directive.conditions;
        if (directive.word.starts_with("if") || directive.word.starts_with("el")) {
            conditions.push_back(directive.begin);
        }
    }
    return conditions;
}

/// Whether what has the first conditions is there wherever the second ones hold.
bool Holds(const std::vector<size_t>& outer, const std::vector<size_t>& inner)
{
    return outer.size() <= inner.size() && std::equal(outer.begin(), outer.end(), inner.begin());
}

// --- Classes ---

struct Declarator {
    std::string_view name;
    size_t at = 0;    ///< Of the name.
    size_t begin = 0; ///< Of its asterisk.
};

struct Member {
    enum class Kind { Field, Method, Other };
    Kind kind = Kind::Other;
    bool published = false;
    size_t begin = 0;
    size_t end = 0;               ///< Behind the semicolon or the brace.
    std::string type;             ///< Of a field, as in the text without spaces.
    std::vector<Declarator> names; ///< Of a method only one.
};

struct Class {
    size_t begin = 0; ///< The word "class".
    size_t open = 0;  ///< Behind the brace.
    size_t close = 0; ///< The closing brace.
    std::vector<size_t> published; ///< Behind the colons of these sections.
    std::vector<Member> members;
};

/// The index of the token that closes the bracket at the index; the number of tokens if there is none.
size_t Closing(const std::vector<Token>& tokens, size_t at)
{
    int depth = 0;
    for (; at < tokens.size(); ++at) {
        const std::string_view token = tokens[at].text;
        depth += token == "(" || token == "{" || token == "[" ? 1 : token == ")" || token == "}" || token == "]" ? -1 : 0;
        if (depth == 0) {
            return at;
        }
    }
    return at;
}

/// If a class is defined at the word "class" or "struct": its name and the index of the opening brace.
std::optional<std::pair<std::string_view, size_t>> DefinitionAt(const std::vector<Token>& tokens, size_t at)
{
    if ((tokens[at].text != "class" && tokens[at].text != "struct") || (at > 0 && tokens[at - 1].text == "enum")) {
        return std::nullopt;
    }
    std::string_view name;
    for (++at; at < tokens.size(); ++at) {
        const std::string_view token = tokens[at].text;
        if (token == "__declspec" && at + 1 < tokens.size() && tokens[at + 1].text == "(") {
            at = Closing(tokens, at + 1);
        } else if (IsName(token)) {
            name = token == "final" ? name : token;
        } else {
            break;
        }
    }
    if (at < tokens.size() && tokens[at].text == ":") {
        while (at < tokens.size() && tokens[at].text != "{" && tokens[at].text != ";" && tokens[at].text != ")") {
            ++at;
        }
    }
    return !name.empty() && at < tokens.size() && tokens[at].text == "{" ? std::optional(std::pair(name, at)) : std::nullopt;
}

Member ReadMember(const std::vector<Token>& tokens, size_t first, size_t last)
{
    Member member;
    member.begin = tokens[first].at;
    member.end   = tokens[last].End();
    const auto text = [&tokens](size_t i) { return tokens[i].text; };
    for (size_t i = first; i <= last; ++i) {
        if (text(i) == "(") {
            if (i > first && IsName(text(i - 1)) && text(first) != "__property") {
                member.kind = Member::Kind::Method;
                member.names.push_back({text(i - 1), tokens[i - 1].at, tokens[i - 1].at});
            }
            return member;
        }
    }
    // Type *Name [, *Name]... ;
    size_t at = first;
    while (at < last && (IsName(text(at)) || text(at) == "::")) {
        member.type += text(at++);
    }
    if (member.type.empty() || at == last || text(at) != "*") {
        return member;
    }
    for (;;) {
        if (at + 2 > last || text(at) != "*" || !IsName(text(at + 1))) {
            member.names.clear();
            return member;
        }
        member.names.push_back({text(at + 1), tokens[at + 1].at, tokens[at].at});
        at += 2;
        if (at == last) {
            break;
        }
        if (text(at++) != ",") {
            member.names.clear();
            return member;
        }
    }
    member.kind = Member::Kind::Field;
    return member;
}

/// @param masked  See cpp::Masked(). The members refer to it.
/// Behind a macro that stands for itself, without a semicolon, as in BEGIN_MESSAGE_MAP ... END_MESSAGE_MAP(TForm);
/// otherwise the same place.
size_t AfterMacro(const std::vector<Token>& tokens, size_t at)
{
    size_t name = at;
    if (tokens[at].text == "BEGIN_MESSAGE_MAP") {
        while (name < tokens.size() && tokens[name].text != "END_MESSAGE_MAP") {
            ++name;
        }
    }
    if (name + 1 >= tokens.size() || tokens[name + 1].text != "(" ||
        std::ranges::any_of(tokens[name].text, [](char c) { return c >= 'a' && c <= 'z'; })) {
        return at;
    }
    const size_t next = Closing(tokens, name + 1) + 1;
    if (next >= tokens.size() || (tokens[next].text != "}" && !cpp::IsWord(tokens[next].text.front()))) {
        return at; // such as a constructor
    }
    return next;
}

Class ReadClass(std::string_view masked, std::string_view className)
{
    const std::vector<Token> tokens = cpp::Tokens(masked);
    const std::wstring name = FromUtf8(className);
    std::optional<size_t> found;
    size_t open = 0;
    int depth = 0;
    int depthOfClass = 0;
    for (size_t i = 0; i < tokens.size(); ++i) {
        depth += tokens[i].text == "{" ? 1 : tokens[i].text == "}" ? -1 : 0;
        const auto definition = DefinitionAt(tokens, i);
        if (!definition || definition->first != className) {
            continue;
        }
        if (found) {
            Refuse(L"The header declares the class " + name + L" more than once.");
        }
        found        = i;
        open         = definition->second;
        depthOfClass = depth;
    }
    if (!found) {
        Refuse(L"The header does not declare the class " + name + L".");
    }
    if (depthOfClass != 0) {
        Refuse(L"The class " + name + L" is inside of a namespace or another class.");
    }
    const size_t close = Closing(tokens, open);
    if (close == tokens.size()) {
        Refuse(L"The braces of the class " + name + L" do not fit together.");
    }
    Class result;
    result.begin = tokens[*found].at;
    result.open  = tokens[open].End();
    result.close = tokens[close].at;
    bool published = false;
    for (size_t i = open + 1; i < close;) {
        const std::string_view token = tokens[i].text;
        if ((token == "__published" || token == "public" || token == "protected" || token == "private") &&
            i + 1 < close && tokens[i + 1].text == ":") {
            published = token == "__published";
            if (published) {
                result.published.push_back(tokens[i + 1].End());
            }
            i += 2;
            continue;
        }
        if (token == ";") {
            ++i;
            continue;
        }
        if (const size_t after = AfterMacro(tokens, i); after != i) {
            i = after;
            continue;
        }
        // Up to the semicolon, or to the brace of a body.
        size_t last = i;
        bool body = false;
        for (; last < close; ++last) {
            const std::string_view part = tokens[last].text;
            if (part == ";") {
                break;
            }
            if (part == "(" || part == "[") {
                last = Closing(tokens, last);
            } else if (part == "{") {
                const std::string_view before = last > i ? tokens[last - 1].text : std::string_view();
                last = Closing(tokens, last);
                body = before == ")" || before == "const" || before == "override" || before == "noexcept" || before == "final" ||
                       before == "}";
                if (body && !(last + 1 < close && tokens[last + 1].text == ";")) {
                    break;
                }
                body = false;
            }
        }
        if (last >= close) {
            Refuse(L"The class " + name + L" has a declaration without an end.");
        }
        result.members.push_back(ReadMember(tokens, i, last));
        result.members.back().published = published;
        i = last + 1;
    }
    if (result.published.empty()) {
        Refuse(L"The class " + name + L" has no section __published.");
    }
    return result;
}

/// The place for a new line behind something that ends here. A comment behind it stays with it.
struct Gap {
    size_t at = 0;
    bool newLine = false; ///< The line goes on with other code, so that it has to be broken.
};

Gap GapBehind(std::string_view text, std::string_view masked, size_t at)
{
    const size_t end = NextLine(masked, at);
    if (masked.substr(at, end - at).find_first_not_of(" \t\r\n") != std::string_view::npos) {
        return {at, true};
    }
    // A comment that goes over the end of the line would swallow what comes behind it.
    size_t place = end;
    cpp::ForEachPart(text, [&](cpp::Part part, std::string_view piece) {
        const size_t begin = static_cast<size_t>(piece.data() - text.data());
        if (part == cpp::Part::Comment && begin < end && begin + piece.size() > end) {
            place = NextLine(text, begin + piece.size());
        }
    });
    if (place != end && masked.substr(end, place - end).find_first_not_of(" \t\r\n") != std::string_view::npos) {
        Refuse(L"A comment over several lines is where the declaration has to go.");
    }
    return {place, false};
}

std::string InsertLines(const std::string& text, const Gap& gap, const std::string& lines, const std::string& lineEnd)
{
    if (gap.newLine) {
        return text.substr(0, gap.at) + lineEnd + lines.substr(0, lines.size() - lineEnd.size()) + lineEnd +
               text.substr(std::min(text.find_first_not_of(" \t", gap.at), text.size()));
    }
    const bool open = gap.at > 0 && text[gap.at - 1] != '\n'; // the last line has no end
    return text.substr(0, gap.at) + (open ? lineEnd : "") + lines + text.substr(gap.at);
}

const Declarator* FindName(const Member& member, std::string_view name)
{
    const auto it = std::ranges::find(member.names, name, &Declarator::name);
    return it != member.names.end() ? &*it : nullptr;
}

/// Without the namespaces.
std::string_view Last(std::string_view type)
{
    return type.substr(type.rfind(':') + 1); // npos + 1 is 0
}

/// The last member of a kind in the first published section that is there under the same conditions as the class.
const Member* LastPublished(const Class& type, Member::Kind kind, const std::vector<Directive>& directives)
{
    const std::vector<size_t> conditions = ConditionsAt(directives, type.begin);
    const Member* last = nullptr;
    for (const Member& member : type.members) {
        if (member.published && member.kind == kind && ConditionsAt(directives, member.begin) == conditions) {
            last = &member;
        }
    }
    return last;
}

Gap StartOfPublished(std::string_view text, std::string_view masked, const Class& type,
                     const std::vector<Directive>& directives)
{
    const std::vector<size_t> conditions = ConditionsAt(directives, type.begin);
    for (const size_t at : type.published) {
        if (ConditionsAt(directives, at) == conditions) {
            return GapBehind(text, masked, at);
        }
    }
    Refuse(L"The section __published is only there under a condition (#if).");
}

// --- Uses ---

std::string LineText(std::string_view text, size_t at)
{
    const size_t begin = std::min(text.find_first_not_of(" \t", LineStart(text, at)), text.size());
    const size_t end   = std::min(text.find('\n', begin), text.size());
    std::string line(text.substr(begin, end - begin));
    line.erase(line.find_last_not_of(" \t\r") + 1);
    return line;
}

Use UseAt(std::string_view text, size_t at)
{
    return {static_cast<size_t>(std::ranges::count(text.substr(0, at), '\n')), LineText(text, at)};
}

void AddUse(std::vector<Use>& uses, Use use)
{
    if (uses.empty() || uses.back().line != use.line) {
        uses.push_back(std::move(use));
    }
}

/// Whether a name begins to be something of its own here, such as a parameter or a local variable.
bool Declares(const std::vector<Token>& tokens, size_t at)
{
    if (at == 0) {
        return false;
    }
    static const std::set<std::string_view> ends{";", "=", ",", ")", "(", "[", "{", ":"};
    if (at + 1 < tokens.size() && !ends.contains(tokens[at + 1].text)) {
        return false;
    }
    size_t before = at - 1;
    if (before > 0 && tokens[before].text == "&" && tokens[before - 1].text == "&" &&
        (before == 1 || tokens[before - 2].End() == tokens[before - 1].at) == (tokens[before].End() == tokens[at].at)) {
        return false; // "a && b", unlike "T&& a"
    }
    bool pointer = false;
    while (before > 0 && (tokens[before].text == "*" || tokens[before].text == "&" || tokens[before].text == "const")) {
        pointer = true;
        --before;
    }
    const std::string_view type = tokens[before].text;
    if (type == ">") {
        const std::string_view behind = at + 1 < tokens.size() ? tokens[at + 1].text : std::string_view();
        return pointer && (behind == ";" || behind == "=" || behind == "," || behind == ")" || behind == ":");
    }
    static const std::set<std::string_view> words{"return", "else", "delete", "new", "throw", "case", "goto", "sizeof", "do",
                                                  "not", "and", "or", "co_return", "co_await", "co_yield", "typeid", "const"};
    if (!IsName(type) || words.contains(type)) {
        return false;
    }
    if (!pointer) {
        return true; // two names in a row
    }
    // "a * b" is one, too, but only a declaration begins a statement or a parameter.
    while (before > 1 && tokens[before - 1].text == "::") {
        before -= 2;
    }
    if (before == 0) {
        return true;
    }
    const std::string_view start = tokens[before - 1].text;
    return start == ";" || start == "{" || start == "}" || start == "(" || start == "," || start == "const" ||
           start == "static" || start == "struct" || start == "class" || start == ":" || start == ")";
}

/// The variables that are pointers or references to the class, or objects of it.
std::set<std::string_view> VariablesOf(const std::vector<Token>& tokens, std::string_view className)
{
    std::set<std::string_view> variables;
    for (size_t i = 0; i < tokens.size(); ++i) {
        if (tokens[i].text != className) {
            continue;
        }
        size_t at = i + 1;
        while (at < tokens.size() && (tokens[at].text == "*" || tokens[at].text == "&" || tokens[at].text == ">" ||
                                      tokens[at].text == "const")) {
            ++at;
        }
        if (at > i + 1 && at < tokens.size() && IsName(tokens[at].text)) {
            variables.insert(tokens[at].text);
        }
    }
    // auto form = new TForm1(...)
    for (size_t i = 0; i + 4 < tokens.size(); ++i) {
        size_t at = i + 1;
        if (tokens[i].text != "auto") {
            continue;
        }
        at += tokens[at].text == "*";
        if (at + 2 < tokens.size() && tokens[at + 1].text == "=") {
            for (size_t j = at + 2; j < tokens.size() && tokens[j].text != ";" && tokens[j].text != "{"; ++j) {
                if (tokens[j].text == className) {
                    variables.insert(tokens[at].text);
                }
            }
        }
    }
    return variables;
}

struct Scope {
    enum class Kind { Space, Class, Function, Block };
    Kind kind = Kind::Space;
    std::string_view owner; ///< The class of a method or of its body.
    bool shadowed = false;  ///< A declaration in it has the name that is looked for.
};

} // namespace

void Check(std::string_view header, std::string_view className)
{
    CheckEncoding(header);
    ReadClass(cpp::Masked(header), className);
}

bool ClassHasWord(std::string_view header, std::string_view className, std::string_view word)
{
    const std::string masked = cpp::Masked(header);
    const Class type = ReadClass(masked, className);
    const std::vector<Token> tokens = cpp::Tokens(std::string_view(masked).substr(type.open, type.close - type.open));
    return std::ranges::find(tokens, word, &Token::text) != tokens.end();
}

std::string AddFields(const std::string& header, std::string_view className, const std::vector<Field>& fields)
{
    CheckEncoding(header);
    const std::string masked = cpp::Masked(header);
    const Class type = ReadClass(masked, className);
    const std::vector<Directive> directives = Directives(header);
    const std::string lineEnd = LineEndOf(header);
    const Member* last = LastPublished(type, Member::Kind::Field, directives);
    const Member* like = last ? last : LastPublished(type, Member::Kind::Method, directives);
    std::string indent(like ? IndentAt(header, like->begin) : std::string_view("\t"));
    std::string lines;
    for (const Field& field : fields) {
        bool present = false;
        for (const Member& member : type.members) {
            if (FindName(member, field.name)) {
                if (member.kind != Member::Kind::Field || !member.published || Last(member.type) != Last(field.type)) {
                    Refuse(L"The class " + FromUtf8(className) + L" already has another member named \"" +
                           FromUtf8(field.name) + L"\".");
                }
                present = true;
            }
        }
        if (!present) {
            lines += indent + field.type + " *" + field.name + ";" + lineEnd;
        }
    }
    if (lines.empty()) {
        return header;
    }
    return InsertLines(header, last ? GapBehind(header, masked, last->end) : StartOfPublished(header, masked, type, directives),
                       lines, lineEnd);
}

std::string RemoveFields(const std::string& header, std::string_view className, const std::vector<std::string>& names)
{
    CheckEncoding(header);
    const std::string masked = cpp::Masked(header);
    const Class type = ReadClass(masked, className);
    std::string result = header;
    for (auto member = type.members.rbegin(); member != type.members.rend(); ++member) {
        if (member->kind != Member::Kind::Field) {
            continue;
        }
        const auto goes = [&names](const Declarator& d) { return std::ranges::find(names, d.name) != names.end(); };
        const auto count = std::ranges::count_if(member->names, goes);
        if (count == 0) {
            continue;
        }
        if (count < std::ssize(member->names)) { // "TLabel *A, *B;"
            for (size_t i = member->names.size(); i-- > 0;) {
                const Declarator& name = member->names[i];
                if (!goes(name)) {
                    continue;
                }
                const bool kept = std::any_of(member->names.begin(), member->names.begin() + static_cast<ptrdiff_t>(i),
                                              [&goes](const Declarator& d) { return !goes(d); });
                const size_t end = name.at + name.name.size();
                if (kept) { // with the comma before it
                    const size_t comma = masked.rfind(',', name.begin);
                    result.erase(comma, end - comma);
                } else { // with the one behind it
                    result.erase(name.begin, member->names[i + 1].begin - name.begin);
                }
            }
            continue;
        }
        size_t begin = LineStart(masked, member->begin);
        size_t end   = NextLine(masked, member->end);
        if (masked.find_first_not_of(" \t", begin) != member->begin ||
            std::string_view(masked).substr(member->end, end - member->end).find_first_not_of(" \t\r\n") !=
                std::string_view::npos ||
            header.substr(member->end, end - member->end).find("/*") != std::string::npos) { // something else is there
            begin = member->begin;
            end   = member->end;
        }
        result.erase(begin, end - begin);
    }
    return result;
}

std::string AddIncludes(const std::string& header, std::string_view className, const std::vector<std::string>& units)
{
    CheckEncoding(header);
    const std::string masked = cpp::Masked(header);
    const Class type = ReadClass(masked, className);
    const std::vector<Directive> directives = Directives(header);
    const std::vector<size_t> conditions = ConditionsAt(directives, type.begin);
    std::vector<std::string> present;
    const Directive* last  = nullptr;
    const Directive* start = nullptr; // of the include guard
    for (const Directive& directive : directives) {
        if (directive.begin > type.begin) {
            break;
        }
        if (!Holds(directive.conditions, conditions)) {
            continue;
        }
        if (directive.word == "include") {
            const size_t begin = directive.rest.find_first_of("<\"");
            const size_t end   = begin == std::string::npos ? begin : directive.rest.find_first_of(">\"", begin + 1);
            if (end != std::string::npos) {
                std::string file = Lower(directive.rest.substr(begin + 1, end - begin - 1));
                present.push_back(file.substr(file.find_last_of("\\/") + 1)); // npos + 1 is 0
            }
        }
        if (directive.conditions == conditions) {
            last  = directive.word == "include" ? &directive : last;
            start = directive.word == "define" || directive.word == "pragma" ? &directive : start;
        }
    }
    const std::string lineEnd = LineEndOf(header);
    std::string lines;
    for (const std::string& unit : units) {
        const std::string file = Lower(unit) + ".hpp";
        // Older units name the header without its scope.
        const std::string bare = file.substr(file.rfind('.', file.size() - 5) + 1);
        if (std::ranges::find(present, file) == present.end() && std::ranges::find(present, bare) == present.end()) {
            lines += "#include <" + unit + ".hpp>" + lineEnd;
            present.push_back(file);
        }
    }
    if (lines.empty()) {
        return header;
    }
    const Directive* behind = last ? last : start;
    if (!behind) {
        Refuse(L"The header has no place for an #include.");
    }
    return InsertLines(header, GapBehind(header, masked, behind->end), lines, lineEnd);
}

std::string AddMethod(const std::string& header, std::string_view className, const Handler& handler)
{
    CheckEncoding(header);
    if (ClassHasWord(header, className, handler.name)) {
        Refuse(L"The class " + FromUtf8(className) + L" already has something else named \"" + FromUtf8(handler.name) + L"\".");
    }
    const std::string masked = cpp::Masked(header);
    const Class type = ReadClass(masked, className);
    const std::vector<Directive> directives = Directives(header);
    const std::string lineEnd = LineEndOf(header);
    const Member* last = LastPublished(type, Member::Kind::Method, directives);
    last = last ? last : LastPublished(type, Member::Kind::Field, directives);
    const std::string indent(last ? IndentAt(header, last->begin) : std::string_view("\t"));
    const std::string line =
        indent + handler.result + " __fastcall " + handler.name + "(" + handler.parameters + ");" + lineEnd;
    return InsertLines(header, last ? GapBehind(header, masked, last->end) : StartOfPublished(header, masked, type, directives),
                       line, lineEnd);
}

/// "\tTBase::Click(Sender);" with the names of the parameters.
std::string BaseCall(const Handler& handler)
{
    if (handler.base.empty()) {
        return {};
    }
    std::string call = (handler.result == "void" ? "\t" : "\treturn ") + handler.base + "::" + handler.name + "(";
    std::string_view last;
    bool first = true;
    const auto add = [&] {
        if (!last.empty()) {
            call += (first ? "" : ", ") + std::string(last);
            first = false;
        }
        last = {};
    };
    for (const Token& token : cpp::Tokens(handler.parameters)) {
        if (token.text == ",") {
            add();
        } else if (cpp::IsWord(token.text.front())) {
            last = token.text;
        }
    }
    add();
    return call + ");";
}

std::string AddBody(const std::string& source, std::string_view className, const Handler& handler)
{
    CheckEncoding(source);
    const std::string masked = cpp::Masked(source);
    int depth = 0;
    for (const char c : masked) {
        depth += c == '{' ? 1 : c == '}' ? -1 : 0;
    }
    if (depth != 0 || !ConditionsAt(Directives(source), source.size()).empty()) {
        Refuse(L"The braces or the conditions (#if) in the source do not fit together, so that its end is not a safe place "
               L"for a method.");
    }
    const std::string lineEnd = LineEndOf(source);
    const size_t last = source.find_last_not_of(" \t\r\n");
    size_t at = last == std::string::npos ? 0 : NextLine(source, last);
    std::string added;
    if (at > 0 && source[at - 1] != '\n') {
        added += lineEnd;
    }
    if (last == std::string::npos || !LineText(source, last).starts_with("//--")) {
        added += std::string(kSeparator) + lineEnd;
    }
    added += handler.result + " __fastcall " + std::string(className) + "::" + handler.name + "(" + handler.parameters + ")" +
             lineEnd + "{" + lineEnd + BaseCall(handler) + lineEnd + "}" + lineEnd + std::string(kSeparator) + lineEnd;
    if (at == source.size()) {
        added += lineEnd;
    }
    return source.substr(0, at) + added + source.substr(at);
}

std::optional<size_t> FindBody(std::string_view source, std::string_view className, std::string_view method)
{
    const std::string masked = cpp::Masked(source);
    const std::vector<Token> tokens = cpp::Tokens(masked);
    int depth = 0;
    for (size_t i = 0; i + 3 < tokens.size(); ++i) {
        depth += tokens[i].text == "{" ? 1 : tokens[i].text == "}" ? -1 : 0;
        if (tokens[i].text != className || tokens[i + 1].text != "::" || tokens[i + 2].text != method ||
            tokens[i + 3].text != "(" || (i > 0 && (tokens[i - 1].text == "&" || tokens[i - 1].text == "("))) {
            continue;
        }
        size_t at = Closing(tokens, i + 3);
        while (at < tokens.size() && tokens[at].text != "{" && tokens[at].text != ";") {
            ++at;
        }
        if (at < tokens.size() && tokens[at].text == "{") {
            const size_t next = NextLine(source, tokens[at].at);
            return next < source.size() ? next : tokens[i].at;
        }
    }
    return std::nullopt;
}

std::optional<size_t> FindDeclaration(std::string_view header, std::string_view className, std::string_view method)
{
    const std::string masked = cpp::Masked(header);
    for (const Member& member : ReadClass(masked, className).members) {
        if (member.kind == Member::Kind::Method) {
            if (const Declarator* name = FindName(member, method)) {
                return name->at;
            }
        }
    }
    return std::nullopt;
}

Uses FindUses(std::string_view text, std::string_view className, std::string_view variable, std::string_view member)
{
    Uses uses;
    if (text.find(member) == std::string_view::npos) {
        return uses;
    }
    const std::string masked = cpp::Masked(text);
    const std::vector<Token> tokens = cpp::Tokens(masked);
    std::set<std::string_view> variables = VariablesOf(tokens, className);
    variables.insert(variable);
    variables.insert("this");

    // Whether what stands before "->" or "." is an object of the class.
    const auto isObject = [&](size_t behind) {
        const std::string_view last = tokens[behind].text;
        if (last != ")" && last != "]") {
            const std::string_view before = behind > 0 ? tokens[behind - 1].text : std::string_view();
            return variables.contains(last) && before != "->" && before != "." && before != "::";
        }
        // A cast such as ((TForm1*)Owner) or dynamic_cast<TForm1*>(Owner)
        int depth = 0;
        size_t at = behind;
        for (;; --at) {
            depth += tokens[at].text == ")" || tokens[at].text == "]" ? 1 : tokens[at].text == "(" || tokens[at].text == "[" ? -1 : 0;
            if (depth == 0 || at == 0) {
                break;
            }
        }
        if (at > 0 && tokens[at - 1].text == ">") {
            size_t open = at - 1;
            while (open > 0 && tokens[open].text != "<") {
                --open;
            }
            return tokens[open + 1].text == className;
        }
        return at + 4 < behind && tokens[at + 1].text == "(" && tokens[at + 2].text == className && tokens[at + 3].text == "*" &&
               tokens[at + 4].text == ")";
    };

    std::vector<Scope> scopes;
    size_t head = 0; // where the statement begins that may be followed by a brace
    const auto shadowed = [&scopes] { return std::ranges::any_of(scopes, &Scope::shadowed); };
    for (size_t i = 0; i < tokens.size(); ++i) {
        const std::string_view token = tokens[i].text;
        if (token == "{") {
            Scope scope;
            const bool inside = !scopes.empty() && scopes.back().kind != Scope::Kind::Space;
            scope.owner = scopes.empty() ? std::string_view() : scopes.back().owner;
            scope.kind  = inside ? Scope::Kind::Block : Scope::Kind::Space;
            bool shadows = false;
            for (size_t j = head; j < i; ++j) {
                if (const auto definition = DefinitionAt(tokens, j); definition && definition->second == i) {
                    scope.kind  = Scope::Kind::Class;
                    scope.owner = definition->first;
                    break;
                }
                if (tokens[j].text == "(" && scope.kind != Scope::Kind::Function && (!inside || scopes.back().kind == Scope::Kind::Class)) {
                    scope.kind = Scope::Kind::Function;
                    size_t name = j > head ? j - 1 : j;
                    name -= name > head && tokens[name - 1].text == "~";
                    if (!inside && name > head + 1 && tokens[name - 1].text == "::") {
                        scope.owner = tokens[name - 2].text;
                    }
                }
                shadows = shadows || (tokens[j].text == member && Declares(tokens, j));
            }
            scope.shadowed = shadows && scope.kind != Scope::Kind::Class;
            scopes.push_back(scope);
            head = i + 1;
            continue;
        }
        if (token == "}") {
            if (!scopes.empty()) {
                scopes.pop_back();
            }
            head = i + 1;
            continue;
        }
        if (token == ";") {
            head = i + 1;
            continue;
        }
        if (token != member) {
            continue;
        }
        const std::string_view before = i > 0 ? tokens[i - 1].text : std::string_view();
        bool sure = false;
        if ((before == "->" || before == ".") && i > 1) {
            sure = isObject(i - 2);
        } else if (before == "::") {
            sure = i > 1 && tokens[i - 2].text == className;
        } else if (Declares(tokens, i)) {
            const bool field = !scopes.empty() && scopes.back().kind == Scope::Kind::Class && scopes.back().owner == className;
            if (field) {
                continue; // the declaration itself, or a parameter
            }
            if (!scopes.empty() && scopes.back().kind != Scope::Kind::Space) {
                scopes.back().shadowed = true;
            }
        } else {
            // In the list of a constructor the scope is not open yet.
            std::string_view owner = scopes.empty() ? std::string_view() : scopes.back().owner;
            bool hidden = shadowed();
            if (scopes.empty() || scopes.back().kind == Scope::Kind::Space) {
                for (size_t j = head; j + 3 < i; ++j) {
                    if (tokens[j].text == className && tokens[j + 1].text == "::") {
                        owner = className;
                    }
                }
                for (size_t j = head; j < i; ++j) {
                    hidden = hidden || (tokens[j].text == member && Declares(tokens, j));
                }
            }
            sure = owner == className && !hidden;
        }
        if (sure) {
            uses.places.push_back(tokens[i].at);
            AddUse(uses.sure, UseAt(text, tokens[i].at));
        } else if (before == "->" || before == "." || before == "::") { // otherwise it is a variable for sure
            AddUse(uses.unclear, UseAt(text, tokens[i].at));
        }
    }
    // A macro may be used anywhere.
    for (const Directive& directive : Directives(text)) {
        if (directive.word == "define" && HasWord(directive.rest, member)) {
            AddUse(uses.unclear, UseAt(text, directive.begin));
        }
    }
    return uses;
}

std::string Rename(const std::string& text, std::string_view className, std::string_view variable, std::string_view from,
                   std::string_view to)
{
    CheckEncoding(text);
    std::vector<size_t> places = FindUses(text, className, variable, from).places;
    const std::string masked = cpp::Masked(text);
    const std::vector<Token> tokens = cpp::Tokens(masked);
    const bool declared = [&] {
        for (size_t i = 0; i < tokens.size(); ++i) {
            if (const auto definition = DefinitionAt(tokens, i); definition && definition->first == className) {
                return true;
            }
        }
        return false;
    }();
    if (declared) {
        for (const Member& member : ReadClass(masked, className).members) {
            if (member.kind == Member::Kind::Field) {
                if (const Declarator* name = FindName(member, from)) {
                    places.push_back(name->at);
                }
            }
        }
    }
    std::ranges::sort(places, std::greater());
    std::string result = text;
    for (const size_t place : places) {
        result.replace(place, from.size(), to);
    }
    return result;
}

bool HasWord(std::string_view text, std::string_view word)
{
    for (size_t at = 0; (at = text.find(word, at)) != std::string_view::npos; at += word.size()) {
        if ((at == 0 || !cpp::IsWord(text[at - 1])) && (at + word.size() == text.size() || !cpp::IsWord(text[at + word.size()]))) {
            return true;
        }
    }
    return false;
}

std::vector<Use> FindWord(std::string_view text, std::string_view word)
{
    std::vector<Use> uses;
    if (!HasWord(text, word)) {
        return uses;
    }
    const std::string masked = cpp::Masked(text);
    for (const Token& token : cpp::Tokens(masked)) {
        if (token.text == word) {
            AddUse(uses, UseAt(text, token.at));
        }
    }
    return uses;
}

} // namespace code
