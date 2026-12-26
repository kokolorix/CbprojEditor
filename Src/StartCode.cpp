#include "StartCode.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <map>
#include <optional>

#include "CppText.h"
#include "Unit.h"
#include "Xml.h"

namespace startcode {
namespace {

using cpp::Part;
using cpp::Token;

/// In the order in which C++Builder writes them.
enum class Kind { Initialize, TaskBar, Style, Title, HelpFile, Create, Run };

struct Statement {
    Kind kind{};
    size_t begin = 0;      ///< With the namespace in front of it.
    size_t end = 0;        ///< Behind the semicolon.
    size_t valueBegin = 0; ///< What is assigned or passed.
    size_t valueEnd = 0;
    size_t block = 0;      ///< The place of the brace around it.
    std::vector<size_t> blocks;   ///< The places of all braces around it.
    bool conditional = false;     ///< The block around it is that of an "if" or the like.
    bool alone = false;    ///< Not behind a condition.
    std::string name;      ///< Of the form.
};

/// A line, or the lines of a statement.
struct Line {
    size_t begin = 0;
    size_t end = 0;     ///< Behind the line end.
    bool only = false;  ///< Nothing but the statement and a comment is on it.
};

struct Directive {
    size_t begin = 0;
    size_t end = 0;
    std::string_view text;
};

struct Source {
    std::string code; ///< Without comments, texts and directives.
    std::vector<Statement> statements;
    std::vector<Directive> directives;

    std::vector<const Statement*> Of(Kind kind) const
    {
        std::vector<const Statement*> result;
        for (const Statement& statement : statements) {
            if (statement.kind == kind) {
                result.push_back(&statement);
            }
        }
        return result;
    }
};

bool IsName(const Token& token)
{
    return cpp::IsWord(token.text.front()) && !(token.text.front() >= '0' && token.text.front() <= '9');
}

/// The names in __classid(TForm1), &Form1; empty if it is something else.
std::string CreatedForm(std::string_view arguments)
{
    const std::vector<Token> tokens = cpp::Tokens(arguments);
    size_t at = 0;
    const auto is = [&](std::string_view text) { return at < tokens.size() && tokens[at].text == text && (++at, true); };
    const auto qualified = [&]() -> std::string {
        is("::");
        std::string name;
        while (at < tokens.size() && IsName(tokens[at])) {
            name = tokens[at++].text;
            if (!is("::")) {
                return name;
            }
        }
        return {};
    };
    if (!is("__classid") || !is("(") || qualified().empty() || !is(")") || !is(",") || !is("&")) {
        return {};
    }
    std::string name = qualified();
    return at == tokens.size() ? name : std::string();
}

Source Parse(const std::string& text)
{
    Source source;
    source.code = cpp::Masked(text);
    size_t place = 0;
    cpp::ForEachPart(text, [&](Part part, std::string_view piece) {
        if (part == Part::Directive) {
            source.directives.push_back({place, place + piece.size(), piece});
        }
        place += piece.size();
    });

    const std::vector<Token> tokens = cpp::Tokens(source.code);
    const auto is = [&tokens](size_t i, std::string_view word) { return i < tokens.size() && tokens[i].text == word; };
    std::vector<size_t> blocks{0};
    std::vector<bool> conditional{false};
    for (size_t i = 0; i < tokens.size(); ++i) {
        if (is(i, "{")) {
            // The parameters of the function have a parenthesis in front of the brace as well, but no block around.
            conditional.push_back(blocks.size() > 1 && i > 0 && (is(i - 1, ")") || is(i - 1, "else")));
            blocks.push_back(tokens[i].at);
        } else if (is(i, "}") && blocks.size() > 1) {
            blocks.pop_back();
            conditional.pop_back();
        }
        std::optional<Kind> kind;
        size_t value = 0; // the token before it
        if (is(i, "Application") && is(i + 1, "->")) {
            if (is(i + 2, "Initialize") && is(i + 3, "(")) {
                kind = Kind::Initialize;
            } else if (is(i + 2, "Run") && is(i + 3, "(")) {
                kind = Kind::Run;
            } else if (is(i + 2, "CreateForm") && is(i + 3, "(")) {
                kind = Kind::Create;
            } else if (is(i + 2, "MainFormOnTaskBar") && is(i + 3, "=") && !is(i + 4, "=")) {
                kind = Kind::TaskBar;
            } else if (is(i + 2, "Title") && is(i + 3, "=") && !is(i + 4, "=")) {
                kind = Kind::Title;
            } else if (is(i + 2, "HelpFile") && is(i + 3, "=") && !is(i + 4, "=")) {
                kind = Kind::HelpFile;
            }
            value = i + 3;
        } else if (is(i, "TStyleManager") && is(i + 1, "::") && (is(i + 2, "TrySetStyle") || is(i + 2, "SetStyle")) &&
                   is(i + 3, "(")) {
            kind  = Kind::Style;
            value = i + 3;
        }
        if (!kind) {
            continue;
        }
        Statement statement;
        statement.kind  = *kind;
        statement.block = blocks.back();
        statement.blocks = blocks;
        statement.conditional = conditional.back();
        size_t first = i;
        while (first > 0 && is(first - 1, "::")) {
            first -= first > 1 && IsName(tokens[first - 2]) ? 2 : 1;
        }
        statement.begin = tokens[first].at;
        statement.alone = first == 0 || is(first - 1, ";") || is(first - 1, "{") || is(first - 1, "}");
        size_t last = value;
        while (last < tokens.size() && !is(last, ";") && !is(last, "{") && !is(last, "}")) {
            ++last;
        }
        if (!is(last, ";")) {
            continue; // an error in the text
        }
        statement.end = tokens[last].End();
        const bool call = is(value, "(");
        statement.valueBegin = tokens[value].End();
        statement.valueEnd   = call ? tokens[last - 1].at : tokens[last].at;
        if (call && (last - 1 <= value || !is(last - 1, ")"))) {
            statement.valueEnd = statement.valueBegin;
            statement.alone    = false;
        }
        if (*kind == Kind::Create) {
            statement.name = CreatedForm(std::string_view(source.code)
                                             .substr(statement.valueBegin, statement.valueEnd - statement.valueBegin));
        }
        source.statements.push_back(std::move(statement));
        i = last;
    }
    return source;
}

Line LineOf(const std::string& text, const Source& source, const Statement& statement)
{
    Line line;
    line.begin = statement.begin == 0 ? 0 : text.rfind('\n', statement.begin - 1) + 1; // npos + 1 is 0
    line.end   = std::min(text.find('\n', statement.end), text.size() - 1) + 1;
    constexpr std::string_view space = " \t\r\n";
    const std::string_view before = std::string_view(text).substr(line.begin, statement.begin - line.begin);
    const std::string_view after  = std::string_view(source.code).substr(statement.end, line.end - statement.end);
    line.only = before.find_first_not_of(space) == std::string_view::npos &&
                after.find_first_not_of(space) == std::string_view::npos &&
                // A comment that goes on in the next line would lose its start.
                std::string_view(text).substr(statement.end, line.end - statement.end).find("/*") == std::string_view::npos;
    return line;
}

std::string LineEnd(const std::string& text)
{
    return text.find("\r\n") != std::string::npos || text.find('\n') == std::string::npos ? "\r\n" : "\n";
}

std::string IndentOf(const std::string& text, const Line& line)
{
    return text.substr(line.begin, text.find_first_not_of(" \t", line.begin) - line.begin);
}

// --- Texts ---

/// A text in the source, such as L"Demo" or _D("Demo").
struct Literal {
    size_t begin = 0; ///< Behind the quote.
    size_t end = 0;
    std::wstring text;
};

std::optional<Literal> FindLiteral(const std::string& source, size_t begin, size_t end)
{
    const std::string_view all = std::string_view(source).substr(begin, end - begin);
    const size_t open  = all.find('"');
    const size_t close = all.rfind('"');
    if (open == std::string_view::npos || close == open) {
        return std::nullopt;
    }
    const auto without = [](std::string_view text) {
        std::string result(text);
        std::erase_if(result, [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; });
        return result;
    };
    const std::string before = without(all.substr(0, open));
    const std::string after  = without(all.substr(close + 1));
    constexpr std::array<std::string_view, 5> macros{"_D(", "_T(", "_TEXT(", "TEXT(", "L("};
    if (!((after.empty() && (before.empty() || before == "L" || before == "u")) ||
          (after == ")" && std::ranges::find(macros, before) != macros.end()))) {
        return std::nullopt;
    }
    std::string bytes;
    const std::string_view inner = all.substr(open + 1, close - open - 1);
    for (size_t i = 0; i < inner.size(); ++i) {
        if (inner[i] == '"') {
            return std::nullopt; // several texts
        }
        if (inner[i] == '\\') {
            if (++i == inner.size() || (inner[i] != '\\' && inner[i] != '"' && inner[i] != '\'')) {
                return std::nullopt; // a character that cannot be typed into a field
            }
        }
        bytes += inner[i];
    }
    return Literal{begin + open + 1, begin + close, cpp::Decode(bytes, cpp::CodePageOf(source))};
}

std::string Escaped(const std::string& text)
{
    std::string result;
    for (const char c : text) {
        if (c == '\\' || c == '"') {
            result += '\\';
        }
        result += c;
    }
    return result;
}

const Statement* Anchor(const Source& source)
{
    const std::vector<const Statement*> initialize = source.Of(Kind::Initialize);
    return initialize.size() == 1 && initialize.front()->alone ? initialize.front() : nullptr;
}

/// Whether nothing but Application->Initialize() depends on a condition, so that all the rest is behind its block.
bool IsGuarded(const Source& source)
{
    const Statement& anchor = *Anchor(source);
    const std::vector<const Statement*> run = source.Of(Kind::Run);
    return anchor.conditional &&
           std::ranges::none_of(run, [&anchor](const Statement* other) { return other->block == anchor.block; });
}

Value ReadValue(const std::string& text, const Source& source, Kind kind)
{
    const std::vector<const Statement*> all = source.Of(kind);
    if (all.empty()) {
        return {{}, IsGuarded(source)}; // there is no place for it
    }
    const Statement& statement = *all.front();
    if (const auto literal = FindLiteral(text, statement.valueBegin, statement.valueEnd)) {
        return {literal->text, all.size() > 1 || !statement.alone || statement.block != Anchor(source)->block};
    }
    const std::string raw = text.substr(statement.valueBegin, statement.valueEnd - statement.valueBegin);
    std::wstring expression = cpp::Decode(raw, cpp::CodePageOf(text));
    expression.erase(0, expression.find_first_not_of(L" \t\r\n"));
    expression.erase(expression.find_last_not_of(L" \t\r\n") + 1); // npos + 1 is 0
    return {expression, true};
}

/// Behind which line a statement goes that is not there yet.
Line LineBefore(const std::string& text, const Source& source, Kind kind)
{
    const Statement* anchor = Anchor(source);
    Line line = LineOf(text, source, *anchor);
    for (const Statement& statement : source.statements) {
        if (statement.kind < kind && statement.kind != Kind::Initialize && statement.alone &&
            statement.block == anchor->block && statement.begin > anchor->begin) {
            line = LineOf(text, source, statement);
        }
    }
    return line;
}

/// Adds the headers that the style needs, behind the last include at the top.
std::string AddStyleHeaders(const std::string& text)
{
    const Source source = Parse(text);
    const size_t start = source.statements.empty() ? text.size() : source.statements.front().begin;
    std::string missing;
    size_t at = 0;
    for (const char* header : {"Vcl.Styles.hpp", "Vcl.Themes.hpp"}) {
        int conditions = 0;
        bool found = false;
        for (const Directive& directive : source.directives) {
            std::string name(directive.text.substr(1));
            name.erase(0, name.find_first_not_of(" \t"));
            conditions += name.starts_with("if") ? 1 : name.starts_with("endif") ? -1 : 0;
            if (conditions == 0 && directive.end <= start && !name.starts_with("endif")) {
                at = text[directive.end - 1] == '\n' ? directive.end
                                                     : std::min(text.find('\n', directive.end), text.size() - 1) + 1;
            }
            std::ranges::transform(name, name.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
            std::string wanted(header);
            std::ranges::transform(wanted, wanted.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
            found = found || (name.starts_with("include") && name.find(wanted) != std::string::npos);
        }
        if (!found) {
            missing += std::string("#include <") + header + ">" + LineEnd(text);
        }
    }
    return text.substr(0, at) + missing + text.substr(at);
}

std::string WriteValue(const std::string& text, Kind kind, const std::wstring& value)
{
    const Source source = Parse(text);
    const std::string encoded = Escaped(cpp::Encode(value, cpp::CodePageOf(text)));
    const std::vector<const Statement*> all = source.Of(kind);
    if (!all.empty()) {
        const Statement& statement = *all.front();
        if (value.empty()) {
            const Line line = LineOf(text, source, statement);
            return line.only ? text.substr(0, line.begin) + text.substr(line.end)
                             : text.substr(0, statement.begin) + text.substr(statement.end);
        }
        const auto literal = FindLiteral(text, statement.valueBegin, statement.valueEnd);
        return text.substr(0, literal->begin) + encoded + text.substr(literal->end);
    }
    const Line before = LineBefore(text, source, kind);
    const std::string quoted = '"' + encoded + '"';
    const std::string line = IndentOf(text, before) +
                             (kind == Kind::Style   ? "TStyleManager::TrySetStyle(" + quoted + ")"
                              : kind == Kind::Title ? "Application->Title = " + quoted
                                                    : "Application->HelpFile = " + quoted) +
                             ';' + LineEnd(text);
    std::string result = text.substr(0, before.end) + line + text.substr(before.end);
    return kind == Kind::Style ? AddStyleHeaders(result) : result;
}

// --- Forms ---

/// Where the first form gets created.
struct Place {
    size_t at = 0;
    std::string indent;
};

/// What is behind the block with a guarded Application->Initialize().
std::optional<Place> BehindCondition(const std::string& text, const Source& source, const Statement& anchor)
{
    int depth = 0;
    for (const Token& token : cpp::Tokens(std::string_view(source.code).substr(anchor.end))) {
        depth += token.text == "{" ? 1 : token.text == "}" ? -1 : 0;
        if (depth < 0) {
            Statement brace;
            brace.begin = anchor.end + token.at;
            brace.end   = brace.begin + 1;
            const Line line = LineOf(text, source, brace);
            const std::vector<Token> next = cpp::Tokens(std::string_view(source.code).substr(line.end));
            if (!line.only || next.empty() || next.front().text == "else") {
                return std::nullopt;
            }
            return Place{line.end, IndentOf(text, line)};
        }
    }
    return std::nullopt;
}

/// In front of Application->Run(), as the code before it can prepare what the forms need, but not behind code that
/// uses them.
///
/// @param names  Of the forms.
std::optional<Place> FirstPlace(const std::string& text, const Source& source, const std::vector<std::string>& names)
{
    const bool guarded = IsGuarded(source);
    const Statement& anchor = *Anchor(source);
    Place first;
    if (guarded) {
        const std::optional<Place> behind = BehindCondition(text, source, anchor);
        if (!behind) {
            return std::nullopt;
        }
        first = *behind;
    } else {
        const Line before = LineBefore(text, source, Kind::Create);
        first = {before.end, IndentOf(text, before)};
    }
    const std::vector<const Statement*> all = source.Of(Kind::Run);
    const size_t block = guarded ? anchor.blocks[anchor.blocks.size() - 2] : anchor.block;
    if (all.size() != 1 || !all.front()->alone || all.front()->block != block || all.front()->begin < first.at ||
        !LineOf(text, source, *all.front()).only ||
        std::ranges::any_of(source.directives, [&](const Directive& directive) {
            return directive.begin >= first.at && directive.begin < all.front()->begin;
        })) {
        return first;
    }
    const std::string_view code = std::string_view(source.code).substr(first.at, all.front()->begin - first.at);
    int depth = 0; // in braces and parentheses
    size_t statement = std::string_view::npos;
    bool ended = true;
    for (const Token& token : cpp::Tokens(code)) {
        if (ended && token.text != "else" && token.text != "catch") {
            statement = first.at + token.at;
        }
        ended = false;
        if (token.text == "RegisterFormFamily" || token.text == "MainForm" ||
            std::ranges::find(names, token.text) != names.end()) {
            const size_t line = text.rfind('\n', statement) + 1;
            const bool only = text.find_first_not_of(" \t", line) == statement;
            return only ? Place{line, text.substr(line, statement - line)} : first;
        }
        if (token.text == "{" || token.text == "(") {
            ++depth;
        } else if (token.text == "}" || token.text == ")") {
            --depth;
        }
        ended = depth == 0 && (token.text == ";" || token.text == "}");
    }
    const Line run = LineOf(text, source, *all.front());
    return Place{run.begin, IndentOf(text, run)};
}

std::wstring FormsProblem(const std::string& text, const Source& source)
{
    const Statement& anchor = *Anchor(source);
    const std::vector<const Statement*> all = source.Of(Kind::Create);
    if (all.empty()) {
        return !FirstPlace(text, source, {}) ? L"it calls Application->Initialize() only under a condition" : L"";
    }
    for (size_t i = 0; i < all.size(); ++i) {
        const Statement& statement = *all[i];
        if (statement.name.empty()) {
            return L"it creates a form in an unusual way";
        }
        if (!statement.alone) {
            return L"it creates " + cpp::Decode(statement.name, CP_ACP) + L" only under a condition";
        }
        // A service has Application->Initialize() alone behind a condition.
        if (statement.block != all.front()->block ||
            std::ranges::find(anchor.blocks, statement.block) == anchor.blocks.end()) {
            return L"it creates " + cpp::Decode(statement.name, CP_ACP) + L" in another block than that with Application->Initialize()";
        }
        if (!LineOf(text, source, statement).only) {
            return L"creating " + cpp::Decode(statement.name, CP_ACP) + L" shares its line with other code";
        }
        if (i > 0 && std::string_view(source.code)
                             .substr(all[i - 1]->end, statement.begin - all[i - 1]->end)
                             .find_first_not_of(" \t\r\n") != std::string_view::npos) {
            return L"it has other code between the forms that it creates";
        }
    }
    const bool directive = std::ranges::any_of(source.directives, [&all](const Directive& other) {
        return other.begin > all.front()->begin && other.end < all.back()->end;
    });
    return directive ? L"it has a directive between the forms that it creates" : L"";
}

std::string WriteForms(const std::string& text, const std::vector<std::wstring>& wanted)
{
    const Source source = Parse(text);
    const std::vector<const Statement*> all = source.Of(Kind::Create);
    const UINT codePage = cpp::CodePageOf(text);
    std::vector<std::string> names;
    for (const std::wstring& name : wanted) {
        names.push_back(cpp::Encode(name, codePage));
    }
    std::map<std::string, std::string> lines;
    std::vector<Line> kept; // the places of those that stay, which are filled in the wanted order
    std::vector<std::pair<Line, std::string>> edits;
    std::string indent;
    // A service has another Application, whose namespace is named everywhere.
    const Statement& anchor = *Anchor(source);
    std::string prefix = text.substr(anchor.begin, text.find("Application", anchor.begin) - anchor.begin);
    for (const Statement* statement : all) {
        const Line line = LineOf(text, source, *statement);
        lines[statement->name] = text.substr(line.begin, line.end - line.begin);
        indent = IndentOf(text, line);
        prefix = text.substr(statement->begin, text.find("Application", statement->begin) - statement->begin);
        if (std::ranges::find(names, statement->name) != names.end()) {
            kept.push_back(line);
        } else {
            edits.push_back({line, {}});
        }
    }
    size_t end = 0; // where new ones go
    if (!all.empty()) {
        end = LineOf(text, source, *all.back()).end;
    } else {
        const Place place = FirstPlace(text, source, names).value(); // checked before
        end    = place.at;
        indent = place.indent;
    }
    std::string added;
    for (size_t i = 0; i < names.size(); ++i) {
        const auto line = lines.find(names[i]);
        const std::string create = line != lines.end()
                                       ? line->second
                                       : indent + prefix + "Application->CreateForm(__classid(T" + names[i] + "), &" +
                                             names[i] + ");" + LineEnd(text);
        if (i < kept.size()) {
            edits.push_back({kept[i], create});
        } else {
            added += create;
        }
    }
    edits.push_back({{end, end}, added});
    std::ranges::stable_sort(edits, {}, [](const auto& edit) { return edit.first.begin; });
    std::string result = text;
    for (auto edit = edits.rbegin(); edit != edits.rend(); ++edit) {
        result.replace(edit->first.begin, edit->first.end - edit->first.begin, edit->second);
    }
    return result;
}

bool Contains(const std::vector<std::wstring>& names, const std::wstring& name)
{
    return std::ranges::find(names, name) != names.end();
}

} // namespace

bool Start::IsModule(const std::wstring& name) const
{
    return Contains(modules, name);
}

std::wstring Start::MainForm() const
{
    const auto it = std::ranges::find_if(created, [this](const std::wstring& name) { return !IsModule(name); });
    return it == created.end() ? std::wstring() : *it;
}

void Start::SetMainForm(const std::wstring& name)
{
    std::erase(created, name);
    std::erase(others, name);
    const auto it = std::ranges::find_if(created, [this](const std::wstring& other) { return !IsModule(other); });
    created.insert(it, name);
}

Start Read(const std::string& text)
{
    Start start;
    if (text.starts_with("\xFF\xFE") || text.starts_with("\xFE\xFF")) {
        start.problem = L"it is in UTF-16";
        return start;
    }
    const Source source = Parse(text);
    const Statement* anchor = Anchor(source);
    if (!anchor || !LineOf(text, source, *anchor).only) {
        start.problem = L"it has no single line with Application->Initialize()";
        return start;
    }
    start.title        = ReadValue(text, source, Kind::Title);
    start.helpFile     = ReadValue(text, source, Kind::HelpFile);
    start.style        = ReadValue(text, source, Kind::Style);
    start.formsProblem = FormsProblem(text, source);
    const UINT codePage = cpp::CodePageOf(text);
    for (const Statement* statement : source.Of(Kind::Create)) {
        const std::wstring name = cpp::Decode(statement->name, codePage);
        if (!name.empty()) {
            if (Contains(start.created, name) && start.formsProblem.empty()) {
                start.formsProblem = L"it creates " + name + L" twice";
            }
            start.created.push_back(name);
        }
    }
    for (const unit::UsedForm& form : unit::UsedForms(text)) {
        const std::wstring name = cpp::Decode(form.name, codePage);
        if (form.designClass == "TFrame") {
            continue;
        }
        if (!form.designClass.empty()) { // C++Builder names the class if it is no form
            start.modules.push_back(name);
        }
        if (!Contains(start.created, name) && !Contains(start.others, name)) {
            start.others.push_back(name);
        }
    }
    return start;
}

std::string Write(const std::string& text, const Start& wanted)
{
    const Start present = Read(text);
    std::string result = text;
    const auto check = [](const std::wstring& problem) {
        if (!problem.empty()) {
            throw xml::Error(L"The main source cannot be changed, as " + problem + L'.');
        }
    };
    const auto write = [&](Kind kind, const Value& before, const Value& after) {
        if (before.text != after.text) {
            check(present.problem);
            check(before.fixed ? L"the value is not a plain text" : L"");
            result = WriteValue(result, kind, after.text);
        }
    };
    write(Kind::Style, present.style, wanted.style);
    write(Kind::Title, present.title, wanted.title);
    write(Kind::HelpFile, present.helpFile, wanted.helpFile);
    if (present.created != wanted.created) {
        check(present.problem);
        check(present.formsProblem);
        result = WriteForms(result, wanted.created);
    }
    return result;
}

} // namespace startcode
