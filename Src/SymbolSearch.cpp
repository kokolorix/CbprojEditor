#include "SymbolSearch.h"

#include <algorithm>
#include <array>
#include <climits>
#include <deque>
#include <functional>
#include <iterator>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "NamePattern.h"

namespace symbols {
namespace fs = std::filesystem;
namespace {

using Entry = Snapshot::Entry;
using Kind  = Symbol::Kind;

constexpr size_t kMaxTargets = 30;
constexpr size_t kMaxCompared = 50;
constexpr int kMaxDepth = 24; // of base classes and aliases

constexpr std::array<std::wstring_view, 5> kSources{L".cpp", L".c", L".cc", L".cxx", L".c++"};
constexpr std::array<std::wstring_view, 5> kHeaders{L".h", L".hpp", L".hh", L".hxx", L".h++"};

/// Their "->" leads to the first template argument.
constexpr std::array<std::string_view, 11> kPointers{"unique_ptr", "shared_ptr", "weak_ptr", "scoped_ptr", "auto_ptr",
                                                     "intrusive_ptr", "DelphiInterface", "ComPtr", "CComPtr", "CComQIPtr",
                                                     "_di_"};
/// Their elements are the second one.
constexpr std::array<std::string_view, 4> kMaps{"map", "unordered_map", "multimap", "flat_map"};

template <typename Text, size_t Count>
bool In(Text text, const std::array<Text, Count>& list)
{
    return std::ranges::find(list, text) != list.end();
}

/// "Forms::TForm" and "Vcl::Forms::TForm" may be the same.
bool ScopesFit(std::string_view a, std::string_view b)
{
    if (a.size() < b.size()) {
        std::swap(a, b);
    }
    return a == b || b.empty() || (a.ends_with(b) && a.substr(0, a.size() - b.size()).ends_with("::"));
}

std::string_view LastPart(std::string_view name)
{
    const size_t colon = name.rfind("::");
    return colon == name.npos ? name : name.substr(colon + 2);
}

std::string_view WithoutLast(std::string_view name)
{
    const size_t colon = name.rfind("::");
    return colon == name.npos ? std::string_view() : name.substr(0, colon);
}

/// The parts of a type such as "std::map<String,TItem*>*".
struct TypeParts {
    std::string name; ///< With its scope.
    std::vector<std::string> arguments;
    bool pointer = false;
};

TypeParts Split(std::string_view type)
{
    TypeParts parts;
    int depth = 0;
    for (const cpp::Token& token : cpp::Tokens(type)) {
        const std::string_view text = token.text;
        if (text == ">") {
            --depth;
        }
        if (depth == 0 && text != ">" && text != "<") {
            if (text == "*") {
                parts.pointer = true;
            } else if (IsName(text)) {
                // Two words in a row: the first one was a macro.
                parts.name = parts.name.ends_with("::") ? parts.name + std::string(text) : std::string(text);
                parts.arguments.clear();
            } else if (text == "::" && !parts.name.empty()) {
                parts.name += "::";
            }
        } else if (depth > 0) {
            if (depth == 1 && text == ",") {
                parts.arguments.emplace_back();
            } else {
                std::string& argument = parts.arguments.back();
                argument += !argument.empty() && cpp::IsWord(argument.back()) && cpp::IsWord(text.front()) ? " " : "";
                argument += text;
            }
        }
        if (text == "<") {
            if (depth++ == 0) {
                parts.arguments.assign(1, {});
            }
        }
    }
    return parts;
}

/// What an expression has for a type, and where that was written, as names depend on it.
struct Typed {
    std::string type;
    std::string scope;
};

bool SameUnit(const fs::path& a, const fs::path& b)
{
    return KeyOf(a.parent_path() / a.stem()) == KeyOf(b.parent_path() / b.stem());
}

class Finder {
public:
    Finder(const Snapshot& snapshot, const Unsaved& unsaved, const fs::path& path, std::string_view text)
        : snapshot_(snapshot), text_(text), code_(CodeOnly(text)), tokens_(cpp::Tokens(code_)), file_(Parse(path, text)),
          unsaved_(unsaved)
    {
        unsaved_.push_back(file_);
        for (const auto& file : unsaved_) {
            replaced_.insert(KeyOf(file->path));
        }
    }

    Found At(size_t position)
    {
        Found found;
        for (const Include& include : file_->includes) {
            const size_t line = text_.rfind('\n', include.at) + 1; // npos + 1 is 0
            if (position >= line && position <= include.at + include.name.size() + 1) {
                found.include = include.name;
                if (const Snapshot::File* file = snapshot_.FindFile(file_->path)) {
                    AddInclude(*file, found);
                }
                return found;
            }
        }
        size_t begin = std::min(position, text_.size());
        size_t end   = begin;
        while (begin > 0 && cpp::IsWord(text_[begin - 1])) {
            --begin;
        }
        while (end < text_.size() && cpp::IsWord(text_[end])) {
            ++end;
        }
        const auto token = std::ranges::lower_bound(tokens_, begin, {}, &cpp::Token::at);
        if (begin == end || (text_[begin] >= '0' && text_[begin] <= '9')) {
            return found;
        }
        const std::string word(text_.substr(begin, end - begin));
        if (token == tokens_.end() || token->at != begin) {
            if (InDirective(begin)) { // #ifdef NAME
                found.word = word;
                Usage(Best(OfKind(Lookup(word), {Kind::Macro})), {}, found);
                if (std::ranges::any_of(found.targets, [&](const Target& t) { return IsAt(t, begin); })) {
                    found.targets.clear();
                    found.here = found.definition = true;
                }
            }
            return found;
        }
        const auto index = static_cast<size_t>(token - tokens_.begin());
        if (!IsName(word) && word != "operator") {
            return found;
        }
        found.word = word;
        const size_t declared = begin > 0 && code_[begin - 1] == '~' ? begin - 1 : begin;
        for (const Symbol& symbol : file_->symbols) {
            if (symbol.at == declared) {
                Counterpart({symbol.name, &symbol, file_.get()}, found);
                return found;
            }
        }
        if (word == "operator") {
            return found;
        }
        Use(index, found);
        return found;
    }

private:
    // --- Symbols ---

    std::vector<Entry> Lookup(std::string_view name) const
    {
        std::vector<Entry> entries = snapshot_.Find(name);
        std::erase_if(entries, [this](const Entry& entry) { return IsReplaced(entry.file); });
        for (const auto& file : unsaved_) {
            for (const Symbol& symbol : file->symbols) {
                if (symbol.name == name) {
                    entries.push_back({symbol.name, &symbol, file.get()});
                }
            }
        }
        return entries;
    }

    bool IsReplaced(const FileSymbols* file) const
    {
        const auto [it, added] = isReplaced_.try_emplace(file, false);
        if (added) {
            it->second = replaced_.contains(KeyOf(file->path));
        }
        return it->second;
    }

    static std::vector<Entry> OfKind(std::vector<Entry> entries, std::initializer_list<Kind> kinds)
    {
        std::erase_if(entries, [&kinds](const Entry& entry) {
            return std::ranges::find(kinds, entry.symbol->kind) == kinds.end();
        });
        return entries;
    }

    const Snapshot::File* FileOf(const FileSymbols* symbols) const
    {
        const auto [it, added] = files_.try_emplace(symbols, nullptr);
        if (added) {
            it->second = snapshot_.FindFile(symbols->path);
        }
        return it->second;
    }

    /// The files that a file includes, with the distance: 1 for its own includes and its unit, 2 for all others.
    const std::unordered_map<const Snapshot::File*, int>& Reach(const Snapshot::File& from) const
    {
        const auto [it, added] = reach_.try_emplace(&from);
        std::unordered_map<const Snapshot::File*, int>& reach = it->second;
        if (!added) {
            return reach;
        }
        std::deque<const Snapshot::File*> next;
        const auto visit = [&](const Snapshot::File* file, int distance) {
            if (file && reach.try_emplace(file, distance).second) {
                next.push_back(file);
            }
        };
        visit(&from, 0);
        if (const std::optional<fs::path> other = OtherFile(snapshot_, from.symbols->path)) {
            visit(snapshot_.FindFile(*other), 1);
        }
        while (!next.empty()) {
            const Snapshot::File* file = next.front();
            next.pop_front();
            for (const Snapshot::File* include : file->includes) {
                visit(include, file == &from ? 1 : 2);
            }
        }
        return reach;
    }

    static constexpr int kSameProject = 3;
    static constexpr int kUnrelated   = 9;

    /// How far away a file is from another one.
    int Distance(const FileSymbols* from, const FileSymbols* to) const
    {
        if (from == to) {
            return 0;
        }
        const Snapshot::File* a = FileOf(from);
        const Snapshot::File* b = FileOf(to);
        if (!a || !b) { // a new file
            return SameUnit(from->path, to->path) ? 1 : kSameProject;
        }
        const auto& reach = Reach(*a);
        if (const auto it = reach.find(b); it != reach.end()) {
            return it->second;
        }
        const bool project = std::ranges::any_of(a->projects, [b](uint32_t i) {
            return std::ranges::find(b->projects, i) != b->projects.end();
        });
        return project ? kSameProject : kUnrelated;
    }

    /// Those that are nearest to the file, and in it to the scope.
    ///
    /// @param defined  Whether a definition is better than a declaration that is nearer.
    std::vector<Entry> Best(std::vector<Entry> entries, std::string_view scope = {}, bool defined = false) const
    {
        const auto rate = [&](const Entry& entry) {
            const std::string_view own = entry.symbol->scope;
            const bool around = own.empty() || own == scope || scope.starts_with(std::string(own) + "::");
            return std::tuple(defined && !entry.symbol->definition, !around, Distance(file_.get(), entry.file),
                              around ? scope.size() - own.size() : 0);
        };
        std::vector<Entry> best;
        std::optional<decltype(rate(std::declval<Entry>()))> least;
        for (const Entry& entry : entries) {
            const auto rating = rate(entry);
            if (!least || rating < *least) {
                least = rating;
                best.clear();
            }
            if (rating == *least) {
                best.push_back(entry);
            }
        }
        return best;
    }

    /// The class, enumeration or alias that a name stands for in a scope.
    std::optional<Entry> FindType(std::string_view name, std::string_view scope) const
    {
        std::vector<Entry> entries = OfKind(Lookup(LastPart(name)), {Kind::Class, Kind::Enum, Kind::Type});
        const std::string_view outer = WithoutLast(name);
        std::erase_if(entries, [&](const Entry& entry) {
            return !outer.empty() && !(ScopesFit(entry.symbol->scope, outer) && !entry.symbol->scope.empty());
        });
        entries = Best(std::move(entries), scope, true);
        return entries.empty() ? std::nullopt : std::optional(entries.front());
    }

    /// The class behind a type, also behind an alias.
    ///
    /// @param arrow  What "->" leads to, otherwise what "." does.
    std::optional<Entry> ClassOf(Typed typed, bool arrow) const
    {
        for (int i = 0; i < kMaxDepth; ++i) {
            const TypeParts parts = Split(typed.type);
            if (parts.name.empty()) {
                return std::nullopt;
            }
            if (arrow && !parts.pointer && !parts.arguments.empty() && In(LastPart(parts.name), kPointers)) {
                typed.type = parts.arguments.front();
                arrow = false;
                continue;
            }
            const std::optional<Entry> found = FindType(parts.name, typed.scope);
            if (!found) {
                // The smart pointer for an interface of Delphi
                if (const std::string_view last = LastPart(parts.name); last.starts_with("_di_")) {
                    typed.type = last.substr(4);
                    arrow = false;
                    continue;
                }
                return std::nullopt;
            }
            if (found->symbol->kind == Kind::Type) {
                if (found->symbol->type.empty()) {
                    return std::nullopt;
                }
                typed = {std::string(found->symbol->type) + (parts.pointer ? "*" : ""), std::string(found->symbol->scope)};
                continue;
            }
            if (arrow && !parts.pointer && found->symbol->kind == Kind::Class) {
                if (const std::optional<Typed> target = MemberType(*found, "operator->")) {
                    typed = WithArgument(*target, parts);
                    arrow = false;
                    continue;
                }
            }
            return found;
        }
        return std::nullopt;
    }

    /// In a template, a type that nobody knows most likely is its parameter.
    Typed WithArgument(const Typed& typed, const TypeParts& owner) const
    {
        const TypeParts parts = Split(typed.type);
        if (owner.arguments.empty() || parts.name.empty() || FindType(parts.name, typed.scope)) {
            return typed;
        }
        return {owner.arguments.front() + (parts.pointer ? "*" : ""), {}};
    }

    /// The members with a name in a class, or else in its base classes.
    std::vector<Entry> Members(const Entry& owner, std::string_view name, int depth = 0) const
    {
        std::vector<Entry> members = Lookup(name);
        const std::string scope = owner.symbol->Full();
        std::erase_if(members, [&](const Entry& entry) {
            const Symbol& symbol = *entry.symbol;
            if (owner.symbol->kind == Kind::Enum) {
                return symbol.kind != Kind::Enumerator || entry.file != owner.file || symbol.at < owner.symbol->begin ||
                       symbol.at > owner.symbol->end;
            }
            return symbol.kind == Kind::Macro || entry.file != owner.file || symbol.scope != scope;
        });
        for (const std::string& base : depth < kMaxDepth ? Bases(owner) : std::vector<std::string>()) {
            if (!members.empty()) {
                break;
            }
            if (const std::optional<Entry> type = ClassOf({base, std::string(owner.symbol->scope)}, false);
                type && type->symbol != owner.symbol) {
                members = Members(*type, name, depth + 1);
            }
        }
        return members;
    }

    static std::vector<std::string> Bases(const Entry& owner)
    {
        // As the arguments of a template
        return owner.symbol->bases.empty() ? std::vector<std::string>()
                                           : Split("x<" + std::string(owner.symbol->bases) + ">").arguments;
    }

    /// A property that is only published again gets its type from a base class.
    std::optional<Typed> MemberType(const Entry& owner, std::string_view name, int depth = 0) const
    {
        for (const Entry& member : Members(owner, name)) {
            if (!member.symbol->type.empty()) {
                return Typed{std::string(member.symbol->type), member.symbol->Full()};
            }
        }
        for (const std::string& base : depth < kMaxDepth ? Bases(owner) : std::vector<std::string>()) {
            if (const std::optional<Entry> type = ClassOf({base, std::string(owner.symbol->scope)}, false);
                type && type->symbol != owner.symbol) {
                if (std::optional<Typed> typed = MemberType(*type, name, depth + 1)) {
                    return typed;
                }
            }
        }
        return std::nullopt;
    }

    // --- The place in the file ---

    std::string_view Text(size_t token) const { return token < tokens_.size() ? tokens_[token].text : std::string_view(); }

    /// The innermost function whose body or head has the token.
    const Symbol* FunctionAt(size_t token) const
    {
        const size_t at = tokens_[token].at;
        const Symbol* found = nullptr;
        for (const Symbol& symbol : file_->symbols) {
            if (symbol.kind == Kind::Function && symbol.end > 0 && symbol.begin <= at && at < symbol.end &&
                (!found || symbol.begin >= found->begin)) {
                found = &symbol;
            }
        }
        return found;
    }

    /// Where the token is: in a method that is its class.
    std::string ScopeAt(size_t token) const
    {
        const size_t at = tokens_[token].at;
        const Symbol* found = FunctionAt(token);
        if (found) {
            return std::string(found->scope);
        }
        for (const Symbol& symbol : file_->symbols) {
            if (symbol.kind == Kind::Class && symbol.end > 0 && symbol.begin <= at && at < symbol.end &&
                (!found || symbol.begin >= found->begin)) {
                found = &symbol;
            }
        }
        return found ? found->Full() : std::string();
    }

    /// The class around the token and those around it.
    std::vector<Entry> ClassesAt(size_t token) const
    {
        std::vector<Entry> classes;
        for (std::string scope = ScopeAt(token); !scope.empty(); scope = WithoutLast(scope)) {
            if (const std::optional<Entry> type = FindType(scope, {}); type && type->symbol->kind == Kind::Class) {
                classes.push_back(*type);
            }
        }
        return classes;
    }

    struct Local {
        size_t token = 0;
        std::string type;
    };

    /// The variable or the parameter with this name that is known at a token.
    std::optional<Local> FindLocal(std::string_view name, size_t from) const
    {
        const Symbol* function = FunctionAt(from);
        if (!function) {
            return DeclaredInBrackets(from, name);
        }
        const auto begin = static_cast<size_t>(std::ranges::lower_bound(tokens_, function->begin, {}, &cpp::Token::at) -
                                               tokens_.begin());
        for (size_t i = from + 1; i-- > begin;) {
            const std::string_view text = tokens_[i].text;
            if (text == "}" || text == ")" || text == "]") {
                size_t open = MatchBackward(tokens_, i);
                if (open >= i) {
                    return std::nullopt;
                }
                if (text == "}" && open > begin && Text(open - 1) == ")") { // for (...) {...} is over
                    const size_t head = MatchBackward(tokens_, open - 1);
                    open = head < open ? head : open;
                    i = open;
                } else if (text != ")" || !Declares(open, *function)) {
                    i = open;
                }
                continue;
            }
            if (text == name) {
                if (std::optional<Local> local = DeclaredAt(i, function)) {
                    return local;
                }
            }
        }
        return std::nullopt;
    }

    /// Whether the brackets can declare something for what follows.
    bool Declares(size_t open, const Symbol& function) const
    {
        if (open == 0) {
            return false;
        }
        const std::string_view before = Text(open - 1);
        return before == "for" || before == "if" || before == "while" || before == "switch" || before == "catch" ||
               before == "]" || IsHead(open, function);
    }

    /// Whether they are the brackets with the parameters of the function.
    bool IsHead(size_t open, const Symbol& function) const
    {
        return open > 0 && (tokens_[open - 1].at == function.at || (open > 1 && tokens_[open - 2].at == function.at) ||
                            (function.name.starts_with("operator") && tokens_[open - 1].at >= function.at &&
                             tokens_[open - 1].at < function.at + function.name.size() + 4));
    }

    /// The parameter in a declaration without a body.
    std::optional<Local> DeclaredInBrackets(size_t token, std::string_view name) const
    {
        if (Text(token) != name || token == 0) {
            return std::nullopt;
        }
        size_t from = token;
        for (; from > 0; --from) {
            const std::string_view text = Text(from - 1);
            if (text == ")" || text == "]" || text == ">") {
                const size_t open = MatchBackward(tokens_, from - 1);
                if (open >= from) {
                    return std::nullopt;
                }
                from = open + 1;
            } else if (text == "," || text == "(") {
                break;
            } else if (text == ";" || text == "{" || text == "}") {
                return std::nullopt;
            }
        }
        const std::string_view next = Text(token + 1);
        if (next != "," && next != ")" && next != "=" && next != "[") {
            return std::nullopt;
        }
        // Not the bases of a class or a second variable
        for (size_t i = from; i > 0; --i) {
            const std::string_view text = Text(i - 1);
            if (text == ")") {
                i = std::min(MatchBackward(tokens_, i - 1) + 1, i);
            } else if (text == "(") {
                break;
            } else if (text == ";" || text == "{" || text == "}") {
                return std::nullopt;
            }
        }
        return Variable(from, token);
    }

    std::optional<Local> Variable(size_t from, size_t token) const
    {
        for (symbols::Variable& variable : ParseVariables(tokens_, from, token + 1)) {
            if (variable.name == token) {
                return Local{token, std::move(variable.type)};
            }
        }
        return std::nullopt;
    }

    /// The variable if it is declared at this token.
    std::optional<Local> DeclaredAt(size_t token, const Symbol* function) const
    {
        constexpr std::array<std::string_view, 8> kBehind{";", ",", "=", ")", "(", "{", "[", ":"};
        const std::string_view next = Text(token + 1);
        if (token == 0 || !In(next, kBehind)) {
            return std::nullopt;
        }
        const std::string_view before = Text(token - 1);
        if (before == "." || before == "->" || before == "::") {
            return std::nullopt;
        }
        if (before == "[" || before == ",") { // auto [a, b] = ...
            size_t open = token - 1;
            while (open > 0 && (Text(open) == "," || IsName(Text(open)))) {
                --open;
            }
            if (Text(open) == "[" && open > 0 && (Text(open - 1) == "auto" || Text(open - 1) == "&") &&
                Text(MatchForward(tokens_, open) + 1) != ")") {
                return Local{token, {}};
            }
        }
        // Back to the begin of the statement
        size_t from = token;
        std::optional<size_t> comma;
        for (; from > 0; --from) {
            const std::string_view text = Text(from - 1);
            if (text == ")" || text == "]" || text == ">") {
                const size_t open = MatchBackward(tokens_, from - 1);
                if (open >= from) {
                    return std::nullopt;
                }
                from = open + 1;
            } else if (text == ";" || text == "{" || text == "}" || text == ":" || text == "else" || text == "do") {
                break;
            } else if (text == ",") {
                comma = comma ? comma : from;
            } else if (text == "(") {
                const size_t open = from - 1;
                if (!function || !Declares(open, *function)) {
                    return std::nullopt;
                }
                const std::string_view what = Text(open - 1);
                if (what == "for") {
                    break;
                }
                if (what == "if" || what == "while" || what == "switch") {
                    if (next != "=" && next != "{") { // if (a && b)
                        return std::nullopt;
                    }
                    break;
                }
                from = comma.value_or(from); // parameters
                break;
            }
        }
        std::optional<Local> local = Variable(from, token);
        if (local && Split(local->type).name.empty() && local->type.starts_with("auto")) {
            local->type = DeducedType(token);
        }
        return local;
    }

    /// Of "auto Name = ..." and "for (auto Name : ...)".
    std::string DeducedType(size_t token) const
    {
        if (depth_ > kMaxDepth) {
            return {};
        }
        const std::string_view next = Text(token + 1);
        size_t end = token + 2;
        while (end < tokens_.size() && Text(end) != ";" && Text(end) != ")" && Text(end) != "," && Text(end) != "}") {
            const bool open = Text(end) == "(" || Text(end) == "[" || Text(end) == "{";
            end = open ? MatchForward(tokens_, end) + 1 : end + 1;
        }
        if ((next != "=" && next != ":") || end >= tokens_.size()) {
            return {};
        }
        if (next == "=" && Text(token + 2) == "new") {
            std::string type;
            for (size_t i = token + 3; i < end && (IsName(Text(i)) || Text(i) == "::"); ++i) {
                type += Text(i);
            }
            return type + "*";
        }
        ++depth_;
        std::optional<Typed> typed = TypeOf(end - 1);
        --depth_;
        if (typed && next == ":") {
            typed = ElementOf(*typed);
        }
        return typed ? typed->type : std::string();
    }

    // --- Expressions ---

    /// The type of the expression that ends with a token; nothing if it is unknown.
    std::optional<Typed> TypeOf(size_t last) const
    {
        const std::string_view text = Text(last);
        const std::string scope = ScopeAt(last);
        if (text == "]") {
            const size_t open = MatchBackward(tokens_, last);
            const std::optional<Typed> typed = open > 0 && open < last ? TypeOf(open - 1) : std::nullopt;
            return typed ? ElementOf(*typed) : std::nullopt;
        }
        if (text == ")") {
            return TypeOfBrackets(last);
        }
        if (text == "this") {
            return Typed{scope + "*", {}};
        }
        if (!IsName(text)) {
            return std::nullopt;
        }
        const std::string_view before = last > 0 ? Text(last - 1) : std::string_view();
        if (last > 1 && (before == "." || before == "->")) {
            const std::optional<Typed> typed = TypeOf(last - 2);
            const std::optional<Entry> owner = typed ? ClassOf(*typed, before == "->") : std::nullopt;
            return owner ? MemberType(*owner, text) : std::nullopt;
        }
        if (last > 1 && before == "::") {
            const std::optional<Entry> owner = ClassOf({Qualifier(last), scope}, false);
            if (owner) {
                return MemberType(*owner, text);
            }
        } else {
            if (const std::optional<Local> local = FindLocal(text, last)) {
                return local->type.empty() ? std::nullopt : std::optional(Typed{local->type, scope});
            }
            for (const Entry& type : ClassesAt(last)) {
                if (std::optional<Typed> typed = MemberType(type, text)) {
                    return typed;
                }
            }
        }
        for (const Entry& entry : Best(OfKind(Lookup(text), {Kind::Variable, Kind::Function}), scope)) {
            if (!entry.symbol->type.empty()) {
                return Typed{std::string(entry.symbol->type), std::string(entry.symbol->scope)};
            }
        }
        return std::nullopt;
    }

    /// A call, a cast or brackets around something.
    std::optional<Typed> TypeOfBrackets(size_t close) const
    {
        const size_t open = MatchBackward(tokens_, close);
        if (open >= close) {
            return std::nullopt;
        }
        const std::string scope = ScopeAt(close);
        const auto between = [this](size_t begin, size_t end) {
            std::string type;
            for (size_t i = begin; i < end; ++i) {
                type += (type.empty() || !cpp::IsWord(type.back()) || !cpp::IsWord(Text(i).front()) ? "" : " ");
                type += Text(i);
            }
            return type;
        };
        if (open > 0 && Text(open - 1) == ">") { // static_cast<T>(x), std::make_unique<T>(x), Get<T>()
            const size_t angle = MatchBackward(tokens_, open - 1);
            if (angle == 0 || angle >= open) {
                return std::nullopt;
            }
            const std::string type = between(angle + 1, open - 1);
            return Typed{Text(angle - 1).starts_with("make_") ? type + "*" : type, scope};
        }
        if (open > 0 && IsName(Text(open - 1))) {
            const std::optional<Typed> result = TypeOf(open - 1);
            if (result) {
                return result;
            }
            // TPoint(1, 2)
            return FindType(Text(open - 1), scope) ? std::optional(Typed{std::string(Text(open - 1)), scope}) : std::nullopt;
        }
        if (Text(open + 1) == "(") { // ((T*)x)
            const size_t end = MatchForward(tokens_, open + 1);
            if (end + 1 < close && (IsName(Text(end + 1)) || Text(end + 1) == "(" || Text(end + 1) == "this")) {
                return Typed{between(open + 2, end), scope};
            }
        }
        const bool dereferenced = Text(open + 1) == "*";
        std::optional<Typed> typed = close > open + 1 ? TypeOf(close - 1) : std::nullopt;
        return typed && dereferenced ? ElementOf(*typed) : typed;
    }

    /// Of an array, a pointer or a container.
    std::optional<Typed> ElementOf(Typed typed) const
    {
        for (int i = 0; i < kMaxDepth; ++i) {
            const TypeParts parts = Split(typed.type);
            if (parts.pointer) {
                typed.type.erase(typed.type.rfind('*'), 1);
                return typed;
            }
            if (!parts.arguments.empty()) {
                const bool second = In(LastPart(parts.name), kMaps) && parts.arguments.size() > 1;
                return Typed{parts.arguments[second ? 1 : 0], typed.scope};
            }
            const std::optional<Entry> found = parts.name.empty() ? std::nullopt : FindType(parts.name, typed.scope);
            if (found && found->symbol->kind == Kind::Type && !found->symbol->type.empty()) {
                typed = {std::string(found->symbol->type), std::string(found->symbol->scope)};
                continue;
            }
            return found ? MemberType(*found, "operator[]") : std::nullopt;
        }
        return std::nullopt;
    }

    /// "Vcl::Forms" before "::TForm".
    std::string Qualifier(size_t token) const
    {
        std::string qualifier;
        while (token > 1 && Text(token - 1) == "::") {
            size_t part = token - 2;
            if (Text(part) == ">") {
                const size_t angle = MatchBackward(tokens_, part);
                if (angle == 0 || angle >= part) {
                    break;
                }
                part = angle - 1;
            }
            if (!IsName(Text(part))) {
                break;
            }
            qualifier = std::string(Text(part)) + (qualifier.empty() ? "" : "::") + qualifier;
            token = part;
        }
        return qualifier;
    }

    // --- Where to go ---

    /// What a name may stand for.
    struct Resolved {
        std::vector<Entry> entries;
        std::optional<Local> local;
        bool object = false; ///< It is a member of something.
        bool guess = false;  ///< Of what is not known, so these are all that it may be.
    };

    void Use(size_t token, Found& found) const
    {
        Resolved resolved = Resolve(token);
        if (!resolved.local) {
            Usage(std::move(resolved.entries), CountArguments(token), found);
        } else if (resolved.local->token == token) {
            found.here = found.definition = true;
        } else {
            found.targets.push_back(AtToken(resolved.local->token, resolved.local->type));
        }
    }

    Resolved Resolve(size_t token) const
    {
        const std::string_view word   = Text(token);
        const std::string_view before = token > 0 ? Text(token - 1) : std::string_view();
        const std::string scope = ScopeAt(token);
        if (token > 1 && (before == "." || before == "->")) {
            const std::optional<Typed> typed = TypeOf(token - 2);
            if (const std::optional<Entry> owner = typed ? ClassOf(*typed, before == "->") : std::nullopt) {
                return {.entries = Members(*owner, word), .object = true};
            } else if (!typed) { // all that it may be
                std::vector<Entry> entries = OfKind(Lookup(word), {Kind::Variable, Kind::Function});
                std::erase_if(entries, [](const Entry& entry) { return entry.symbol->scope.empty(); });
                return {.entries = Best(std::move(entries)), .object = true, .guess = true};
            }
            return {.object = true, .guess = true};
        }
        if (before == "::" || (before == "~" && token > 1 && Text(token - 2) == "::")) {
            const std::string qualifier = Qualifier(before == "~" ? token - 1 : token);
            if (!qualifier.empty()) {
                if (const std::optional<Entry> owner = ClassOf({qualifier, scope}, false)) {
                    if (std::vector<Entry> members = Members(*owner, word); !members.empty()) {
                        return {.entries = std::move(members)};
                    }
                }
                const std::vector<Entry> all = Lookup(word);
                std::vector<Entry> entries = all;
                std::erase_if(entries, [&](const Entry& entry) {
                    return entry.symbol->scope.empty() || !ScopesFit(entry.symbol->scope, qualifier);
                });
                if (entries.empty() && qualifier == "std") { // the standard library may open its namespace with a macro
                    std::ranges::copy_if(all, std::back_inserter(entries),
                                         [](const Entry& entry) { return entry.symbol->scope.empty(); });
                }
                return {.entries = Best(std::move(entries), scope, true)};
            }
            std::vector<Entry> entries = Lookup(word); // ::Name
            std::erase_if(entries, [](const Entry& entry) { return !entry.symbol->scope.empty(); });
            return {.entries = Best(std::move(entries))};
        }
        if (std::optional<Local> local = FindLocal(word, token)) {
            return {.local = std::move(local)};
        }
        for (const Entry& type : ClassesAt(token)) {
            if (std::vector<Entry> members = Members(type, word); !members.empty()) {
                // In "TForm1::TForm1" the first one is the class, as is a base unless it is called.
                if (std::ranges::all_of(members, [&](const Entry& entry) {
                        return entry.symbol->kind == Kind::Function && LastPart(entry.symbol->scope) == word &&
                               (Text(token + 1) != "(" || word == type.symbol->name);
                    })) {
                    break;
                }
                return {.entries = std::move(members)};
            }
        }
        std::vector<Entry> entries = Lookup(word);
        const auto isMember = [this](const Entry& entry) { return IsMember(entry); };
        const bool members = std::ranges::all_of(entries, isMember);
        if (!members) { // a member of another class needs an object
            std::erase_if(entries, isMember);
        }
        std::erase_if(entries, [&word](const Entry& entry) { // a constructor is found with its class
            return entry.symbol->kind == Kind::Function && LastPart(entry.symbol->scope) == word;
        });
        const bool type  = std::ranges::any_of(entries, [](const Entry& entry) { return entry.symbol->kind == Kind::Class; });
        const bool guess = members && std::ranges::any_of(entries, [](const Entry& entry) { // of a base class nobody knows
            return entry.symbol->kind == Kind::Function || entry.symbol->kind == Kind::Variable;
        });
        return {.entries = Best(std::move(entries), scope, type), .guess = guess};
    }

    /// Whether it is in a class and not in a namespace.
    bool IsMember(const Entry& entry) const
    {
        const std::string_view scope = entry.symbol->scope;
        if (scope.empty()) {
            return false;
        }
        const auto [it, added] = isClass_.try_emplace(std::string(scope), false);
        if (added) {
            const std::vector<Entry> classes = OfKind(Lookup(LastPart(scope)), {Kind::Class});
            it->second = std::ranges::any_of(classes, [&](const Entry& type) { return ScopesFit(type.symbol->Full(), scope); });
        }
        return it->second;
    }

    /// How many arguments a call has; nothing if it is none.
    std::optional<int> CountArguments(size_t token) const
    {
        if (Text(token + 1) != "(") {
            return std::nullopt;
        }
        const size_t close = MatchForward(tokens_, token + 1);
        int count = close > token + 2 ? 1 : 0;
        for (size_t i = token + 2; i < close; ++i) {
            const std::string_view text = Text(i);
            if (text == "(" || text == "[" || text == "{") {
                i = MatchForward(tokens_, i);
            }
            count += text == "," ? 1 : 0;
        }
        return count;
    }

    /// Only the overloads that take so many arguments, if there are any.
    static void KeepFitting(std::vector<Entry>& entries, std::optional<int> arguments)
    {
        if (arguments) {
            const auto fits = [&arguments](const Entry& entry) {
                return entry.symbol->kind != Kind::Function ||
                       (*arguments >= entry.symbol->least && *arguments <= entry.symbol->most);
            };
            if (std::ranges::any_of(entries, fits)) {
                std::erase_if(entries, [&fits](const Entry& entry) { return !fits(entry); });
            }
        }
    }

    /// To the definitions of what is used, or to the declarations if there are none.
    void Usage(std::vector<Entry> entries, std::optional<int> arguments, Found& found) const
    {
        KeepFitting(entries, arguments);
        for (const Entry& entry : entries) {
            if (entry.symbol->definition) {
                AddTarget(entry, found);
                continue;
            }
            const std::vector<Entry> definitions = Counterparts(entry, true);
            for (const Entry& definition : definitions) {
                AddTarget(definition, found);
            }
            if (definitions.empty()) {
                AddTarget(entry, found);
            }
        }
        // Several declarations are of no use beside a definition, such as those of a class.
        if (std::ranges::any_of(found.targets, &Target::definition)) {
            std::erase_if(found.targets, [](const Target& target) { return !target.definition; });
        }
    }

    /// From a definition to the declaration and back again.
    void Counterpart(const Entry& entry, Found& found) const
    {
        for (const Entry& other : Counterparts(entry, !entry.symbol->definition)) {
            AddTarget(other, found);
        }
        if (found.targets.empty()) {
            found.here       = true;
            found.definition = entry.symbol->definition;
        }
    }

    std::vector<Entry> Counterparts(const Entry& entry, bool definition) const
    {
        const Symbol& symbol = *entry.symbol;
        std::vector<Entry> entries = OfKind(Lookup(symbol.name), {symbol.kind});
        std::erase_if(entries, [&](const Entry& other) {
            return other.symbol->definition != definition || !ScopesFit(other.symbol->scope, symbol.scope) ||
                   // A global name and one in a class are not the same.
                   (other.symbol->scope.empty() != symbol.scope.empty() && (IsMember(other) || IsMember(entry)));
        });
        std::vector<Entry> best;
        int least = INT_MAX;
        for (const Entry& other : entries) {
            int rating = Distance(entry.file, other.file);
            if (rating > 1 && entries.size() <= kMaxCompared) { // the source includes the header, not the other way round
                rating = std::min(rating, Distance(other.file, entry.file));
            }
            if (rating == kUnrelated && symbol.scope.empty()) { // something else with this name, in another program
                continue;
            }
            if (symbol.kind == Kind::Function) {
                rating += symbol.parameters == other.symbol->parameters ? 0 : symbol.most == other.symbol->most ? 5 : 20;
            }
            if (rating < least) {
                least = rating;
                best.clear();
            }
            if (rating == least) {
                best.push_back(other);
            }
        }
        return best;
    }

    void AddTarget(const Entry& entry, Found& found) const
    {
        const Symbol& symbol = *entry.symbol;
        Target target{entry.file->path, symbol.position, symbol.Label(), symbol.definition};
        const bool known = std::ranges::any_of(found.targets, [&target](const Target& other) {
            return other.position.line == target.position.line && other.position.column == target.position.column &&
                   KeyOf(other.path) == KeyOf(target.path);
        });
        if (!known && found.targets.size() < kMaxTargets) {
            found.targets.push_back(std::move(target));
        }
    }

    void AddInclude(const Snapshot::File& file, Found& found) const
    {
        const std::wstring name = ToLower(fs::path(FromUtf8(found.include)).lexically_normal().make_preferred().native());
        for (const Snapshot::File* include : file.includes) {
            const std::wstring key = KeyOf(include->symbols->path);
            if (key.ends_with(name) && (key.size() == name.size() || key[key.size() - name.size() - 1] == L'\\')) {
                found.targets.push_back({include->symbols->path, {}, found.include, true});
                return;
            }
        }
    }

    Target AtToken(size_t token, const std::string& type) const
    {
        const size_t at = tokens_[token].at;
        // Parsing up to there counts the lines as everywhere else.
        size_t line = 0;
        size_t start = 0;
        for (size_t i = 0; i < at; ++i) {
            if (text_[i] == '\n' || (text_[i] == '\r' && text_[i + 1] != '\n')) {
                ++line;
                start = i + 1;
            }
        }
        const auto units = [this](size_t begin, size_t end) { return FromUtf8(text_.substr(begin, end - begin)).size(); };
        return {file_->path, {line, units(start, at), units(at, tokens_[token].End())},
                std::string(tokens_[token].text) + (type.empty() ? "" : " : " + type), true};
    }

    bool IsAt(const Target& target, size_t position) const
    {
        return KeyOf(target.path) == KeyOf(file_->path) && std::ranges::any_of(file_->symbols, [&](const Symbol& symbol) {
            return symbol.at == position && symbol.position.line == target.position.line &&
                   symbol.position.column == target.position.column;
        });
    }

    bool InDirective(size_t position) const
    {
        bool found = false;
        cpp::ForEachPart(text_, [&](cpp::Part part, std::string_view piece) {
            const auto at = static_cast<size_t>(piece.data() - text_.data());
            found = found || (part == cpp::Part::Directive && position >= at && position < at + piece.size());
        });
        return found;
    }

    // --- References ---

public:
    Subject SubjectAt(size_t position) const
    {
        Subject subject;
        size_t begin = std::min(position, text_.size());
        size_t end   = begin;
        while (begin > 0 && cpp::IsWord(text_[begin - 1])) {
            --begin;
        }
        while (end < text_.size() && cpp::IsWord(text_[end])) {
            ++end;
        }
        const std::string_view word = text_.substr(begin, end - begin);
        if (!IsName(word) && word != "operator") {
            return subject;
        }
        const std::optional<size_t> token = TokenAt(begin);
        std::vector<Entry> entries;
        if (const Symbol* declared = DeclaredHere(begin)) {
            entries.push_back({declared->name, declared, file_.get()});
        } else if (word == "operator" || (!token && !InDirective(begin))) {
            return subject;
        } else if (!token) {
            entries = Best(OfKind(Lookup(word), {Kind::Macro}));
        } else {
            Resolved resolved = Resolve(*token);
            if (resolved.local) {
                subject.word  = word;
                subject.label = std::string(word) + (resolved.local->type.empty() ? "" : " : " + resolved.local->type);
                subject.files.push_back(file_->path);
                subject.local = tokens_[resolved.local->token].at;
                return subject;
            }
            entries = std::move(resolved.entries);
            KeepFitting(entries, CountArguments(*token));
        }
        subject.word  = word;
        subject.label = word;
        for (Entry& entry : entries) { // a constructor is called with the name of its class
            if (const std::optional<Entry> owner = OwnerOf(entry)) {
                entry = *owner;
            }
        }
        for (int pass = 0; pass < 2; ++pass) { // from a declaration to the definition and from there to the others
            for (const Entry& entry : std::vector(entries)) {
                for (const bool definition : {true, false}) {
                    for (const Entry& other : Counterparts(entry, definition)) {
                        if (std::ranges::none_of(entries, [&other](const Entry& e) { return e.symbol == other.symbol; })) {
                            entries.push_back(other);
                        }
                    }
                }
            }
        }
        for (const Entry& entry : entries) {
            if (subject.keys.insert(KeyOfEntry(entry)).second) {
                subject.files.push_back(entry.file->path);
            }
            subject.member = subject.member || IsMember(entry);
        }
        if (!entries.empty()) {
            const auto best = std::ranges::find_if(entries, [](const Entry& e) { return e.symbol->definition; });
            const Symbol& symbol = best == entries.end() ? *entries.front().symbol : *best->symbol;
            subject.label = symbol.Label();
            subject.kind  = symbol.kind;
        }
        return subject;
    }

    std::vector<Reference> ReferencesTo(const Subject& subject) const
    {
        std::vector<Reference> references;
        std::vector<std::string_view> directives;
        cpp::ForEachPart(text_, [&directives](cpp::Part part, std::string_view piece) {
            if (part == cpp::Part::Directive) {
                directives.push_back(piece);
            }
        });
        const auto directive = [&](size_t at) {
            const auto it = std::ranges::find_if(directives, [&](std::string_view piece) {
                const auto begin = static_cast<size_t>(piece.data() - text_.data());
                return at >= begin && at < begin + piece.size();
            });
            return it == directives.end() ? std::string_view() : *it;
        };
        ForEachWord(text_, subject.word, [&](size_t at) {
            Reference reference;
            if (Classify(subject, at, directive(at), reference)) {
                reference.at = at;
                references.push_back(std::move(reference));
            }
        });
        return references;
    }

    /// Calls back with the places of the whole word.
    static void ForEachWord(std::string_view text, std::string_view word, const std::function<void(size_t)>& take)
    {
        for (size_t at = text.find(word); at != text.npos; at = text.find(word, at + word.size())) {
            const size_t end = at + word.size();
            if ((at == 0 || !cpp::IsWord(text[at - 1])) && (end == text.size() || !cpp::IsWord(text[end]))) {
                take(at);
            }
        }
    }

private:
    /// Returns false if it is something else with the same name.
    bool Classify(const Subject& subject, size_t at, std::string_view directive, Reference& reference) const
    {
        const std::optional<size_t> token = TokenAt(at);
        if (subject.local) {
            const std::string_view before = token && *token > 0 ? Text(*token - 1) : std::string_view();
            if (!token || before == "." || before == "->" || before == "::") {
                return false;
            }
            const std::optional<Local> local = FindLocal(subject.word, *token);
            reference.kind = at == subject.local ? Reference::Kind::Definition : Reference::Kind::Use;
            return local && tokens_[local->token].at == subject.local;
        }
        if (const Symbol* declared = DeclaredHere(at)) {
            const Entry entry{declared->name, declared, file_.get()};
            if (Means(entry, subject)) {
                reference.kind = declared->definition ? Reference::Kind::Definition : Reference::Kind::Declaration;
                return true;
            }
            const std::optional<Entry> owner = OwnerOf(entry);
            return owner && Means(*owner, subject);
        }
        if (!token) {
            if (directive.empty() || directive.substr(0, directive.find_first_of("\"<")).find("include") != directive.npos) {
                reference.kind = Reference::Kind::Text;
                return true;
            }
            const std::vector<Entry> macros = Best(OfKind(Lookup(subject.word), {Kind::Macro}));
            if (!macros.empty()) {
                return std::ranges::any_of(macros, [&](const Entry& entry) { return Means(entry, subject); });
            }
            reference.certain = false; // in the text of a macro
            return true;
        }
        Resolved resolved = Resolve(*token);
        if (resolved.local || (resolved.object && !subject.member && !subject.keys.empty())) {
            return false;
        }
        if (resolved.object && resolved.guess) { // any class can be meant, not only the nearest one
            reference.certain = false;
            return true;
        }
        KeepFitting(resolved.entries, CountArguments(*token));
        reference.certain = !resolved.guess && !resolved.entries.empty();
        return resolved.entries.empty() ||
               std::ranges::any_of(resolved.entries, [&](const Entry& entry) { return Means(entry, subject); });
    }

    bool Means(const Entry& entry, const Subject& subject) const
    {
        const auto [it, added] = means_.try_emplace(entry.symbol, false);
        if (added) {
            const auto known = [&](const Entry& other) { return subject.keys.contains(KeyOfEntry(other)); };
            it->second = known(entry) || std::ranges::any_of(Counterparts(entry, true), known) ||
                         std::ranges::any_of(Counterparts(entry, false), known);
        }
        return it->second;
    }

    /// The same for the same symbol after the file was read again.
    static std::string KeyOfEntry(const Entry& entry)
    {
        return ToUtf8(KeyOf(entry.file->path)) + '|' + entry.symbol->Label();
    }

    /// The class of a constructor or destructor.
    std::optional<Entry> OwnerOf(const Entry& entry) const
    {
        const Symbol& symbol = *entry.symbol;
        const std::string_view name = symbol.name.starts_with('~') ? symbol.name.substr(1) : symbol.name;
        return symbol.kind == Kind::Function && !symbol.scope.empty() && LastPart(symbol.scope) == name
                   ? FindType(symbol.scope, {})
                   : std::nullopt;
    }

    std::optional<size_t> TokenAt(size_t position) const
    {
        const auto token = std::ranges::lower_bound(tokens_, position, {}, &cpp::Token::at);
        return token == tokens_.end() || token->at != position ? std::nullopt
                                                               : std::optional(static_cast<size_t>(token - tokens_.begin()));
    }

    /// The symbol whose name in its declaration or definition begins with the word at this place.
    const Symbol* DeclaredHere(size_t position) const
    {
        const size_t begin = position > 0 && code_[position - 1] == '~' ? position - 1 : position;
        const auto symbol = std::ranges::find(file_->symbols, begin, &Symbol::at);
        return symbol == file_->symbols.end() ? nullptr : &*symbol;
    }

    const Snapshot& snapshot_;
    std::string_view text_;
    std::string code_;
    Tokens tokens_;
    std::shared_ptr<const FileSymbols> file_;
    Unsaved unsaved_;
    std::unordered_set<std::wstring> replaced_; ///< The files that are not taken from the snapshot.
    mutable std::unordered_map<const FileSymbols*, bool> isReplaced_;
    mutable std::unordered_map<std::string, bool> isClass_;
    mutable std::unordered_map<const FileSymbols*, const Snapshot::File*> files_;
    mutable std::unordered_map<const Snapshot::File*, std::unordered_map<const Snapshot::File*, int>> reach_;
    mutable std::unordered_map<const Symbol*, bool> means_; ///< The subject.
    mutable int depth_ = 0;
};

/// A form names the class of each object, and as values its own components and methods.
std::vector<Reference> ReferencesInForm(const Subject& subject, const fs::path& path, std::string_view text)
{
    std::vector<Reference> references;
    const bool own = std::ranges::any_of(subject.files, [&path](const fs::path& file) { return SameUnit(file, path); });
    const bool type = subject.kind == Kind::Class;
    if (subject.local || (!type && !subject.member)) {
        return references;
    }
    Finder::ForEachWord(text, subject.word, [&](size_t at) {
        std::string_view before = text.substr(0, at);
        before.remove_prefix(before.find_last_of("\r\n") + 1); // npos + 1 is 0
        before.remove_prefix(std::min(before.find_first_not_of(" \t"), before.size()));
        const bool object = before.starts_with("object ") || before.starts_with("inherited ") || before.starts_with("inline ");
        const bool value  = !object && before.find(" = ") != before.npos && before.find('\'') == before.npos;
        const bool colon  = before.ends_with(": ");
        const bool other  = value && before.ends_with('.'); // DataModule1.Name
        if (type ? object && (colon || before.find(' ') + 1 == before.size()) : (object && !colon && own) || (value && (own || other))) {
            references.push_back({.kind = Reference::Kind::Form, .certain = type || !other, .at = at});
        }
    });
    return references;
}

/// The line without the spaces around it, cut off if it is long.
void ReadLine(std::string_view text, size_t begin, size_t end, Reference& reference)
{
    constexpr size_t kBefore = 160; // characters
    constexpr size_t kLength = 400;
    const std::wstring before = FromUtf8(text.substr(begin, reference.at - begin));
    reference.position.column = before.size();
    reference.line = before + FromUtf8(text.substr(reference.at, end - reference.at));
    const size_t first = std::min(before.find_first_not_of(L" \t"), before.size());
    const size_t cut   = before.size() - first > kBefore ? before.size() - kBefore / 2 : first;
    reference.line     = (cut > first ? L"..." : L"") + reference.line.substr(cut, kLength);
    reference.start    = before.size() - cut + (cut > first ? 3 : 0);
    reference.line.erase(reference.line.find_last_not_of(L" \t") + 1);
    std::ranges::replace(reference.line, L'\t', L' ');
}

/// The place and the line of each one; they are in the order of the text.
void Locate(std::string_view text, size_t length, std::vector<Reference>& references)
{
    size_t line  = 0;
    size_t begin = 0;
    for (Reference& reference : references) {
        size_t end = text.find_first_of("\r\n", begin);
        while (end < reference.at) {
            begin = end + (text.substr(end, 2) == "\r\n" ? 2 : 1);
            end   = text.find_first_of("\r\n", begin);
            ++line;
        }
        reference.position.line   = line;
        reference.position.length = length;
        ReadLine(text, begin, std::min(end, text.size()), reference);
    }
}

/// The nearest place with the same line.
std::optional<Reference> NearestPlace(std::string_view text, const Subject& subject, const Reference& reference)
{
    std::vector<Reference> places;
    Finder::ForEachWord(text, subject.word, [&places](size_t at) { places.push_back({.at = at}); });
    Locate(text, reference.position.length, places);
    std::optional<Reference> nearest;
    const auto distance = [&reference](const Reference& place) {
        return place.position.line > reference.position.line ? place.position.line - reference.position.line
                                                             : reference.position.line - place.position.line;
    };
    for (Reference& place : places) {
        if (place.line == reference.line && place.start == reference.start &&
            (!nearest || distance(place) < distance(*nearest))) {
            nearest = std::move(place);
        }
    }
    return nearest;
}

const Symbol* Nearest(const FileSymbols& present, const Target& target)
{
    const Symbol* nearest = nullptr;
    const auto distance = [&target](const Symbol& symbol) {
        return symbol.position.line > target.position.line ? symbol.position.line - target.position.line
                                                           : target.position.line - symbol.position.line;
    };
    for (const Symbol& symbol : present.symbols) {
        if (symbol.definition == target.definition && (!nearest || distance(symbol) < distance(*nearest)) &&
            symbol.Label() == target.label) {
            nearest = &symbol;
        }
    }
    return nearest;
}

} // namespace

Found Find(const Snapshot& snapshot, const Unsaved& unsaved, const fs::path& path, std::string_view text, size_t position)
{
    return Finder(snapshot, unsaved, path, text).At(position);
}

TextPosition PlaceIn(const FileSymbols& present, const Target& target)
{
    const Symbol* nearest = Nearest(present, target);
    return nearest ? nearest->position : target.position;
}

Subject SubjectAt(const Snapshot& snapshot, const Unsaved& unsaved, const fs::path& path, std::string_view text,
                  size_t position)
{
    Subject subject = Finder(snapshot, unsaved, path, text).SubjectAt(position);
    size_t begin = std::min(position, text.size());
    while (begin > 0 && cpp::IsWord(text[begin - 1])) {
        --begin;
    }
    std::vector<Reference> origin{{.at = begin}};
    Locate(text, FromUtf8(subject.word).size(), origin);
    subject.from   = path;
    subject.origin = std::move(origin.front());
    return subject;
}

Subject Again(const Snapshot& snapshot, const Unsaved& unsaved, const Subject& subject, std::string_view text)
{
    const std::optional<Reference> origin = NearestPlace(text, subject, subject.origin);
    Subject present = origin ? SubjectAt(snapshot, unsaved, subject.from, text, origin->at) : Subject();
    if (present.word == subject.word && present.local.has_value() == subject.local.has_value()) {
        return present;
    }
    return subject.local ? Subject() : subject; // the line is gone, but not what it was about
}

Subject SubjectOf(const Snapshot& snapshot, const Unsaved& unsaved, const Target& target, std::string_view text)
{
    const std::shared_ptr<const FileSymbols> present = Parse(target.path, text);
    const Symbol* symbol = Nearest(*present, target);
    return symbol ? SubjectAt(snapshot, unsaved, target.path, text, symbol->at + (symbol->name.starts_with('~') ? 1 : 0))
                  : Subject();
}

std::vector<Reference> ReferencesIn(const Snapshot& snapshot, const Unsaved& unsaved, const Subject& subject,
                                    const fs::path& path, std::string_view text)
{
    if (subject.word.empty() || text.find(subject.word) == text.npos) { // so in most files there is nothing to do
        return {};
    }
    std::vector<Reference> references = IsFormFile(path) ? ReferencesInForm(subject, path, text)
                                                         : Finder(snapshot, unsaved, path, text).ReferencesTo(subject);
    Locate(text, FromUtf8(subject.word).size(), references);
    return references;
}

TextPosition PlaceIn(std::string_view text, const Subject& subject, const Reference& reference)
{
    const std::optional<Reference> place = NearestPlace(text, subject, reference);
    return place ? place->position : reference.position;
}

bool IsFormFile(const fs::path& path)
{
    const std::wstring extension = ToLower(path.extension().native());
    return extension == L".dfm" || extension == L".fmx";
}

bool IsCppFile(const fs::path& path)
{
    const std::wstring extension = ToLower(path.extension().native());
    return In(std::wstring_view(extension), kSources) || In(std::wstring_view(extension), kHeaders);
}

std::optional<fs::path> OtherFile(const Snapshot& snapshot, const fs::path& path)
{
    const std::wstring extension = ToLower(path.extension().native());
    const bool source = In(std::wstring_view(extension), kSources);
    if (!source && !In(std::wstring_view(extension), kHeaders) && extension != L".dfm" && extension != L".fmx") {
        return std::nullopt;
    }
    const std::wstring stem = ToLower(path.stem().native());
    std::error_code error;
    for (const std::wstring_view other : source ? kHeaders : kSources) {
        fs::path beside = path;
        beside.replace_extension(other);
        if (const Snapshot::File* file = snapshot.FindFile(beside)) {
            return file->symbols->path; // as the project writes it
        }
        if (fs::is_regular_file(beside, error)) {
            return beside;
        }
    }
    // In another folder, such as Include and Source
    const Snapshot::File* own = snapshot.FindFile(path);
    const auto fits = [&](const fs::path& other) {
        const std::wstring type = ToLower(other.extension().native());
        return ToLower(other.stem().native()) == stem && In(std::wstring_view(type), source ? kHeaders : kSources);
    };
    for (const Snapshot::File* include : own ? own->includes : std::vector<const Snapshot::File*>()) {
        if (fits(include->symbols->path)) {
            return include->symbols->path;
        }
    }
    for (const auto& [key, file] : snapshot.Files()) {
        const bool together = own && std::ranges::any_of(file.projects, [own](uint32_t project) {
            return std::ranges::find(own->projects, project) != own->projects.end();
        });
        const bool includes = own && std::ranges::find(file.includes, own) != file.includes.end();
        if ((together || includes) && fits(file.symbols->path)) {
            return file.symbols->path;
        }
    }
    return std::nullopt;
}

} // namespace symbols
