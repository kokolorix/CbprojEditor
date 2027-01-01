#include "Symbols.h"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

namespace symbols {
namespace {

using Token = cpp::Token;
using Kind  = Symbol::Kind;

template <size_t Count>
bool In(std::string_view text, const std::array<std::string_view, Count>& list)
{
    return std::ranges::find(list, text) != list.end();
}

constexpr std::array<std::string_view, 60> kKeywords{
    "alignas",  "alignof",   "asm",       "break",     "case",     "catch",         "class",     "const_cast", "continue",
    "co_await", "co_return", "co_yield",  "decltype",  "default",  "delete",        "do",        "dynamic_cast", "else",
    "enum",     "explicit",  "export",    "extern",    "false",    "for",           "friend",    "goto",       "if",
    "inline",   "namespace", "new",       "noexcept",  "nullptr",  "operator",      "private",   "protected",  "public",
    "register", "reinterpret_cast", "requires", "return", "sizeof", "static_assert", "static_cast", "struct",  "switch",
    "template", "this",      "throw",     "true",      "try",      "typedef",       "typeid",    "typename",   "union",
    "using",    "virtual",   "while",     "__published", "__property", "NULL"};

/// They may stand in a type, but are no name.
constexpr std::array<std::string_view, 38> kTypeWords{
    "auto",       "bool",     "char",     "char8_t",  "char16_t",   "char32_t",   "const",       "constexpr", "consteval",
    "constinit",  "double",   "float",    "int",      "long",       "mutable",    "short",       "signed",    "static",
    "thread_local", "unsigned", "void",   "volatile", "wchar_t",    "__int64",    "__int32",     "__int16",   "__int8",
    "__fastcall", "__cdecl",  "__stdcall", "__closure", "__thread", "__pascal",   "__restrict",  "__msfastcall", "__vectorcall",
    "final",      "override"};

/// Of these the type of a variable has no use.
constexpr std::array<std::string_view, 27> kSpecifiers{
    "const",   "constexpr", "consteval", "constinit", "mutable",    "static",    "volatile",  "extern",    "inline",
    "virtual", "explicit",  "friend",    "typename",  "register",   "thread_local", "__fastcall", "__cdecl", "__stdcall",
    "__pascal", "__closure", "__thread", "__restrict", "__msfastcall", "__vectorcall", "struct", "class", "enum"};

constexpr std::array<std::string_view, 4> kClassWords{"class", "struct", "union", "__interface"};

/// "PACKAGE", "DELPHICLASS", "DECLSPEC_DENUM", but not a type parameter such as "T".
bool LooksLikeMacro(std::string_view name)
{
    return name.size() > 2 && std::ranges::none_of(name, [](char c) { return c >= 'a' && c <= 'z'; });
}

bool IsWordToken(std::string_view token)
{
    return cpp::IsWord(token.front()) && !(token.front() >= '0' && token.front() <= '9');
}

/// Puts words together as one writes them, with a space only between two of them.
void Append(std::string& text, std::string_view token)
{
    if (!text.empty() && cpp::IsWord(text.back()) && cpp::IsWord(token.front())) {
        text += ' ';
    }
    text += token;
}

/// The type in a part of a declaration, without what does not belong to it, such as "static".
std::string TypeText(const Tokens& tokens, size_t begin, size_t end)
{
    std::string type;
    for (size_t i = begin; i < end; ++i) {
        const std::string_view token = tokens[i].text;
        if (In(token, kSpecifiers)) {
            continue;
        }
        if ((token == "__declspec" || token == "__attribute__" || token == "alignas") && i + 1 < end &&
            tokens[i + 1].text == "(") {
            i = std::min(MatchForward(tokens, i + 1), end);
            continue;
        }
        // PACKAGE TForm1: a macro before the type
        if (LooksLikeMacro(token) && i + 1 < end && IsWordToken(tokens[i + 1].text) && !In(tokens[i + 1].text, kSpecifiers)) {
            continue;
        }
        Append(type, token);
    }
    return type;
}

/// The end of template arguments that begin at "<", or the end if it is a comparison.
size_t SkipAngles(const Tokens& tokens, size_t open, size_t end)
{
    int depth = 0;
    for (size_t i = open; i < end; ++i) {
        const std::string_view token = tokens[i].text;
        if (token == "<") {
            ++depth;
        } else if (token == ">") {
            if (--depth == 0) {
                return i;
            }
        } else if (token == "(" || token == "[" || token == "{") {
            i = MatchForward(tokens, i);
        } else if (token == ";" || token == ")" || token == "}") {
            break;
        }
    }
    return end;
}

struct Name {
    size_t token = 0;  ///< The last part, or "operator" or the "~".
    size_t begin = 0;  ///< Where the scope begins.
    std::string name;
    std::string scope; ///< Without template arguments.
};

/// The name with its scope whose last part ends before a token.
std::optional<Name> NameBefore(const Tokens& tokens, size_t begin, size_t end)
{
    if (end <= begin || !IsWordToken(tokens[end - 1].text)) {
        return std::nullopt;
    }
    Name name;
    name.token = end - 1;
    name.name  = tokens[end - 1].text;
    if (name.token > begin && tokens[name.token - 1].text == "~") {
        --name.token;
        name.name.insert(0, 1, '~');
    }
    size_t at = name.token;
    while (at > begin + 1 && tokens[at - 1].text == "::") {
        size_t part = at - 2;
        if (tokens[part].text == ">") {
            int depth = 0;
            for (;; --part) {
                depth += tokens[part].text == ">" ? 1 : tokens[part].text == "<" ? -1 : 0;
                if (depth == 0 || part == begin) {
                    break;
                }
            }
            if (part == begin) {
                break;
            }
            --part;
        }
        if (!IsWordToken(tokens[part].text) || In(tokens[part].text, kTypeWords)) {
            break;
        }
        name.scope = name.scope.empty() ? std::string(tokens[part].text) : std::string(tokens[part].text) + "::" + name.scope;
        at = part;
    }
    name.begin = at;
    return name;
}

struct Parameters {
    std::string types;
    uint16_t least = 0;
    uint16_t most = 0;
};

/// @param open  The bracket.
Parameters ParseParameters(const Tokens& tokens, size_t open, size_t close)
{
    Parameters result;
    bool optional = false;
    const auto take = [&](size_t begin, size_t end) {
        size_t last = begin;
        for (int depth = 0; last < end; ++last) {
            const std::string_view token = tokens[last].text;
            depth += token == "<" || token == "(" ? 1 : token == ">" || token == ")" ? -1 : 0;
            if (token == "=" && depth <= 0) {
                break;
            }
        }
        if (begin == last || (last == begin + 1 && tokens[begin].text == "void")) {
            return;
        }
        if (tokens[begin].text == ".") { // three of them
            result.types += result.types.empty() ? "..." : ",...";
            result.most = UINT16_MAX;
            return;
        }
        optional = optional || last < end;
        std::string type;
        size_t words = 0; // that can be a type
        for (size_t i = begin; i < last; ++i) {
            const std::string_view token = tokens[i].text;
            if (token == "[") { // int a[3]
                Append(type, "*");
                i = MatchForward(tokens, i);
                continue;
            }
            if (In(token, kSpecifiers) || (i + 1 < last && tokens[i + 1].text == "::") || token == "::") {
                continue;
            }
            if (IsWordToken(token)) {
                const std::string_view next = i + 1 < last ? tokens[i + 1].text : std::string_view();
                if (words > 0 && !In(token, kTypeWords) && (next.empty() || next == "[") &&
                    tokens[i - 1].text != "<" && tokens[i - 1].text != ",") { // the name of the parameter
                    continue;
                }
                ++words;
            }
            Append(type, token);
        }
        result.types += (result.types.empty() ? "" : ",") + type;
        result.most = static_cast<uint16_t>(std::min<int>(result.most + 1, UINT16_MAX - 1));
        if (!optional) {
            result.least = result.most;
        }
    };
    size_t begin = open + 1;
    for (size_t i = begin; i < close; ++i) {
        const std::string_view token = tokens[i].text;
        if (token == "(" || token == "[" || token == "{") {
            i = MatchForward(tokens, i);
        } else if (token == "<") {
            const size_t end = SkipAngles(tokens, i, close);
            i = end == close ? i : end;
        } else if (token == ",") {
            take(begin, i);
            begin = i + 1;
        }
    }
    if (begin < close) {
        take(begin, close);
    }
    return result;
}

/// Whether what is in the brackets behind a name are arguments and not parameters: "const String Name("x");".
bool AreArguments(const Tokens& tokens, size_t open, size_t close)
{
    if (open + 1 >= close) {
        return false;
    }
    const std::string_view first = tokens[open + 1].text;
    return first == "\"" || first == "'" || first == "&" || first == "-" || first == "*" || first == "(" || first == "new" ||
           first == "this" || first == "true" || first == "false" || first == "nullptr" || first == "NULL" ||
           (first.front() >= '0' && first.front() <= '9') ||
           (open + 2 < close && (tokens[open + 2].text == "." || tokens[open + 2].text == "->" || tokens[open + 2].text == "("));
}

class Parser {
public:
    Parser(FileSymbols& file, std::string_view text) : file_(file), text_(text) {}

    void Run()
    {
        cpp::ForEachPart(text_, [this](cpp::Part part, std::string_view piece) { Split(part, piece); });
        Scan();
        for (const Scope& scope : state_.scopes) { // while something is typed, a brace may be missing
            if (scope.symbol != kNone) {
                file_.symbols[scope.symbol].end = text_.size() + 1;
            }
        }
        SetPositions();
    }

private:
    enum class Mark : uint8_t { None, If, Never, Else, End };
    struct Item {
        Token token;
        Mark mark = Mark::None;
    };
    struct Scope {
        enum class Kind : uint8_t { Namespace, Class, Enum, Body } kind = Kind::Namespace;
        std::string name;    ///< With those around it.
        std::string own;     ///< Only the last part; empty if it has none.
        size_t symbol = kNone; ///< Whose end is that of the scope.
        size_t first = 0;    ///< The number of symbols when it began.
        bool type = false;   ///< Declared after "typedef".
        Symbol::Access access = Symbol::Access::Public; ///< Of what is declared next.
    };
    struct State {
        std::vector<Scope> scopes;
        Tokens statement;
        int open = 0; ///< Brackets in the statement.
    };
    struct Branch {
        State before;
        std::optional<State> first; ///< After the first branch.
    };
    static constexpr size_t kNone = static_cast<size_t>(-1);
    static constexpr size_t kMaxScopes = 500;

    // --- Splitting ---

    void Split(cpp::Part part, std::string_view piece)
    {
        const size_t at = static_cast<size_t>(piece.data() - text_.data());
        if (part == cpp::Part::Code) {
            for (const Token& token : cpp::Tokens(piece)) {
                items_.push_back({{token.text, token.at + at}});
            }
        } else if (part == cpp::Part::String) {
            // The prefix of a string is no word.
            if (!items_.empty() && items_.back().token.End() == at) {
                const std::string_view prefix = items_.back().token.text;
                if (prefix == "L" || prefix == "u" || prefix == "U" || prefix == "u8" || prefix.ends_with('R')) {
                    items_.pop_back();
                }
            }
            items_.push_back({{piece.substr(0, 1), at}});
        } else if (part == cpp::Part::Directive) {
            Directive(piece, at);
        }
    }

    /// See Include::needs. Of a condition that can hold without the macro nothing.
    static std::string_view NeededMacro(std::string_view condition)
    {
        if (condition.find('!') != condition.npos || condition.find("||") != condition.npos) {
            return {};
        }
        for (const Token& token : cpp::Tokens(condition)) {
            if (token.text.starts_with("INC_") && token.text.ends_with("_HEADERS")) {
                return token.text;
            }
        }
        return {};
    }

    void Directive(std::string_view piece, size_t at)
    {
        size_t begin = piece.find_first_not_of("# \t");
        if (begin == piece.npos) {
            return;
        }
        const auto wordAt = [&piece](size_t from) {
            size_t end = from;
            while (end < piece.size() && cpp::IsWord(piece[end])) {
                ++end;
            }
            return piece.substr(from, end - from);
        };
        const std::string_view word = wordAt(begin);
        size_t next = piece.find_first_not_of(" \t", begin + word.size());
        if (word == "include" || word == "import") {
            const size_t end = next == piece.npos ? next : piece.find_first_of(piece[next] == '<' ? ">\n" : "\"\n", next + 1);
            if (end != piece.npos && (piece[next] == '<' || piece[next] == '"') && piece[end] != '\n') {
                const auto needed = std::ranges::find_if(needs_, [](std::string_view macro) { return !macro.empty(); });
                file_.includes.push_back({file_.Keep(piece.substr(next + 1, end - next - 1)), at + next + 1,
                                          needed == needs_.end() ? std::string_view() : file_.Keep(*needed)});
            }
        } else if (word == "define" && next != piece.npos) {
            if (const std::string_view name = wordAt(next); !name.empty()) {
                Symbol symbol;
                symbol.name       = file_.Keep(name);
                symbol.at         = at + next;
                symbol.kind       = Kind::Macro;
                symbol.definition = true;
                file_.symbols.push_back(symbol);
            }
        } else if (word.starts_with("if")) {
            const bool never = word == "if" && next != piece.npos && wordAt(next) == "0";
            items_.push_back({{piece, at}, never ? Mark::Never : Mark::If});
            needs_.push_back(word == "ifndef" ? std::string_view() : NeededMacro(piece));
        } else if (word.starts_with("el")) {
            if (!needs_.empty()) {
                needs_.back() = word == "else" ? std::string_view() : NeededMacro(piece);
            }
            items_.push_back({{piece, at}, Mark::Else});
        } else if (word == "endif") {
            items_.push_back({{piece, at}, Mark::End});
            if (!needs_.empty()) {
                needs_.pop_back();
            }
        }
    }

    // --- Scanning ---

    void Scan()
    {
        for (size_t i = 0; i < items_.size(); ++i) {
            const Item& item = items_[i];
            if (item.mark != Mark::None) {
                i = Condition(i);
                continue;
            }
            Take(item.token);
        }
    }

    /// Each branch begins with what was open before the first one; after the last one it goes on as after the first.
    size_t Condition(size_t i)
    {
        switch (items_[i].mark) {
        case Mark::Never: { // without the code up to #else
            branches_.push_back({state_, std::nullopt});
            int depth = 0;
            for (++i; i < items_.size(); ++i) {
                const Mark mark = items_[i].mark;
                if (depth == 0 && (mark == Mark::Else || mark == Mark::End)) {
                    if (mark == Mark::End) {
                        branches_.pop_back();
                    }
                    return i;
                }
                depth += mark == Mark::If || mark == Mark::Never ? 1 : mark == Mark::End ? -1 : 0;
            }
            return i;
        }
        case Mark::If:
            branches_.push_back({state_, std::nullopt});
            break;
        case Mark::Else:
            if (!branches_.empty()) {
                Branch& branch = branches_.back();
                if (!branch.first) {
                    branch.first = std::move(state_);
                }
                state_ = branch.before;
            }
            break;
        case Mark::End:
            if (!branches_.empty()) {
                if (branches_.back().first) {
                    state_ = std::move(*branches_.back().first);
                }
                branches_.pop_back();
            }
            break;
        default:
            break;
        }
        return i;
    }

    void Take(const Token& token)
    {
        const std::string_view text = token.text;
        const Tokens& statement = state_.statement;
        if (!state_.scopes.empty() && state_.scopes.back().kind == Scope::Kind::Body) {
            if (text == "{") {
                Open({Scope::Kind::Body, {}, {}});
            } else if (text == "}") {
                Close(token);
            }
            return;
        }
        if (!state_.scopes.empty() && state_.scopes.back().kind == Scope::Kind::Enum) {
            TakeEnumerator(token);
            return;
        }
        // The standard libraries of C++Builder and Visual C++, and libc++, open the namespace std with a macro.
        if (text == "_STD_BEGIN" || text == "_LIBCPP_BEGIN_NAMESPACE_STD") {
            Open({Scope::Kind::Namespace, Inside("std"), "std"});
            return;
        }
        if (text == "_STD_END" || text == "_LIBCPP_END_NAMESPACE_STD") {
            Clear();
            Close(token);
            return;
        }
        if (state_.open > 0) { // in brackets everything belongs to the statement
            Push(token);
            return;
        }
        if (text == ";") {
            Declare(false);
            Clear();
        } else if (text == "{") {
            Begin(token);
        } else if (text == "}") {
            Clear();
            Close(token);
        } else if (text == ":" && statement.size() <= 2 && !statement.empty() && IsAccess(statement.front().text)) {
            if (!state_.scopes.empty()) {
                const std::string_view access = statement.front().text;
                state_.scopes.back().access = access == "private"     ? Symbol::Access::Private
                                              : access == "protected" ? Symbol::Access::Protected
                                                                      : Symbol::Access::Public;
            }
            Clear();
        } else {
            Push(token);
        }
    }

    /// Adds to the statement and counts the open brackets. An initializer in braces counts as well, see Begin().
    void Push(const Token& token)
    {
        const std::string_view text = token.text;
        state_.open += text == "(" || text == "[" || text == "{" ? 1 : text == ")" || text == "]" || text == "}" ? -1 : 0;
        state_.statement.push_back(token);
    }

    void Clear()
    {
        state_.open = 0;
        state_.statement.clear();
    }

    static bool IsAccess(std::string_view word)
    {
        return word == "public" || word == "private" || word == "protected" || word == "__published" || word == "signals" ||
               word == "__automated";
    }

    std::string Inside(const std::string& name) const
    {
        const std::string outer = state_.scopes.empty() ? std::string() : state_.scopes.back().name;
        return outer.empty() ? name : name.empty() ? outer : outer + "::" + name;
    }

    void Open(Scope scope)
    {
        if (state_.scopes.size() < kMaxScopes) {
            scope.first = file_.symbols.size();
            state_.scopes.push_back(std::move(scope));
        } else {
            ++tooDeep_;
        }
        Clear();
    }

    void Close(const Token& brace)
    {
        if (tooDeep_ > 0) {
            --tooDeep_;
            return;
        }
        if (state_.scopes.empty()) {
            return;
        }
        const Scope scope = std::move(state_.scopes.back());
        state_.scopes.pop_back();
        if (scope.symbol != kNone) {
            file_.symbols[scope.symbol].end = brace.End();
        }
        if (scope.kind == Scope::Kind::Class || scope.kind == Scope::Kind::Enum) {
            closed_ = scope; // what follows up to the semicolon has this type
            closedAt_ = brace.at;
        }
    }

    // --- Declarations ---

    Symbol& Add(Kind kind, const Token& name, std::string_view text, const std::string& scope, bool definition)
    {
        Symbol symbol;
        symbol.name       = file_.Keep(text);
        symbol.scope      = file_.Keep(scope);
        symbol.at         = name.at;
        symbol.kind       = kind;
        symbol.definition = definition;
        symbol.access     = state_.scopes.empty() ? Symbol::Access::Public : state_.scopes.back().access;
        return file_.symbols.emplace_back(symbol);
    }

    void TakeEnumerator(const Token& token)
    {
        const Tokens& statement = state_.statement;
        const std::string_view text = token.text;
        if (text == "}" && state_.open <= 0) {
            Clear();
            Close(token);
        } else if (text == "," && state_.open <= 0) {
            Clear();
        } else {
            if (statement.empty() && IsWordToken(text)) {
                Add(Kind::Enumerator, token, text, state_.scopes.back().name, true);
            }
            Push(token);
        }
    }

    /// Behind macros without a semicolon, such as "_DELPHI_END_STL_INCLUDES", if what follows cannot belong to them.
    static size_t SkipMacros(const Tokens& s, size_t at)
    {
        size_t next = at;
        while (next < s.size() && IsWordToken(s[next].text) && LooksLikeMacro(s[next].text)) {
            ++next;
            if (next < s.size() && s[next].text == "(") {
                next = MatchForward(s, next) + 1;
            }
        }
        constexpr std::array<std::string_view, 9> kBeginnings{"namespace", "class", "struct", "union", "enum",
                                                              "typedef",   "using", "template", "extern"};
        return next < s.size() && In(s[next].text, kBeginnings) ? next : at;
    }

    /// Where the declaration begins, behind "template <...>" and attributes.
    static size_t SkipPrefix(const Tokens& s)
    {
        size_t at = 0;
        for (;;) {
            if (at + 1 < s.size() && s[at].text == "template" && s[at + 1].text == "<") {
                at = SkipAngles(s, at + 1, s.size()) + 1;
            } else if (at + 1 < s.size() && s[at].text == "[" && s[at + 1].text == "[") {
                at = MatchForward(s, at) + 1;
            } else if (at < s.size() && (s[at].text == "export" || (s[at].text == "extern" && at + 1 < s.size() && s[at + 1].text == "\""))) {
                at += s[at].text == "export" ? 1 : 2;
            } else if (const size_t behind = SkipMacros(s, at); behind > at) {
                at = behind;
            } else {
                return std::min(at, s.size());
            }
        }
    }

    /// A brace at the level of declarations.
    void Begin(const Token& brace)
    {
        const Tokens& s = state_.statement;
        const size_t at = SkipPrefix(s);
        if (at == s.size()) { // extern "C" {
            Open({Scope::Kind::Namespace, Inside({}), {}});
            return;
        }
        size_t first = at;
        while (first < s.size() && (s[first].text == "inline" || s[first].text == "static" || s[first].text == "typedef" ||
                                    s[first].text == "const" || s[first].text == "extern")) {
            ++first;
        }
        if (first < s.size() && s[first].text == "namespace") {
            std::string name;
            for (size_t i = first + 1; i < s.size(); ++i) {
                if (s[i].text == "(") { // of a macro behind the name
                    i = MatchForward(s, i);
                } else if (IsWordToken(s[i].text) && s[i].text != "inline" && !LooksLikeMacro(s[i].text)) {
                    name += (name.empty() ? "" : "::") + std::string(s[i].text);
                }
            }
            Open({Scope::Kind::Namespace, Inside(name), name});
            return;
        }
        if (BeginEnum(first, s.front().at) || BeginClass(first, s.front().at)) {
            return;
        }
        // An initializer, or the body of a function
        const std::optional<size_t> parameters = FindParameters(s, at);
        const bool assigned = AssignedAt(s) != kNone &&
                              !(parameters && s[MatchForward(s, *parameters)].at > AssignedAt(s));
        if (assigned || (!parameters && !s.empty() && s.back().text != ")")) {
            Push(brace); // goes on behind the closing one
            return;
        }
        if (parameters) {
            const size_t close = MatchForward(s, *parameters);
            bool initializers = false;
            for (size_t i = close + 1; i < s.size(); ++i) {
                initializers = initializers || s[i].text == ":";
            }
            const std::string_view last = s.back().text;
            // "Name{1}" in the list of a constructor
            if (initializers && (IsWordToken(last) || last == ">")) {
                Push(brace);
                return;
            }
        }
        const size_t count = file_.symbols.size();
        const size_t begin = s.front().at;
        Declare(true);
        Scope body{Scope::Kind::Body, {}, {}};
        if (file_.symbols.size() > count && file_.symbols.back().kind == Kind::Function) {
            body.symbol = file_.symbols.size() - 1;
            file_.symbols.back().begin = begin;
        }
        Open(std::move(body));
    }

    static size_t AssignedAt(const Tokens& s)
    {
        int open = 0;
        for (const Token& token : s) {
            open += token.text == "(" ? 1 : token.text == ")" ? -1 : 0;
            if (token.text == "=" && open == 0) {
                return token.at;
            }
        }
        return kNone;
    }

    bool BeginEnum(size_t first, size_t begin)
    {
        const Tokens& s = state_.statement;
        if (first >= s.size() || s[first].text != "enum") {
            return false;
        }
        size_t at = first + 1;
        const bool scoped = at < s.size() && (s[at].text == "class" || s[at].text == "struct");
        at += scoped ? 1 : 0;
        std::optional<size_t> name;
        for (; at < s.size() && s[at].text != ":"; ++at) {
            if (s[at].text == "(") {
                at = MatchForward(s, at);
                name.reset();
            } else if (IsWordToken(s[at].text)) {
                name = at;
            }
        }
        Scope scope{Scope::Kind::Enum, Inside({}), {}};
        scope.access = state_.scopes.empty() ? Symbol::Access::Public : state_.scopes.back().access;
        scope.type = IsType(s);
        if (name) {
            scope.own    = s[*name].text;
            scope.symbol = file_.symbols.size();
            Add(Kind::Enum, s[*name], s[*name].text, scope.name, true).begin = begin;
            if (scoped) {
                scope.name = Inside(scope.own);
            }
        }
        Open(std::move(scope));
        return true;
    }

    static bool IsType(const Tokens& s)
    {
        return std::ranges::any_of(s, [](const Token& token) { return token.text == "typedef"; });
    }

    bool BeginClass(size_t first, size_t begin)
    {
        const Tokens& s = state_.statement;
        if (first >= s.size()) {
            return false;
        }
        const std::string_view word = s[first].text;
        const bool interface = word == "MIDL_INTERFACE" || word == "DECLARE_INTERFACE" || word == "DECLARE_INTERFACE_";
        if (!In(word, kClassWords) && !interface) {
            return false;
        }
        size_t name = kNone;
        size_t at = first + 1;
        if (interface && word != "MIDL_INTERFACE") { // DECLARE_INTERFACE_(IName, IBase)
            name = first + 2 < s.size() ? first + 2 : kNone;
            at = name;
        } else {
            for (; at < s.size(); ++at) {
                const std::string_view text = s[at].text;
                if (text == "(") {
                    if (name != kNone && !LooksLikeMacro(s[name].text) && !s[name].text.starts_with("__") && s[name].text != "alignas") {
                        return false; // a function that returns a struct
                    }
                    at = MatchForward(s, at);
                    name = kNone;
                } else if (text == "[") {
                    at = MatchForward(s, at);
                } else if (text == "<") {
                    at = SkipAngles(s, at, s.size());
                } else if (text == ":" || text == "=") {
                    break;
                } else if (IsWordToken(text) && text != "final" && text != "sealed" && text != "abstract") {
                    name = at;
                }
            }
        }
        if (at < s.size() && s[at].text == "=") {
            return false;
        }
        Scope scope{Scope::Kind::Class, Inside({}), {}};
        scope.access = word == "class" ? Symbol::Access::Private : Symbol::Access::Public;
        scope.type = IsType(s);
        if (name != kNone && name < s.size()) {
            const std::optional<Name> full = NameBefore(s, first + 1, name + 1);
            scope.own    = s[name].text;
            scope.symbol = file_.symbols.size();
            Symbol& symbol = Add(Kind::Class, s[name], scope.own, Inside(full ? full->scope : std::string()), true);
            symbol.begin = begin;
            symbol.bases = file_.Keep(Bases(s, at));
            scope.name   = symbol.Full();
        }
        Open(std::move(scope));
        return true;
    }

    /// @param at  The colon.
    static std::string Bases(const Tokens& s, size_t at)
    {
        std::string bases;
        int angles = 0;
        for (size_t i = at + 1; i < s.size(); ++i) {
            const std::string_view text = s[i].text;
            if (IsAccess(text) || text == "virtual" || text == "typename") {
                continue;
            }
            angles += text == "<" ? 1 : text == ">" ? -1 : 0;
            if (text == ")") { // of DECLARE_INTERFACE_
                break;
            }
            Append(bases, text);
        }
        return bases;
    }

    /// The bracket with the parameters if the declaration is that of a function.
    static std::optional<size_t> FindParameters(const Tokens& s, size_t at)
    {
        for (size_t i = at; i < s.size(); ++i) {
            const std::string_view text = s[i].text;
            if (text == "=" || text == "{") {
                return std::nullopt;
            }
            if (text == "operator") {
                for (++i; i < s.size() && s[i].text != "("; ++i) {
                }
                if (i + 2 < s.size() && s[i + 1].text == ")" && s[i + 2].text == "(") { // operator()()
                    i += 2;
                }
                return i < s.size() ? std::optional(i) : std::nullopt;
            }
            if (text == "<" && i > at && IsWordToken(s[i - 1].text)) {
                const size_t end = SkipAngles(s, i, s.size());
                i = end == s.size() ? i : end;
                continue;
            }
            if (text != "(") {
                continue;
            }
            const size_t close = MatchForward(s, i);
            if (close >= s.size()) {
                return std::nullopt;
            }
            const std::string_view before = i > at ? s[i - 1].text : std::string_view();
            const std::string_view next   = close + 1 < s.size() ? s[close + 1].text : std::string_view();
            if (next == "(") { // void (*Name)(int)
                if (!before.empty() && LooksLikeMacro(before)) {
                    i = close;
                    continue;
                }
                return std::nullopt;
            }
            const bool macro = !next.empty() && next != "const" && next != "noexcept" && next != "override" && next != "final" &&
                               next != "volatile" && next != "throw" && next != "try" && next != "requires" &&
                               (IsWordToken(next) || next == "::" || next == "*" || next == "~") &&
                               !(LooksLikeMacro(next) && close + 2 == s.size());
            if (!before.empty() && IsWordToken(before) && !macro) {
                return i;
            }
            i = close; // __declspec(...), or a macro without a semicolon
        }
        return std::nullopt;
    }

    /// The statement without its semicolon or its body.
    void Declare(bool body)
    {
        const Tokens& s = state_.statement;
        const std::optional<Scope> closed = std::exchange(closed_, std::nullopt);
        size_t at = SkipPrefix(s);
        if (closed && !s.empty() && s.front().at > closedAt_) {
            DeclareBehind(*closed);
            return;
        }
        if (closed) {
            return;
        }
        if (at >= s.size()) {
            return;
        }
        const std::string_view first = s[at].text;
        if (first == "using") { // using Name = Type;
            if (at + 2 < s.size() && s[at + 2].text == "=" && IsName(s[at + 1].text)) {
                Add(Kind::Type, s[at + 1], s[at + 1].text, Inside({}), true).type = file_.Keep(TypeText(s, at + 3, s.size()));
            } else if (at + 2 < s.size() && s[at + 1].text == "namespace") {
                std::string name;
                for (size_t i = at + 2; i < s.size(); ++i) {
                    name += s[i].text;
                }
                if (Inside({}).empty()) {
                    file_.usings.push_back(file_.Keep(name));
                }
            }
            return;
        }
        if (first == "friend" && std::ranges::any_of(s, [](const Token& token) { return token.text == "operator"; })) {
            if (const std::optional<size_t> parameters = FindParameters(s, at + 1)) {
                DeclareFunction(at + 1, *parameters, body, true);
            }
            return;
        }
        if (first == "namespace" || first == "friend" || first == "static_assert" || first == "return" || first == "goto") {
            return;
        }
        if (first == "typedef") {
            DeclareType(at + 1);
            return;
        }
        if (first == "__property") {
            DeclareProperty(at + 1);
            return;
        }
        if (first == "enum") {
            return;
        }
        if (!body && In(first, kClassWords) && DeclareClass(at)) {
            return;
        }
        if (const std::optional<size_t> parameters = FindParameters(s, at);
            parameters && (body || !AreArguments(s, *parameters, MatchForward(s, *parameters)))) {
            DeclareFunction(at, *parameters, body);
        } else if (!body) {
            DeclareVariables(at);
        }
    }

    /// "} Name, *PName;"
    void DeclareBehind(const Scope& closed)
    {
        const Tokens s = state_.statement;
        std::string own = closed.own;
        for (size_t i = 0; i < s.size(); ++i) {
            if (!IsName(s[i].text) || LooksLikeMacroBefore(s, i)) {
                if (s[i].text == "=" || s[i].text == "(" || s[i].text == "{") {
                    break;
                }
                continue;
            }
            const bool pointer = i > 0 && s[i - 1].text == "*";
            if (own.empty() && !pointer) { // it has no other name
                own = s[i].text;
                const std::string outer = Inside({});
                const std::string scope = Inside(own);
                if (closed.kind == Scope::Kind::Class) {
                    for (size_t k = closed.first; k < file_.symbols.size(); ++k) {
                        Symbol& symbol = file_.symbols[k];
                        if (symbol.kind != Kind::Macro && symbol.scope == outer) {
                            symbol.scope = file_.Keep(scope);
                        }
                    }
                }
                if (closed.type) {
                    Add(closed.kind == Scope::Kind::Class ? Kind::Class : Kind::Enum, s[i], own, outer, true);
                    continue;
                }
            }
            Add(closed.type ? Kind::Type : Kind::Variable, s[i], s[i].text, Inside({}), true).type =
                file_.Keep(own + (pointer ? "*" : ""));
        }
    }

    static bool LooksLikeMacroBefore(const Tokens& s, size_t i)
    {
        return i + 1 < s.size() && IsWordToken(s[i + 1].text) && LooksLikeMacro(s[i].text);
    }

    void DeclareType(size_t at)
    {
        const Tokens& s = state_.statement;
        // typedef void __fastcall (__closure *TNotifyEvent)(TObject* Sender);
        for (size_t i = at; i < s.size(); ++i) {
            if (s[i].text == "<") {
                const size_t end = SkipAngles(s, i, s.size());
                i = end == s.size() ? i : end;
            } else if (s[i].text == "(") {
                const size_t close = MatchForward(s, i);
                if (close + 1 < s.size() && s[close + 1].text == "(") {
                    if (const std::optional<Name> name = NameBefore(s, i + 1, close)) {
                        Add(Kind::Type, s[name->token], name->name, Inside({}), true);
                    }
                } else if (const std::optional<Name> name = NameBefore(s, at, i)) { // typedef int Function(int);
                    Add(Kind::Type, s[name->token], name->name, Inside({}), true);
                }
                return;
            }
        }
        for (const Variable& type : ParseVariables(s, at, s.size())) {
            Add(Kind::Type, s[type.name], s[type.name].text, Inside({}), true).type = file_.Keep(type.type);
        }
    }

    /// __property int Items[int Index] = {read=GetItem};
    void DeclareProperty(size_t at)
    {
        const Tokens& s = state_.statement;
        size_t end = at;
        while (end < s.size() && s[end].text != "=" && s[end].text != "[") {
            const size_t angles = s[end].text == "<" ? SkipAngles(s, end, s.size()) : end;
            end = (angles == s.size() ? end : angles) + 1;
        }
        if (const std::optional<Name> name = NameBefore(s, at, std::min(end, s.size()))) {
            Symbol& symbol = Add(Kind::Variable, s[name->token], name->name, Inside({}), true);
            symbol.type = file_.Keep(TypeText(s, at, name->token));
            symbol.most = end < s.size() && s[end].text == "[" ? 1 : 0;
        }
    }

    /// "class PACKAGE TForm1;", but not "struct tm Time;".
    bool DeclareClass(size_t at)
    {
        const Tokens& s = state_.statement;
        size_t name = kNone;
        for (size_t i = at + 1; i < s.size(); ++i) {
            const std::string_view text = s[i].text;
            if (text == "(") {
                if (name == kNone || (!LooksLikeMacro(s[name].text) && !s[name].text.starts_with("__"))) {
                    return false;
                }
                i = MatchForward(s, i);
                name = kNone;
            } else if (text == "::") {
                name = kNone;
            } else if (!IsWordToken(text) || (name != kNone && !LooksLikeMacro(s[name].text) && s[name].text != "__declspec")) {
                return false;
            } else {
                name = i;
            }
        }
        if (name == kNone) {
            return false;
        }
        const std::optional<Name> full = NameBefore(s, at + 1, name + 1);
        Add(Kind::Class, s[name], s[name].text, Inside(full ? full->scope : std::string()), false);
        return true;
    }

    /// @param isFriend  Of the class around it, so that it belongs to what is around that.
    void DeclareFunction(size_t at, size_t open, bool body, bool isFriend = false)
    {
        const Tokens& s = state_.statement;
        const size_t close = MatchForward(s, open);
        std::optional<Name> name;
        for (size_t i = at; i < open; ++i) {
            if (s[i].text != "operator") {
                continue;
            }
            name = NameBefore(s, at, i + 1);
            if (name) {
                name->name = "operator";
                for (size_t k = i + 1; k < open; ++k) {
                    Append(name->name, s[k].text);
                }
            }
            break;
        }
        if (!name) {
            name = NameBefore(s, at, open);
        }
        if (!name) {
            return;
        }
        // What was before a macro without a semicolon does not belong to it.
        size_t from = at;
        for (size_t i = at; i < name->begin; ++i) {
            if (s[i].text == "(") {
                i = MatchForward(s, i);
                from = i + 1;
            }
        }
        const std::string type  = from < name->begin ? TypeText(s, from, name->begin) : std::string();
        std::string scope = Inside(name->scope);
        if (isFriend) {
            const auto outer = std::ranges::find_if(state_.scopes.rbegin(), state_.scopes.rend(),
                                                    [](const Scope& s) { return s.kind != Scope::Kind::Class; });
            scope = !name->scope.empty() ? name->scope : outer == state_.scopes.rend() ? std::string() : outer->name;
        }
        if (type.empty() && !name->name.starts_with('~') && !name->name.starts_with("operator")) {
            const size_t last = scope.rfind("::");
            if (scope.substr(last == scope.npos ? 0 : last + 2) != name->name) { // no constructor, but a macro
                return;
            }
        }
        if (In(name->name, kKeywords) || In(name->name, kTypeWords)) {
            return;
        }
        Parameters parameters = ParseParameters(s, open, close);
        bool defined = body;
        for (size_t i = close + 1; i < s.size() && s[i].text != ":"; ++i) {
            if (s[i].text == "const") {
                parameters.types += " const";
            }
            defined = defined || s[i].text == "default" || s[i].text == "delete";
        }
        Symbol& symbol = Add(Kind::Function, s[name->token], name->name, scope, defined);
        symbol.type       = file_.Keep(type);
        symbol.parameters = file_.Keep(parameters.types);
        symbol.least      = parameters.least;
        symbol.most       = parameters.most;
    }

    void DeclareVariables(size_t at)
    {
        const Tokens& s = state_.statement;
        const auto has = [&s, at](std::string_view word) {
            for (size_t i = at; i < s.size() && s[i].text != "="; ++i) {
                if (s[i].text == word) {
                    return true;
                }
            }
            return false;
        };
        const bool member = !state_.scopes.empty() && state_.scopes.back().kind == Scope::Kind::Class;
        const bool constant = has("constexpr") || has("inline");
        const bool elsewhere = member ? has("static") && !constant : has("extern") && AssignedAt(s) == static_cast<size_t>(-1);
        // void (__fastcall *Name)(int);
        for (size_t i = at; i < s.size() && s[i].text != "="; ++i) {
            if (s[i].text != "(") {
                continue;
            }
            const size_t close = MatchForward(s, i);
            if (close + 1 < s.size() && s[close + 1].text == "(") {
                if (const std::optional<Name> name = NameBefore(s, i + 1, close); name && close > i + 2) {
                    Add(Kind::Variable, s[name->token], name->name, Inside(name->scope), !elsewhere);
                }
                return;
            }
            break;
        }
        for (const Variable& variable : ParseVariables(s, at, s.size())) {
            const std::optional<Name> name = NameBefore(s, at, variable.name + 1);
            Add(Kind::Variable, s[variable.name], s[variable.name].text, Inside(name ? name->scope : std::string()), !elsewhere)
                .type = file_.Keep(variable.type);
        }
    }

    /// Lines and columns as Scintilla counts them.
    void SetPositions()
    {
        std::ranges::stable_sort(file_.symbols, {}, &Symbol::at);
        size_t line  = 0;
        size_t start = 0;
        size_t at    = 0;
        for (Symbol& symbol : file_.symbols) {
            for (; at < symbol.at; ++at) {
                if (text_[at] == '\n' || (text_[at] == '\r' && !(at + 1 < text_.size() && text_[at + 1] == '\n'))) {
                    ++line;
                    start = at + 1;
                }
            }
            const auto units = [this](size_t begin, size_t end) {
                size_t count = 0;
                for (size_t i = begin; i < end; ++i) {
                    const auto byte = static_cast<unsigned char>(text_[i]);
                    count += (byte & 0xC0) == 0x80 ? 0 : byte >= 0xF0 ? 2 : 1;
                }
                return count;
            };
            const bool own = text_.substr(symbol.at).starts_with(symbol.name);
            const size_t length = own ? symbol.name.size() : symbol.name.starts_with("operator") ? 8 : 0;
            symbol.position = {line, units(start, symbol.at), units(symbol.at, symbol.at + length)};
        }
    }

    FileSymbols& file_;
    std::string_view text_;
    std::vector<Item> items_;
    State state_;
    std::vector<std::string_view> needs_; ///< For each open #if, see Include.
    std::vector<Branch> branches_;
    std::optional<Scope> closed_; ///< The class or enumeration that has just ended.
    size_t closedAt_ = 0;
    size_t tooDeep_ = 0;
};

} // namespace

std::string Symbol::Full() const
{
    return scope.empty() ? std::string(name) : std::string(scope) + "::" + std::string(name);
}

std::string Symbol::Label() const
{
    std::string label = Full();
    if (kind == Kind::Function) {
        const bool constant = parameters.ends_with(" const");
        label += "(" + std::string(parameters.substr(0, parameters.size() - (constant ? 6 : 0))) + ")" +
                 (constant ? " const" : "");
    }
    return label;
}

std::shared_ptr<FileSymbols> Parse(const std::filesystem::path& path, std::string_view text)
{
    auto file = std::make_shared<FileSymbols>();
    file->path = path;
    Parser(*file, text).Run();
    file->symbols.shrink_to_fit();
    return file;
}

std::string CodeOnly(std::string_view text)
{
    std::string code;
    code.reserve(text.size());
    cpp::ForEachPart(text, [&code](cpp::Part part, std::string_view piece) {
        if (part == cpp::Part::Code) {
            code += piece;
            return;
        }
        const size_t begin = code.size();
        for (const char c : piece) {
            code += c == '\n' || c == '\r' ? c : ' ';
        }
        if (part == cpp::Part::String) {
            code[begin] = piece.front();
        }
    });
    return code;
}

bool IsName(std::string_view token)
{
    return IsWordToken(token) && !In(token, kKeywords) && !In(token, kTypeWords);
}

bool IsTypeWord(std::string_view token)
{
    return In(token, kTypeWords);
}

size_t MatchForward(const Tokens& tokens, size_t open)
{
    if (open < tokens.size() && tokens[open].text == "<") {
        return SkipAngles(tokens, open, tokens.size());
    }
    int depth = 0;
    for (size_t i = open; i < tokens.size(); ++i) {
        const std::string_view token = tokens[i].text;
        if (token == "(" || token == "[" || token == "{") {
            ++depth;
        } else if (token == ")" || token == "]" || token == "}") {
            if (--depth == 0) {
                return i;
            }
        }
    }
    return tokens.size();
}

size_t MatchBackward(const Tokens& tokens, size_t close)
{
    const bool angles = tokens[close].text == ">";
    int depth = 0;
    for (size_t i = close + 1; i-- > 0;) {
        const std::string_view token = tokens[i].text;
        if (angles ? token == ">" : token == ")" || token == "]" || token == "}") {
            ++depth;
        } else if (angles ? token == "<" : token == "(" || token == "[" || token == "{") {
            if (--depth == 0) {
                return i;
            }
        } else if (angles && (token == ";" || token == "{" || token == "}")) {
            break;
        }
    }
    return tokens.size();
}

std::vector<Variable> ParseVariables(const Tokens& tokens, size_t begin, size_t end)
{
    std::vector<Variable> variables;
    if (begin >= end || (In(tokens[begin].text, kKeywords) && !In(tokens[begin].text, kSpecifiers))) {
        return variables;
    }
    std::string type; // without what belongs to a single name, such as an asterisk
    size_t from = begin;
    while (from < end) {
        // The name is the last word before one of these.
        size_t name = tokens.size();
        size_t at = from;
        for (; at < end; ++at) {
            const std::string_view token = tokens[at].text;
            if (token == "<") {
                const size_t close = SkipAngles(tokens, at, end);
                if (close == end) {
                    return variables;
                }
                at = close;
                name = tokens.size();
            } else if (token == "=" || token == "[" || token == "{" || token == "(" || token == "," || token == ":" || token == ";") {
                if (token == "(" && name < tokens.size() &&
                    (tokens[name].text == "__declspec" || tokens[name].text == "__attribute__" || tokens[name].text == "alignas" ||
                     tokens[name].text == "decltype")) {
                    at = std::min(MatchForward(tokens, at), end);
                    name = tokens.size();
                    continue;
                }
                break;
            } else if (IsWordToken(token)) {
                name = at;
            } else if (token == "*" || token == "&" || token == "::") {
                name = tokens.size();
            } else {
                return variables;
            }
        }
        if (name >= tokens.size() || !IsName(tokens[name].text)) {
            return variables;
        }
        if (type.empty()) {
            size_t scope = name; // "int TForm1::Count" has the type "int"
            while (scope > from + 1 && tokens[scope - 1].text == "::" && IsWordToken(tokens[scope - 2].text)) {
                scope -= 2;
            }
            std::string first = TypeText(tokens, from, scope);
            if (first.empty() || first.find_first_not_of("*&: ") == first.npos) {
                return variables; // a single word is no declaration
            }
            variables.push_back({name, first});
            type = first.substr(0, first.find_last_not_of("*& ") + 1);
        } else {
            std::string own = type;
            for (size_t i = from; i < name; ++i) {
                own += tokens[i].text == "*" || tokens[i].text == "&" ? tokens[i].text : std::string_view();
            }
            variables.push_back({name, std::move(own)});
        }
        // Behind its value
        for (; at < end && tokens[at].text != ","; ++at) {
            const std::string_view token = tokens[at].text;
            if (token == "(" || token == "[" || token == "{") {
                at = std::min(MatchForward(tokens, at), end);
            } else if (token == "<") {
                const size_t close = SkipAngles(tokens, at, end);
                at = close == end ? at : close;
            } else if (token == ";") {
                return variables;
            }
            if (at >= end) {
                break;
            }
        }
        from = at + 1;
    }
    return variables;
}

} // namespace symbols
