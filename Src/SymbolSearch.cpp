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

#include "Completion.h"
#include "NamePattern.h"
#include "StandardHeaders.h"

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
    bool indexed = false; ///< A property such as "Strings[int Index]", which needs an index.
};

bool SameUnit(const fs::path& a, const fs::path& b)
{
    return KeyOf(a.parent_path() / a.stem()) == KeyOf(b.parent_path() / b.stem());
}

/// The path from a folder, with "/"; nothing if it is on another drive. The case does not matter.
std::optional<std::string> PathFrom(const fs::path& folder, const fs::path& path)
{
    const fs::path from = folder.lexically_normal();
    const fs::path to   = path.lexically_normal();
    if (KeyOf(from.root_path()) != KeyOf(to.root_path())) {
        return std::nullopt;
    }
    auto a = from.begin();
    auto b = to.begin();
    while (a != from.end() && b != to.end() && KeyOf(*a) == KeyOf(*b)) {
        ++a;
        ++b;
    }
    std::string result;
    for (; a != from.end(); ++a) {
        result += a->empty() ? "" : "../";
    }
    for (; b != to.end(); ++b) {
        result += (result.empty() || result.back() == '/' ? "" : "/") + ToUtf8(b->native());
    }
    return result;
}

bool IsBelow(const fs::path& path, const std::vector<fs::path>& folders)
{
    const std::wstring key = KeyOf(path);
    return std::ranges::any_of(folders, [&key](const fs::path& folder) { return key.starts_with(KeyOf(folder) + L"\\"); });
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

    Found At(size_t position, bool exact)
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
        const bool word = !exact || (end < text_.size() && cpp::IsWord(text_[end]));
        while (word && begin > 0 && cpp::IsWord(text_[begin - 1])) {
            --begin;
        }
        while (end < text_.size() && cpp::IsWord(text_[end])) {
            ++end;
        }
        if (begin == end || text_.substr(begin, end - begin) == "operator") {
            for (const size_t at : {begin, begin > 0 && !exact && begin == end ? begin - 1 : begin}) {
                if (found.targets.empty() && !found.here) {
                    AtOperator(at, found);
                }
            }
            return found;
        }
        const auto token = std::ranges::lower_bound(tokens_, begin, {}, &cpp::Token::at);
        if ((text_[begin] >= '0' && text_[begin] <= '9')) {
            return found;
        }
        const std::string name(text_.substr(begin, end - begin));
        if (token == tokens_.end() || token->at != begin) {
            if (InDirective(begin)) { // #ifdef NAME
                found.word = name;
                Usage(Best(OfKind(Lookup(name), {Kind::Macro})), {}, found);
                if (std::ranges::any_of(found.targets, [&](const Target& t) { return IsAt(t, begin); })) {
                    found.targets.clear();
                    found.here = found.definition = true;
                }
            }
            return found;
        }
        const auto index = static_cast<size_t>(token - tokens_.begin());
        if (!IsName(name)) {
            return found;
        }
        found.word = name;
        const size_t declared = begin > 0 && code_[begin - 1] == '~' ? begin - 1 : begin;
        for (const Symbol& symbol : file_->symbols) {
            if (symbol.at == declared) {
                Counterpart({symbol.name, &symbol, file_.get()}, found);
                return found;
            }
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

    static std::string PairOf(const TypeParts& map)
    {
        return "std::pair<" + map.arguments[0] + "," + map.arguments[1] + ">";
    }

    /// The type of a member that is used with an object of this type. In a container or a pair it depends on the arguments.
    std::optional<Typed> TypeOfMember(const Entry& owner, std::string_view name, Typed object) const
    {
        const std::optional<Typed> typed = MemberType(owner, name);
        TypeParts parts = Split(object.type);
        for (int i = 0; i < kMaxDepth && parts.arguments.empty() && !parts.name.empty(); ++i) { // behind an alias
            const std::optional<Entry> alias = FindType(parts.name, object.scope);
            if (!alias || alias->symbol->kind != Kind::Type) {
                return typed;
            }
            object = {std::string(alias->symbol->type), std::string(alias->symbol->scope)};
            parts  = Split(object.type);
        }
        if (parts.arguments.empty()) {
            return typed;
        }
        if (LastPart(parts.name) == "pair" && parts.arguments.size() > 1 && (name == "first" || name == "second")) {
            return Typed{parts.arguments[name == "first" ? 0 : 1], object.scope};
        }
        if (!typed) {
            return typed;
        }
        constexpr std::array<std::string_view, 3> kElements{"reference", "const_reference", "value_type"};
        constexpr std::array<std::string_view, 6> kIterators{"iterator", "const_iterator", "reverse_iterator",
                                                             "const_reverse_iterator", "pointer", "const_pointer"};
        const std::string type = Split(typed->type).name;
        const std::string_view last = LastPart(type);
        const bool map = In(LastPart(parts.name), kMaps) && parts.arguments.size() > 1;
        if (map && last == "mapped_type") {
            return Typed{parts.arguments[1], object.scope};
        }
        const std::string element = map ? PairOf(parts) : parts.arguments.front();
        if (In(last, kElements)) {
            return Typed{element, object.scope};
        }
        if (In(last, kIterators)) { // it is used like a pointer
            return Typed{element + "*", object.scope};
        }
        return type.empty() ? typed : WithArgument(*typed, parts);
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
                const bool indexed = member.symbol->kind == Kind::Variable && member.symbol->most > 0;
                return Typed{std::string(member.symbol->type), member.symbol->Full(), indexed};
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
    const Symbol* FunctionAt(size_t token) const { return FunctionAround(tokens_[token].at); }

    const Symbol* FunctionAround(size_t at) const
    {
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
    std::string ScopeAt(size_t token) const { return ScopeAround(tokens_[token].at); }

    std::string ScopeAround(size_t at) const
    {
        const Symbol* found = FunctionAround(at);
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
    std::vector<Entry> ClassesAt(size_t token) const { return ClassesAround(ScopeAt(token)); }

    std::vector<Entry> ClassesAround(std::string scope) const
    {
        std::vector<Entry> classes;
        for (; !scope.empty(); scope = WithoutLast(scope)) {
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
        std::optional<Local> found;
        VisitNames(*function, from, [&](size_t token) {
            if (Text(token) == name) {
                found = DeclaredAt(token, function);
            }
            return !found;
        });
        return found;
    }

    /// The words from a token back to the begin of the function, without what is in blocks that have ended.
    ///
    /// @param take  Returns whether to go on.
    template <typename Take>
    void VisitNames(const Symbol& function, size_t from, const Take& take) const
    {
        const auto begin = static_cast<size_t>(std::ranges::lower_bound(tokens_, function.begin, {}, &cpp::Token::at) -
                                               tokens_.begin());
        for (size_t i = from + 1; i-- > begin;) {
            const std::string_view text = tokens_[i].text;
            if (text == "}" || text == ")" || text == "]") {
                size_t open = MatchBackward(tokens_, i);
                if (open >= i) {
                    return;
                }
                if (text == "}" && open > begin && Text(open - 1) == ")") { // for (...) {...} is over
                    const size_t head = MatchBackward(tokens_, open - 1);
                    open = head < open ? head : open;
                    i = open;
                } else if (text != ")" || !Declares(open, function)) {
                    i = open;
                }
                continue;
            }
            if (IsName(text) && !take(i)) {
                return;
            }
        }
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
            typed = ElementOf(*typed, true);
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
            return owner ? TypeOfMember(*owner, text, *typed) : std::nullopt;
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
    ///
    /// @param loop  What "for" takes from it, otherwise what "[]" does. Only for a map this is not the same.
    std::optional<Typed> ElementOf(Typed typed, bool loop = false) const
    {
        if (typed.indexed) {
            typed.indexed = false;
            return typed;
        }
        for (int i = 0; i < kMaxDepth; ++i) {
            const TypeParts parts = Split(typed.type);
            if (parts.pointer) {
                typed.type.erase(typed.type.rfind('*'), 1);
                return typed;
            }
            if (!parts.arguments.empty()) {
                const bool map = In(LastPart(parts.name), kMaps) && parts.arguments.size() > 1;
                return Typed{map && loop ? PairOf(parts) : parts.arguments[map ? 1 : 0], typed.scope};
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

    Resolved Resolve(size_t token) const { return Resolve(token, Text(token)); }

    /// @param word  The name that begins there, which can be that of an operator.
    Resolved Resolve(size_t token, std::string_view word) const
    {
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

    // --- Operators ---

    /// At "operator" and what follows it, or at the use of one.
    void AtOperator(size_t position, Found& found) const
    {
        for (size_t i = 0; i < tokens_.size() && tokens_[i].at <= position; ++i) {
            if (tokens_[i].text != "operator") {
                continue;
            }
            size_t next = i + 1; // behind the name
            next += (Text(next) == "(" && Text(next + 1) == ")") || (Text(next) == "[" && Text(next + 1) == "]") ? 2 : 0;
            while (next < tokens_.size() && !In(Text(next), std::array<std::string_view, 4>{"(", ")", ";", ","})) {
                ++next;
            }
            if (position >= tokens_[next - 1].End()) {
                continue;
            }
            found.begin = tokens_[i].at;
            found.end   = tokens_[next - 1].End();
            for (const Symbol& symbol : file_->symbols) {
                if (symbol.at == found.begin) {
                    found.word = symbol.name;
                    Counterpart({symbol.name, &symbol, file_.get()}, found);
                    return;
                }
            }
            found.word = "operator"; // called by its name
            for (size_t k = i + 1; k < next; ++k) {
                found.word += cpp::IsWord(found.word.back()) && cpp::IsWord(Text(k).front()) ? " " : "";
                found.word += Text(k);
            }
            std::vector<Entry> entries = Resolve(i, found.word).entries;
            if (Text(next) == "(") {
                KeepFitting(entries, CountArguments(next - 1));
                KeepBest(entries, ArgumentsAt(next), 0);
            }
            Usage(std::move(entries), {}, found);
            return;
        }
        UseOperator(position, found);
    }

    /// What an operator is used with.
    struct Operand {
        enum class Kind { Unknown, Expression, Number, Text };
        Kind kind = Kind::Unknown;
        Typed typed;
        size_t last = 0; ///< The token where it ends.
    };

    void UseOperator(size_t position, Found& found) const
    {
        if (position >= code_.size()) {
            return;
        }
        const auto it = std::ranges::upper_bound(tokens_, position, {}, &cpp::Token::at);
        if (it == tokens_.begin()) {
            return;
        }
        auto token = static_cast<size_t>(it - tokens_.begin()) - 1;
        if (position >= tokens_[token].End()) {
            return;
        }
        if (Text(token) == "]") {
            token = MatchBackward(tokens_, token);
            if (token >= tokens_.size()) {
                return;
            }
        }
        std::string op(Text(token));
        size_t end = tokens_[token].End();
        std::vector<Operand> operands;
        bool postfix = false;
        bool prefix  = false;
        if (op == "(" || op == "[") {
            const size_t close = MatchForward(tokens_, token);
            if (token == 0 || close >= tokens_.size() || !IsObject(token - 1)) {
                return;
            }
            operands = ArgumentsAt(token);
            operands.insert(operands.begin(), OperandAt(token - 1));
            op += op == "(" ? ")" : "]";
        } else {
            // The characters are tokens of their own, so find out where the operator begins.
            constexpr std::string_view kCharacters = "+-*/%^&|~!=<>";
            constexpr std::array<std::string_view, 24> kLong{"<<=", ">>=", "<=>", "->*", "<<", ">>", "<=", ">=",
                                                             "==",  "!=",  "&&",  "||",  "+=", "-=", "*=", "/=",
                                                             "%=",  "^=",  "&=",  "|=",  "++", "--", "->", ""};
            if (kCharacters.find(op.front()) == kCharacters.npos) {
                return;
            }
            size_t begin = tokens_[token].at;
            while (begin > 0 && kCharacters.find(code_[begin - 1]) != kCharacters.npos) {
                --begin;
            }
            for (;;) {
                const std::string_view rest = std::string_view(code_).substr(begin);
                op = *std::ranges::find_if(kLong, [&rest](std::string_view text) { return rest.starts_with(text); });
                op = op.empty() ? std::string(rest.substr(0, 1)) : op;
                if (position < begin + op.size()) {
                    break;
                }
                begin += op.size();
            }
            end   = begin + op.size();
            token = static_cast<size_t>(std::ranges::lower_bound(tokens_, begin, {}, &cpp::Token::at) - tokens_.begin());
            const Operand left = LeftOf(token, op);
            postfix = left.kind != Operand::Kind::Unknown && (op == "++" || op == "--" || op == "->");
            prefix  = left.kind == Operand::Kind::Unknown;
            if (prefix && !In(std::string_view(op), std::array<std::string_view, 8>{"-", "+", "*", "&", "!", "~", "++", "--"})) {
                return;
            }
            if (!prefix) {
                if (left.kind == Operand::Kind::Expression && IsDeclared(left.last)) { // Type name = ...
                    return;
                }
                operands.push_back(left);
            }
            if (!postfix) {
                const auto right = std::ranges::lower_bound(tokens_, end, {}, &cpp::Token::at);
                operands.push_back(RightOf(static_cast<size_t>(right - tokens_.begin())));
            }
        }
        std::vector<Entry> entries = OperatorsFor("operator" + op, operands, postfix);
        if (entries.empty() && !prefix) { // C++20 makes them of others
            const bool compares = op == "<" || op == ">" || op == "<=" || op == ">=";
            entries = op == "!=" ? OperatorsFor("operator==", operands, false)
                      : compares ? OperatorsFor("operator<=>", operands, false)
                                 : entries;
        }
        if (entries.empty()) {
            return;
        }
        found.word  = "operator" + op;
        found.end   = end;
        found.begin = tokens_[token].at;
        Usage(std::move(entries), {}, found);
    }

    /// Those of the class of the first operand, and those outside of a class that take one of the operands.
    std::vector<Entry> OperatorsFor(const std::string& name, const std::vector<Operand>& operands, bool postfix) const
    {
        const bool counter = postfix && !name.ends_with('>'); // "x++" has an int that nobody passes
        const int count = static_cast<int>(operands.size()) + (counter ? 1 : 0);
        std::vector<Entry> members;
        if (const Operand& first = operands.front(); first.kind == Operand::Kind::Expression && !IsPointer(first.typed)) {
            if (const std::optional<Entry> owner = ClassOf(first.typed, false)) {
                members = Members(*owner, name);
                std::erase_if(members, [count](const Entry& entry) {
                    return count - 1 < entry.symbol->least || count - 1 > entry.symbol->most;
                });
            }
        }
        std::vector<Entry> entries;
        int best = 0;
        const auto rate = [&](const Entry& entry, int rating) {
            if (rating > best) {
                best = rating;
                entries.clear();
            }
            if (rating == best && rating > 0) {
                entries.push_back(entry);
            }
        };
        constexpr int kOwn = 100; // whatever the others are, it is one for the first operand
        const std::vector<Operand> others(operands.begin() + 1, operands.end());
        for (const Entry& entry : members) {
            rate(entry, kOwn + kSame + Rating(entry, others));
        }
        if (name != "operator()" && name != "operator[]" && name != "operator=" && name != "operator->") {
            std::vector<Entry> free = OfKind(Lookup(name), {Kind::Function});
            std::erase_if(free, [&](const Entry& entry) {
                return count < entry.symbol->least || count > entry.symbol->most || IsMember(entry) ||
                       Distance(file_.get(), entry.file) == kUnrelated;
            });
            for (const Entry& entry : free) {
                const std::vector<std::string> parameters = ParametersOf(*entry.symbol);
                bool own = false;
                for (size_t i = 0; i < std::min(parameters.size(), operands.size()); ++i) {
                    own = own || (operands[i].kind == Operand::Kind::Expression && !IsPointer(operands[i].typed) &&
                                  Fit(parameters[i], entry.symbol->scope, operands[i]) > 0 &&
                                  !Split(parameters[i]).name.empty());
                }
                if (own) {
                    rate(entry, kOwn + Rating(entry, operands));
                }
            }
        }
        return entries;
    }

    /// Only the overloads that fit the operands best.
    ///
    /// @param worst  Those that are rated lower are kept only if all are.
    void KeepBest(std::vector<Entry>& entries, const std::vector<Operand>& operands, int worst) const
    {
        int best = INT_MIN;
        for (const Entry& entry : entries) {
            best = std::max(best, Rating(entry, operands));
        }
        if (best > worst) {
            std::erase_if(entries, [&](const Entry& entry) { return Rating(entry, operands) < best; });
        }
    }

    static std::vector<std::string> ParametersOf(const Symbol& symbol)
    {
        std::string_view all = symbol.parameters;
        all = all.substr(0, all.size() - (all.ends_with(" const") ? 6 : 0));
        return all.empty() ? std::vector<std::string>() : Split("x<" + std::string(all) + ">").arguments;
    }

    int Rating(const Entry& entry, const std::vector<Operand>& operands) const
    {
        const std::vector<std::string> parameters = ParametersOf(*entry.symbol);
        int rating = 0;
        for (size_t i = 0; i < std::min(parameters.size(), operands.size()); ++i) {
            rating += Fit(parameters[i], entry.symbol->scope, operands[i]);
        }
        return rating;
    }

    static constexpr int kSame = 3;

    /// How well an operand fits a parameter: kSame, less for an ancestor or a literal, below 0 if it does not.
    int Fit(const std::string& parameter, std::string_view scope, const Operand& operand) const
    {
        constexpr std::array<std::string_view, 11> kTexts{"String",  "UnicodeString", "AnsiString", "WideString",
                                                          "string",  "wstring",       "char",       "wchar_t",
                                                          "string_view", "wstring_view", "Variant"};
        constexpr std::array<std::string_view, 14> kNumbers{"int",   "long",   "short", "unsigned", "double", "float", "size_t",
                                                            "__int64", "int64_t", "int32_t", "Integer", "Double", "Extended",
                                                            "Currency"};
        const auto nameOf = [](std::string_view type) { // also "int", which is no name
            const std::string name = Split(type).name;
            if (!name.empty()) {
                return std::string(LastPart(name));
            }
            std::string word;
            for (const cpp::Token& token : cpp::Tokens(type)) {
                word = cpp::IsWord(token.text.front()) && token.text != "const" ? std::string(token.text) : word;
            }
            return word;
        };
        const std::string name = nameOf(parameter);
        switch (operand.kind) {
        case Operand::Kind::Text:
            return In(std::string_view(name), kTexts) ? 1 : -1;
        case Operand::Kind::Number:
            return In(std::string_view(name), kNumbers) ? 1 : -1;
        case Operand::Kind::Unknown:
            return 0;
        default:
            break;
        }
        const std::string own = nameOf(operand.typed.type);
        if (own.empty() || own == "auto") {
            return 0;
        }
        const int pointer = IsPointer(operand.typed) != IsPointer({parameter, std::string(scope)}) ? -2 : 0;
        if (own == name) {
            return kSame + pointer;
        }
        const std::optional<Entry> from = ClassOf(operand.typed, false);
        const std::optional<Entry> to   = ClassOf({parameter, std::string(scope)}, false);
        if (from && to && from->symbol->Full() == to->symbol->Full()) {
            return kSame + pointer;
        }
        return from && to && IsDescendant(*from, to->symbol->Full()) ? 1 + pointer : -1;
    }

    bool IsDescendant(const Entry& type, const std::string& ancestor, int depth = 0) const
    {
        for (const std::string& base : depth < kMaxDepth ? Bases(type) : std::vector<std::string>()) {
            if (const std::optional<Entry> next = ClassOf({base, std::string(type.symbol->scope)}, false);
                next && next->symbol != type.symbol &&
                (next->symbol->Full() == ancestor || IsDescendant(*next, ancestor, depth + 1))) {
                return true;
            }
        }
        return false;
    }

    /// Also behind an alias.
    bool IsPointer(Typed typed) const
    {
        for (int i = 0; i < kMaxDepth; ++i) {
            const TypeParts parts = Split(typed.type);
            if (parts.pointer) {
                return true;
            }
            const std::optional<Entry> found = parts.name.empty() ? std::nullopt : FindType(parts.name, typed.scope);
            if (!found || found->symbol->kind != Kind::Type) {
                return false;
            }
            typed = {std::string(found->symbol->type), std::string(found->symbol->scope)};
        }
        return false;
    }

    /// Whether an expression ends at the token.
    bool IsOperand(size_t token) const
    {
        const std::string_view text = Text(token);
        return IsName(text) || text == ")" || text == "]" || text == "this" || IsQuote(text) ||
               (!text.empty() && text.front() >= '0' && text.front() <= '9');
    }

    /// Whether what is before a "(" or a "[" is an object, and not a function, a type or what is declared there.
    bool IsObject(size_t token) const
    {
        if (!IsName(Text(token))) {
            return Text(token) == ")" || Text(token) == "]";
        }
        if (IsDeclared(token)) {
            return false;
        }
        const Resolved resolved = Resolve(token);
        return resolved.local ||
               (!resolved.entries.empty() && resolved.entries.front().symbol->kind == Kind::Variable && !resolved.guess);
    }

    /// Whether the name declares a variable or a symbol itself.
    bool IsDeclared(size_t token) const
    {
        if (!IsName(Text(token))) {
            return false;
        }
        const std::optional<Local> local = FindLocal(Text(token), token);
        return (local && local->token == token) || std::ranges::any_of(file_->symbols, [&](const Symbol& symbol) {
                   return symbol.at == tokens_[token].at;
               });
    }

    Operand OperandAt(size_t last) const
    {
        const std::string_view text = Text(last);
        if (!text.empty() && text.front() >= '0' && text.front() <= '9') {
            return {Operand::Kind::Number, {}, last};
        }
        if (IsQuote(text)) {
            return {Operand::Kind::Text, {}, last};
        }
        return {Operand::Kind::Expression, TypeOf(last).value_or(Typed{}), last};
    }

    /// Of a string or a character only the first quotation mark is a token.
    static bool IsQuote(std::string_view token) { return token == "\"" || token == "'"; }

    /// Whether the token is the L in L"text".
    bool IsPrefix(size_t token) const
    {
        constexpr std::array<std::string_view, 9> kPrefixes{"L", "u8", "u", "U", "R", "LR", "u8R", "uR", "UR"};
        return IsQuote(Text(token + 1)) && tokens_[token].End() == tokens_[token + 1].at && In(Text(token), kPrefixes);
    }

    /// The token where the expression that ends with a token begins, such as "a" in "a.b(c)[d]".
    size_t BeginOf(size_t last) const
    {
        size_t at = last;
        for (;;) {
            if (IsQuote(Text(at))) {
                return at > 0 && IsPrefix(at - 1) ? at - 1 : at;
            }
            if (Text(at) == ")" || Text(at) == "]") {
                const size_t open = MatchBackward(tokens_, at);
                if (open >= at) {
                    return at;
                }
                at = open;
                if (at > 0 && Text(at - 1) == ">") {
                    const size_t angle = MatchBackward(tokens_, at - 1);
                    if (angle > 0 && angle < at) {
                        at = angle - 1;
                        continue;
                    }
                }
                if (at == 0 || !IsOperand(at - 1)) {
                    return at;
                }
                --at;
            } else if (at > 1 && (Text(at - 1) == "." || Text(at - 1) == "->" || Text(at - 1) == "::")) {
                at -= 2;
            } else {
                return at;
            }
        }
    }

    /// Of a chain such as "stream << a << b" it is the first one, since each step has its type. Kind::Unknown if there is none.
    Operand LeftOf(size_t token, std::string_view op) const
    {
        if (token == 0 || !IsOperand(token - 1)) {
            return {};
        }
        size_t last = token - 1;
        while (op == "<<" || op == ">>") {
            const size_t begin = BeginOf(last);
            if (begin < 3 || Text(begin - 1) != op.substr(1) || Text(begin - 2) != op.substr(1) ||
                tokens_[begin - 1].at != tokens_[begin - 2].End() || !IsOperand(begin - 3)) {
                break;
            }
            last = begin - 3;
        }
        return OperandAt(last);
    }

    /// The expression that begins with a token, as far as the operator before it takes it.
    Operand RightOf(size_t at) const
    {
        if (at + 1 < tokens_.size() && IsPrefix(at)) {
            ++at;
        }
        if (Text(at) == "(") {
            at = MatchForward(tokens_, at);
        } else if (!IsOperand(at) || Text(at) == ")" || Text(at) == "]") {
            return {};
        }
        for (;;) {
            const std::string_view next = Text(at + 1);
            if (next == "(" || next == "[") {
                at = MatchForward(tokens_, at + 1);
            } else if ((next == "." || next == "->" || next == "::") && IsName(Text(at + 2))) {
                at += 2;
            } else {
                break;
            }
        }
        return at < tokens_.size() ? OperandAt(at) : Operand{};
    }

    /// Those in the brackets.
    std::vector<Operand> ArgumentsAt(size_t open) const
    {
        std::vector<Operand> arguments;
        const size_t close = MatchForward(tokens_, open);
        if (close >= tokens_.size() || close == open + 1) {
            return arguments;
        }
        size_t begin = open + 1;
        for (size_t i = open + 1; i <= close; ++i) {
            const std::string_view text = Text(i);
            if (i < close && (text == "(" || text == "[" || text == "{")) {
                i = MatchForward(tokens_, i);
                continue;
            }
            if (i < close && text != ",") {
                continue;
            }
            // Only if it is a single expression, as "a + b" can be anything
            Operand argument = RightOf(begin);
            arguments.push_back(argument.last + 1 == i ? std::move(argument) : Operand{});
            begin = i + 1;
        }
        return arguments;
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
               std::ranges::any_of(resolved.entries, [&](const Entry& entry) {
                   const std::optional<Entry> owner = OwnerOf(entry); // of a constructor, such as in ": TBase(1)"
                   return Means(entry, subject) || (owner && Means(*owner, subject));
               });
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

    // --- Missing headers ---

    /// What the file includes, also through others.
    struct Reached {
        std::unordered_set<const Snapshot::File*> files;
        std::unordered_set<std::wstring> names; ///< In lower case without the folder, also of those that were not found.
    };

    /// Whether a file of the projects or this one defines the macro. What only the options of a project define is not known.
    bool IsSet(std::string_view macro) const
    {
        return std::ranges::any_of(OfKind(Lookup(macro), {Kind::Macro}), [this](const Entry& entry) {
            const Snapshot::File* file = FileOf(entry.file);
            return entry.file == file_.get() || (file && !file->projects.empty());
        });
    }

    Reached Includes() const
    {
        Reached reached;
        std::deque<std::pair<const Snapshot::File*, const FileSymbols*>> next{{FileOf(file_.get()), file_.get()}};
        const auto visit = [&](const Snapshot::File* file) {
            if (reached.files.insert(file).second) {
                const auto changed = std::ranges::find_if(unsaved_, [&](const auto& other) {
                    return IsReplaced(file->symbols.get()) && KeyOf(other->path) == KeyOf(file->symbols->path);
                });
                next.emplace_back(file, changed == unsaved_.end() ? file->symbols.get() : changed->get());
            }
        };
        while (!next.empty()) {
            const auto [file, symbols] = next.front();
            next.pop_front();
            const auto leftOut = [this](const Include& include) { return !include.needs.empty() && !IsSet(include.needs); };
            const bool changed = !file || file->symbols.get() != symbols || std::ranges::any_of(symbols->includes, leftOut);
            for (const Include& include : symbols->includes) {
                if (leftOut(include)) {
                    continue;
                }
                const fs::path name = fs::path(FromUtf8(include.name)).lexically_normal().make_preferred();
                reached.names.insert(ToLower(name.filename().native()));
                if (!changed) {
                    continue;
                }
                const std::wstring end = L"\\" + ToLower(name.native());
                const auto fits = [&end](const Snapshot::File* other) { return KeyOf(other->symbols->path).ends_with(end); };
                if (file) {
                    if (const auto it = std::ranges::find_if(file->includes, fits); it != file->includes.end()) {
                        visit(*it);
                        continue;
                    }
                }
                for (const auto& [key, other] : snapshot_.Files()) { // the line is a new one
                    if (key.ends_with(end)) {
                        visit(&other);
                        break;
                    }
                }
            }
            if (!changed) {
                std::ranges::for_each(file->includes, visit);
            }
        }
        return reached;
    }

    /// How to include a header of a project or a library; nothing if the compiler would not find it.
    std::optional<Header> Spell(const fs::path& header, const std::vector<fs::path>& folders) const
    {
        std::optional<std::string> own = PathFrom(file_->path.parent_path(), header);
        if (own && !own->starts_with("../")) {
            return Header{std::move(*own), false};
        }
        std::optional<std::string> best;
        for (const fs::path& folder : folders) {
            std::optional<std::string> name = PathFrom(folder, header);
            if (name && !name->starts_with("../") && (!best || name->size() < best->size())) {
                best = std::move(name);
            }
        }
        const Snapshot::File* file = snapshot_.FindFile(header);
        const bool project = file && !file->projects.empty();
        if (best) {
            return Header{std::move(*best), !project};
        }
        return own && project ? std::optional(Header{std::move(*own), false}) : std::nullopt;
    }

public:
    MissingHeaders Missing(size_t position, const HeaderFolders& known, const std::vector<fs::path>& folders,
                           const std::vector<fs::path>& system) const
    {
        constexpr size_t kMaxHeaders = 5;
        size_t begin = std::min(position, text_.size());
        size_t end   = begin;
        while (begin > 0 && cpp::IsWord(text_[begin - 1])) {
            --begin;
        }
        while (end < text_.size() && cpp::IsWord(text_[end])) {
            ++end;
        }
        const std::string_view word = text_.substr(begin, end - begin);
        const std::optional<size_t> token = TokenAt(begin);
        if (word.empty() || !IsName(word) || !token || DeclaredHere(begin)) {
            return {};
        }
        const std::string_view before = *token > 0 ? Text(*token - 1) : std::string_view();
        if (before == "." || before == "->" || before == "~" || word == "std") {
            return {};
        }
        const std::string qualifier = before == "::" ? Qualifier(*token) : std::string();
        if (before != "::") {
            const Resolved resolved = Resolve(*token);
            if (resolved.local || (!resolved.guess && std::ranges::any_of(resolved.entries, [this](const Entry& entry) {
                    return IsMember(entry);
                }))) {
                return {};
            }
        }
        const Reached reached = Includes();
        const bool standard = qualifier == "std" || qualifier.starts_with("std::");
        const auto fits = [&](std::string_view scope) {
            return qualifier.empty() || (scope.empty() ? standard : ScopesFit(scope, qualifier));
        };

        std::vector<Entry> entries = Lookup(word);
        std::erase_if(entries, [&](const Entry& entry) {
            const Symbol& symbol = *entry.symbol;
            return !fits(symbol.scope) || IsMember(entry) || (symbol.kind == Kind::Class && !symbol.definition);
        });
        for (const Entry& entry : entries) {
            // The standard library announces some types, such as std::string, where they cannot be used yet.
            const Snapshot::File* file = FileOf(entry.file);
            if (entry.file == file_.get() ||
                (file && reached.files.contains(file) && !(standard && entry.symbol->kind == Kind::Type))) {
                return {};
            }
        }

        const bool open = qualifier.empty() && std::ranges::find(file_->usings, "std") != file_->usings.end();
        if (const std::string_view name = StandardHeader(word, qualifier, open); !name.empty()) {
            const auto includes = [&reached](const std::wstring& header) {
                return reached.names.contains(header) || std::ranges::any_of(reached.files, [&header](const Snapshot::File* file) {
                    return ToLower(file->symbols->path.filename().native()) == header;
                });
            };
            const std::wstring header = FromUtf8(name);
            if (includes(header) || (header.starts_with(L'c') && includes(header.substr(1) + L".h"))) {
                return {};
            }
            return {{{std::string(name), true}}, {}};
        }
        if (standard) {
            return {};
        }

        std::vector<std::pair<int, Header>> found;
        const auto add = [&](int rank, Header header) {
            const fs::path name = fs::path(FromUtf8(header.name)).filename();
            if (reached.names.contains(ToLower(name.native()))) {
                return;
            }
            const auto other = std::ranges::find_if(found, [&header](const auto& item) {
                return ToLower(FromUtf8(item.second.name)) == ToLower(FromUtf8(header.name));
            });
            if (other == found.end()) {
                found.emplace_back(rank, std::move(header));
            }
        };
        const Snapshot::File* own = FileOf(file_.get());
        for (const Entry& entry : entries) {
            const std::wstring extension = ToLower(entry.file->path.extension().native());
            if (!In(std::wstring_view(extension), kHeaders) || IsBelow(entry.file->path, system)) {
                continue;
            }
            const Snapshot::File* file = FileOf(entry.file);
            const bool project = own && file && std::ranges::any_of(file->projects, [own](uint32_t i) {
                return std::ranges::find(own->projects, i) != own->projects.end();
            });
            if (std::optional<Header> header = Spell(entry.file->path, folders)) {
                add(project ? 0 : !header->system ? 1 : 2, std::move(*header));
            }
        }
        const auto reaches = [&reached](std::wstring_view first, std::wstring_view prefix) {
            return std::ranges::any_of(reached.names, [&](const std::wstring& name) { return name == first || name.starts_with(prefix); });
        };
        const bool vcl = reaches(L"vcl.h", L"vcl.");
        const bool fmx = reaches(L"fmx.h", L"fmx.");
        for (const auto& folder : known) {
            const bool beside = KeyOf(folder->path) == KeyOf(file_->path.parent_path());
            if (!folder->system && !beside && std::ranges::none_of(folders, [&folder](const fs::path& other) {
                    return KeyOf(other) == KeyOf(folder->path);
                })) {
                continue;
            }
            for (const HeaderFolder::Entry& entry : std::ranges::equal_range(folder->entries, word, {}, &HeaderFolder::Entry::name)) {
                const fs::path& file = folder->files[entry.file];
                if (!fits(entry.scope) || KeyOf(folder->path / file) == KeyOf(file_->path)) {
                    continue;
                }
                if (!folder->system) {
                    if (snapshot_.FindFile(folder->path / file)) { // the index has its present state
                        continue;
                    }
                    if (std::optional<Header> header = Spell(folder->path / file, folders)) {
                        add(header->system ? 2 : 1, std::move(*header));
                    }
                    continue;
                }
                const std::wstring name = ToLower(file.native());
                const bool ofVcl = name.starts_with(L"vcl"); // also VCLTee
                const bool ofFmx = name.starts_with(L"fmx");
                if ((ofVcl && fmx && !vcl) || (ofFmx && !fmx)) {
                    continue;
                }
                add(ofVcl || ofFmx ? 3 : name.starts_with(L"system.") ? 4 : name.starts_with(L"data.") ? 5 : 6,
                    {ToUtf8(file.native()), true});
            }
        }
        std::ranges::stable_sort(found, {}, &std::pair<int, Header>::first);
        MissingHeaders result;
        for (size_t i = 0; i < std::min(found.size(), kMaxHeaders); ++i) {
            result.headers.push_back(std::move(found[i].second));
        }
        if (found.empty() && entries.empty()) {
            result.unknown = word;
        }
        return result;
    }

    // --- While typing ---

public:
    Completions Complete(size_t position, bool asked) const
    {
        Completions result;
        position = std::min(position, text_.size());
        size_t begin = position;
        size_t end   = position;
        while (begin > 0 && cpp::IsWord(text_[begin - 1])) {
            --begin;
        }
        while (end < text_.size() && cpp::IsWord(text_[end])) {
            ++end;
        }
        result.begin = begin;
        result.end   = end;
        if (begin < end && text_[begin] >= '0' && text_[begin] <= '9') {
            return result;
        }
        if (!IsCode(position) || InDirective(position > 0 ? position - 1 : 0)) {
            return result;
        }
        const std::string_view typed = text_.substr(begin, position - begin);
        const auto next = static_cast<size_t>(std::ranges::lower_bound(tokens_, begin, {}, &cpp::Token::at) - tokens_.begin());
        const std::string_view before = next > 0 ? Text(next - 1) : std::string_view();
        Offer offer{typed, ScopeAround(begin), FunctionAround(begin), {}, {}};
        if (next > 1 && (before == "." || before == "->")) {
            result.member = true;
            const std::optional<Typed> typedOwner = TypeOf(next - 2);
            if (!typedOwner) {
                return result;
            }
            const bool dot = before == ".";
            const bool pointer = dot && tokens_[next - 1].End() == begin && IsPointer(*typedOwner);
            if (const std::optional<Entry> owner = ClassOf(*typedOwner, !dot || pointer)) {
                OfferMembers(offer, *owner, false, 0);
                if (pointer) {
                    result.arrow = tokens_[next - 1].at;
                }
            }
        } else if (before == "::") {
            result.member = true;
            OfferScope(offer, Qualifier(next));
        } else if (asked || (!typed.empty() && !DeclaresName(next))) {
            OfferAll(offer, next);
        }
        Finish(offer, result);
        return result;
    }

    Call CallAt(size_t position) const
    {
        Call call; // also in a string, as the brackets around it still count
        size_t token = static_cast<size_t>(std::ranges::lower_bound(tokens_, position, {}, &cpp::Token::at) - tokens_.begin());
        const size_t end = token;
        size_t commas = 0;
        while (token-- > 0) {
            const std::string_view text = Text(token);
            if (text == ")" || text == "]" || text == "}") {
                const size_t open = MatchBackward(tokens_, token);
                if (open >= token) {
                    return call;
                }
                token = open;
            } else if (text == ">") { // Get<int, char>()
                const size_t open = MatchBackward(tokens_, token);
                if (open > 0 && open < token && IsName(Text(open - 1)) && Text(token + 1) == "(") {
                    token = open;
                }
            } else if (text == ";" || text == "{") {
                return call;
            } else if (text == "[") {
                commas = 0;
            } else if (text == ",") {
                ++commas;
            } else if (text == "(") {
                size_t name = token > 0 ? token - 1 : 0;
                if (Text(name) == ">") {
                    const size_t open = MatchBackward(tokens_, name);
                    name = open > 0 && open < name ? open - 1 : name;
                }
                if (token > 0 && IsName(Text(name))) {
                    AddSignatures(name, call);
                    if (!call.signatures.empty()) {
                        call.open     = tokens_[token].at;
                        call.argument = commas;
                        call.count    = end > token + 1 ? commas + 1 : 0;
                        return call;
                    }
                }
                commas = 0; // "f(a, (b + c", or a function that nobody knows
            }
        }
        return call;
    }

    Meaning MeaningAt(size_t position) const
    {
        Meaning meaning;
        size_t begin = std::min(position, text_.size());
        size_t end   = begin;
        while (begin > 0 && cpp::IsWord(text_[begin - 1])) {
            --begin;
        }
        while (end < text_.size() && cpp::IsWord(text_[end])) {
            ++end;
        }
        meaning.begin = begin;
        meaning.end   = end;
        const std::optional<size_t> token = TokenAt(begin);
        if (!token || !IsName(Text(*token))) {
            return meaning;
        }
        meaning.name = text_.substr(begin, end - begin);
        std::vector<Entry> entries;
        if (const Symbol* symbol = DeclaredHere(begin)) {
            entries.push_back({symbol->name, symbol, file_.get()});
        } else {
            Resolved resolved = Resolve(*token);
            if (resolved.local) {
                meaning.declaration = (resolved.local->type.empty() ? "" : resolved.local->type + " ") + meaning.name;
                return meaning;
            }
            if (resolved.guess || resolved.entries.empty()) {
                return meaning;
            }
            entries = std::move(resolved.entries);
            KeepFitting(entries, CountArguments(*token));
        }
        Entry entry = entries.front();
        if (entry.symbol->definition && (entry.symbol->kind == Kind::Function || entry.symbol->kind == Kind::Variable)) {
            if (const std::vector<Entry> declared = Counterparts(entry, false); !declared.empty()) { // there the comment is
                entry = declared.front();
            }
        }
        for (int depth = 0; IsRedeclared(*entry.symbol) && depth < kMaxDepth; ++depth) {
            const std::optional<Entry> owner = FindType(entry.symbol->scope, {});
            std::vector<Entry> inherited;
            for (const std::string& base : owner ? Bases(*owner) : std::vector<std::string>()) {
                if (const std::optional<Entry> next = ClassOf({base, std::string(owner->symbol->scope)}, false); next && inherited.empty()) {
                    inherited = Members(*next, entry.symbol->name);
                }
            }
            if (inherited.empty()) {
                break;
            }
            entry = inherited.front();
        }
        std::unordered_set<std::string> labels;
        for (const Entry& other : entries) {
            labels.insert(other.symbol->Label());
        }
        meaning.declaration = Declaration(*entry.symbol);
        meaning.overloads   = labels.size() - 1;
        meaning.path        = entry.file->path;
        meaning.at          = entry.symbol->at;
        return meaning;
    }

private:
    struct Offered {
        std::string_view name;
        const Symbol* symbol = nullptr; ///< Without one it is a variable of the function or a keyword.
        const FileSymbols* file = nullptr;
        std::optional<std::string> type; ///< Of a variable of the function.
        int distance = 0;
        size_t rank = 0;
        std::vector<const Symbol*> others; ///< Functions with the same name.
    };

    /// What is collected for Complete().
    struct Offer {
        std::string_view typed;
        std::string scope; ///< Of the place.
        const Symbol* function = nullptr;
        std::vector<Offered> items;
        std::unordered_map<std::string_view, size_t> known; ///< In items.
    };

    /// How likely something is meant.
    enum Distances { kLocal, kOwnMember, kBaseMember, kWord = 8, kOwnUnit, kIncluded, kIndirect, kElsewhere };
    static constexpr size_t kMaxOffered = 1000;
    static constexpr size_t kPartLength = 4; ///< Letters from which on a part of any name in the headers is of use.

    /// Not in a comment, a string or a number.
    bool IsCode(size_t position) const
    {
        bool code = true;
        cpp::ForEachPart(text_, [&](cpp::Part part, std::string_view piece) {
            if (part != cpp::Part::Comment && part != cpp::Part::String) {
                return;
            }
            const auto at  = static_cast<size_t>(piece.data() - text_.data());
            const size_t end = at + piece.size();
            // A line comment goes on at its end, and so does what has no end yet.
            const bool open = part == cpp::Part::Comment ? piece.starts_with("//") || !piece.ends_with("*/")
                                                         : piece.size() < 2 || piece.back() != piece[piece.find_first_of("\"'")];
            code = code && !(position > at && (position < end || (open && position == end)));
        });
        return code;
    }

    /// A property of a base class with another access, "__property Caption;", whose type is only there.
    static bool IsRedeclared(const Symbol& symbol) { return symbol.kind == Kind::Variable && symbol.type.empty(); }

    static void SetDeclared(Offered& item, const Entry& entry)
    {
        if (item.symbol && IsRedeclared(*item.symbol) && entry.symbol->kind == Kind::Variable) {
            item.symbol = entry.symbol;
            item.file   = entry.file;
        }
    }

    static void Add(Offer& offer, const Entry& entry, int distance)
    {
        const std::string_view name = entry.name;
        const std::optional<size_t> rank = Matches(name, offer.typed);
        if (!rank || name.starts_with('~') || name.find(' ') != name.npos ||
            (name.starts_with("operator") && name.size() > 8 && !cpp::IsWord(name[8])) ||
            (*rank == kPart && distance > kOwnUnit && offer.typed.size() < kPartLength)) {
            return;
        }
        const auto [it, added] = offer.known.try_emplace(name, offer.items.size());
        if (added) {
            offer.items.push_back({name, entry.symbol, entry.file, {}, distance, *rank, {}});
        } else if (Offered& item = offer.items[it->second];
                   item.symbol && item.symbol->kind == Kind::Function && entry.symbol->kind == Kind::Function) {
            item.others.push_back(entry.symbol);
        } else {
            SetDeclared(item, entry);
        }
    }

    /// Such as "int TForm1::Width".
    static std::string Declaration(const Symbol& symbol)
    {
        switch (symbol.kind) {
        case Kind::Class:
            return "class " + symbol.Full() + (symbol.bases.empty() ? "" : " : " + std::string(symbol.bases));
        case Kind::Enum:
            return "enum " + symbol.Full();
        case Kind::Type:
            return "typedef " + (symbol.type.empty() ? "" : std::string(symbol.type) + " ") + symbol.Full();
        case Kind::Macro:
            return "#define " + std::string(symbol.name);
        default:
            return (symbol.type.empty() ? "" : std::string(symbol.type) + " ") + symbol.Label();
        }
    }

    /// Those of the class and of its ancestors that the place may use.
    ///
    /// @param all  Also types and the like, as behind "::".
    void OfferMembers(Offer& offer, const Entry& owner, bool all, int distance) const
    {
        const std::vector<Entry> classes = offer.function || !all ? ClassesAround(offer.scope) : std::vector<Entry>();
        const bool anything = all && !offer.function; // where a method is defined
        const std::string whole = owner.symbol->Full();
        // Protected members of a base are only for objects of the own class: not those of a TButton in a TForm1.
        std::vector<Entry> heirs = classes;
        std::erase_if(heirs, [&](const Entry& c) {
            return !all && c.symbol->Full() != whole && !IsDescendant(owner, c.symbol->Full());
        });
        std::unordered_set<const Symbol*> visited;
        const auto visit = [&](const auto& self, const Entry& type, int depth) -> void {
            if (!visited.insert(type.symbol).second || depth > kMaxDepth) {
                return;
            }
            const std::string scope = type.symbol->Full();
            const bool own = std::ranges::any_of(classes, [&](const Entry& c) { return c.symbol->Full() == scope; });
            const bool heir = own || std::ranges::any_of(heirs, [&](const Entry& c) { return IsDescendant(c, scope); });
            for (const Symbol& symbol : type.file->symbols) {
                if (type.symbol->kind == Kind::Enum) {
                    if (symbol.kind == Kind::Enumerator && symbol.at >= type.symbol->begin && symbol.at <= type.symbol->end) {
                        Add(offer, {symbol.name, &symbol, type.file}, distance);
                    }
                    continue;
                }
                if (symbol.scope != scope || symbol.kind == Kind::Macro ||
                    (!own && symbol.name.starts_with('_') && !offer.typed.starts_with('_')) ||
                    (symbol.kind == Kind::Function && symbol.name == type.symbol->name && !anything) ||
                    (!all && symbol.kind != Kind::Function && symbol.kind != Kind::Variable)) {
                    continue;
                }
                if (anything || own || symbol.access == Symbol::Access::Public ||
                    (heir && symbol.access == Symbol::Access::Protected)) {
                    Add(offer, {symbol.name, &symbol, type.file}, distance + std::min(depth, kWord - kBaseMember - 1));
                } else if (const auto known = offer.known.find(symbol.name); known != offer.known.end()) { // it was made public
                    SetDeclared(offer.items[known->second], {symbol.name, &symbol, type.file});
                }
            }
            for (const std::string& base : Bases(type)) {
                if (const std::optional<Entry> next = ClassOf({base, std::string(type.symbol->scope)}, false)) {
                    self(self, *next, depth + 1);
                }
            }
        };
        visit(visit, owner, 0);
    }

    /// Behind "::", of a class or a namespace; without a name before it what is in none.
    void OfferScope(Offer& offer, const std::string& qualifier) const
    {
        if (!qualifier.empty()) {
            if (const std::optional<Entry> owner = ClassOf({qualifier, offer.scope}, false)) {
                OfferMembers(offer, *owner, true, 0);
                return;
            }
        }
        std::unordered_map<std::string_view, bool> fits;
        ForEachMatch(offer.typed, [&](const Entry& entry) {
            const std::string_view scope = entry.symbol->scope;
            if (entry.symbol->kind == Kind::Macro) {
                return;
            }
            const auto [it, added] = fits.try_emplace(scope, false);
            if (added) {
                it->second = qualifier.empty() ? scope.empty() : !scope.empty() && ScopesFit(scope, qualifier);
            }
            if (it->second && (offer.typed.starts_with('_') || !entry.name.starts_with('_'))) {
                if (const int distance = Distance(file_.get(), entry.file); distance < kUnrelated) {
                    Add(offer, entry, Likely(distance));
                }
            }
        });
    }

    static int Likely(int distance)
    {
        return distance <= 0 ? kOwnUnit : distance == 1 ? kIncluded : distance == kSameProject ? kElsewhere : kIndirect;
    }

    /// The symbols of all files whose name matches.
    template <typename Take>
    void ForEachMatch(std::string_view typed, const Take& take) const
    {
        std::string_view last; // the same name is there many times
        bool matches = false;
        for (const Entry& entry : snapshot_.Entries()) {
            if (entry.name != last || typed.empty()) {
                matches = Matches(entry.name, typed).has_value();
                last    = entry.name;
            }
            if (matches && !IsReplaced(entry.file)) {
                take(entry);
            }
        }
        for (const auto& file : unsaved_) {
            for (const Symbol& symbol : file->symbols) {
                if (Matches(symbol.name, typed)) {
                    take(Entry{symbol.name, &symbol, file.get()});
                }
            }
        }
    }

    /// Whether the word that begins there is a new name, as behind a type.
    bool DeclaresName(size_t token) const
    {
        size_t last = token;
        while (last > 0 && (Text(last - 1) == "*" || Text(last - 1) == "&")) {
            --last;
        }
        if (last == 0) {
            return false;
        }
        const std::string_view before = Text(last - 1);
        if (IsTypeWord(before)) {
            constexpr std::array<std::string_view, 11> kNoTypes{"const",    "constexpr", "consteval",  "constinit", "mutable", "static",
                                                                "volatile", "__fastcall", "__cdecl",   "__stdcall", "thread_local"};
            return !In(before, kNoTypes);
        }
        if (before == "class" || before == "struct" || before == "union" || before == "namespace" || before == "enum" ||
            before == "#") {
            return true;
        }
        if (before == ">" && last == token) { // std::vector<int> name, but also a > b
            const size_t open = MatchBackward(tokens_, last - 1);
            return open > 0 && open < last && IsName(Text(open - 1)) && FindType(Text(open - 1), ScopeAt(open)).has_value();
        }
        if (!IsName(before)) {
            return false;
        }
        const bool type = FindType(before, ScopeAt(last - 1)).has_value();
        return last == token ? type || !IsMacro(before) : type && !FindLocal(before, last - 1);
    }

    bool IsMacro(std::string_view name) const { return !OfKind(Lookup(name), {Kind::Macro}).empty(); }

    /// Without an object before it.
    ///
    /// @param token  Where the word begins or, without one, the next one.
    void OfferAll(Offer& offer, size_t token) const
    {
        if (offer.function && token > 0) {
            VisitNames(*offer.function, token - 1, [&](size_t name) {
                const std::string_view text = Text(name);
                if (const std::optional<size_t> rank = Matches(text, offer.typed); rank && !offer.known.contains(text)) {
                    if (std::optional<Local> local = DeclaredAt(name, offer.function)) {
                        offer.known.try_emplace(text, offer.items.size());
                        offer.items.push_back({text, nullptr, nullptr, std::move(local->type), kLocal, *rank, {}});
                    }
                }
                return true;
            });
        }
        int member = kOwnMember;
        for (const Entry& type : ClassesAround(offer.scope)) {
            OfferMembers(offer, type, true, member);
            member = kBaseMember;
        }
        AddKeywords(offer);

        // What is in a namespace needs a "using namespace" in one of the files that are included.
        std::unordered_set<std::string_view> usings;
        const auto use = [&usings](const FileSymbols& file) { usings.insert(file.usings.begin(), file.usings.end()); };
        use(*file_);
        if (const Snapshot::File* file = FileOf(file_.get())) {
            for (const auto& [included, distance] : Reach(*file)) {
                use(*included->symbols);
            }
        }
        std::unordered_map<std::string_view, bool> visible;
        ForEachMatch(offer.typed, [&](const Entry& entry) {
            const Symbol& symbol = *entry.symbol;
            if (entry.name.starts_with('_') && !offer.typed.starts_with('_')) {
                return;
            }
            const auto [it, added] = visible.try_emplace(symbol.scope, true);
            if (added && !symbol.scope.empty()) {
                const std::string_view scope = symbol.scope;
                const bool around = offer.scope == scope || offer.scope.starts_with(std::string(scope) + "::");
                it->second = !IsMember(entry) && (around || std::ranges::any_of(usings, [scope](std::string_view name) {
                    return ScopesFit(scope, name);
                }));
            }
            if (it->second) {
                if (const int distance = Distance(file_.get(), entry.file);
                    distance < kSameProject || (distance == kSameProject && symbol.kind != Kind::Macro)) {
                    Add(offer, entry, Likely(distance));
                }
            }
        });
    }

    static void AddKeywords(Offer& offer)
    {
        constexpr std::array<std::string_view, 87> kWords{
            "alignas",       "alignof",     "auto",         "bool",      "break",      "case",      "catch",        "char",
            "char16_t",      "char32_t",    "class",        "const",     "const_cast", "constexpr", "continue",     "decltype",
            "default",       "delete",      "do",           "double",    "dynamic_cast", "else",    "enum",         "explicit",
            "extern",        "false",       "final",        "float",     "for",        "friend",    "goto",         "if",
            "inline",        "int",         "long",         "mutable",   "namespace",  "new",       "noexcept",     "nullptr",
            "operator",      "override",    "private",      "protected", "public",     "reinterpret_cast", "return", "short",
            "signed",        "sizeof",      "static",       "static_assert", "static_cast", "struct", "switch",     "template",
            "this",          "thread_local", "throw",       "true",      "try",        "typedef",   "typeid",       "typename",
            "union",         "unsigned",    "using",        "virtual",   "void",       "volatile",  "wchar_t",      "while",
            "__cdecl",       "__classid",   "__closure",    "__declspec", "__except",  "__fastcall", "__finally",   "__int64",
            "__int32",       "__int16",     "__int8",       "__property", "__published", "__stdcall", "__try"};
        for (const std::string_view word : kWords) {
            const std::optional<size_t> rank = Matches(word, offer.typed);
            if (rank && *rank < 2 && offer.known.try_emplace(word, offer.items.size()).second) {
                offer.items.push_back({word, nullptr, nullptr, {}, kWord, *rank, {}});
            }
        }
    }

    static void Finish(Offer& offer, Completions& result)
    {
        std::vector<Offered>& items = offer.items;
        const bool alphabet = offer.typed.empty() && result.member; // so one looks for a name
        const auto key = [&](const Offered& item) {
            return std::tuple(item.name != offer.typed, item.rank, alphabet ? 0 : item.distance);
        };
        const size_t count = std::min(items.size(), kMaxOffered);
        std::ranges::partial_sort(items, items.begin() + static_cast<std::ptrdiff_t>(count), [&key](const Offered& a, const Offered& b) {
            const auto left  = key(a);
            const auto right = key(b);
            return left != right ? left < right : IsBefore(a.name, b.name);
        });
        // Matches() finds more for two letters than for one, and Add() for some more.
        result.complete = items.size() == count && (offer.typed.size() >= kPartLength || (result.member && offer.typed.size() != 1));
        result.items.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const Offered& item = items[i];
            Completion& completion = result.items.emplace_back();
            completion.name     = item.name;
            completion.distance = item.distance;
            completion.rank     = item.rank;
            if (item.symbol) {
                std::unordered_set<std::string_view> overloads{item.symbol->parameters};
                for (const Symbol* other : item.others) {
                    completion.overloads += overloads.insert(other->parameters).second ? 1 : 0;
                }
                completion.type        = item.symbol->type;
                completion.kind        = item.symbol->kind;
                completion.declaration = Declaration(*item.symbol);
                completion.path        = item.file->path;
                completion.at          = item.symbol->at;
            } else if (item.type) {
                completion.type        = *item.type;
                completion.kind        = Kind::Variable;
                completion.declaration = (item.type->empty() ? "auto" : *item.type) + " " + completion.name;
            }
        }
    }

    void AddSignatures(size_t name, Call& call) const
    {
        const auto add = [&call](const Entry& entry) {
            const Symbol& symbol = *entry.symbol;
            const bool known = std::ranges::any_of(call.signatures, [&symbol](const Call::Signature& other) {
                return other.declaration == Declaration(symbol);
            });
            if (symbol.kind == Kind::Function && !known && call.signatures.size() < kMaxTargets) {
                call.signatures.push_back({std::string(symbol.name), Declaration(symbol), entry.file->path, symbol.at, symbol.least, symbol.most});
            }
        };
        const auto construct = [&](const std::optional<Entry>& type) {
            if (type && type->symbol->kind == Kind::Class) {
                for (const Symbol& symbol : type->file->symbols) {
                    if (symbol.kind == Kind::Function && symbol.name == type->symbol->name && symbol.scope == type->symbol->Full()) {
                        add({symbol.name, &symbol, type->file});
                    }
                }
            }
        };
        const Resolved resolved = Resolve(name);
        if (resolved.guess) {
            return;
        }
        if (resolved.local) { // String text("..."), or an object that is called
            const Typed typed{resolved.local->type, ScopeAt(name)};
            if (resolved.local->token == name) {
                construct(IsPointer(typed) ? std::nullopt : ClassOf(typed, false));
            } else if (const std::optional<Entry> type = ClassOf(typed, false)) {
                std::ranges::for_each(Members(*type, "operator()"), add);
            }
            return;
        }
        for (const Entry& entry : resolved.entries) {
            if (entry.symbol->kind == Kind::Class || entry.symbol->kind == Kind::Type) {
                construct(ClassOf({std::string(entry.symbol->Full()), {}}, false));
            } else {
                add(entry);
            }
        }
        // The headers of several C++ files can declare the same function, and one can be overloaded in other files.
        const bool free = !resolved.entries.empty() && !resolved.object && !IsMember(resolved.entries.front());
        if (free && resolved.entries.front().symbol->kind == Kind::Function) {
            for (const Entry& entry : OfKind(Lookup(Text(name)), {Kind::Function})) {
                if (entry.symbol->scope == resolved.entries.front().symbol->scope &&
                    Distance(file_.get(), entry.file) < kSameProject) {
                    add(entry);
                }
            }
        }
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

Completions Complete(const Snapshot& snapshot, const Unsaved& unsaved, const fs::path& path, std::string_view text,
                     size_t position, bool asked)
{
    return Finder(snapshot, unsaved, path, text).Complete(position, asked);
}

Call CallAt(const Snapshot& snapshot, const Unsaved& unsaved, const fs::path& path, std::string_view text, size_t position)
{
    return Finder(snapshot, unsaved, path, text).CallAt(position);
}

Meaning MeaningAt(const Snapshot& snapshot, const Unsaved& unsaved, const fs::path& path, std::string_view text, size_t position)
{
    return Finder(snapshot, unsaved, path, text).MeaningAt(position);
}

Found Find(const Snapshot& snapshot, const Unsaved& unsaved, const fs::path& path, std::string_view text, size_t position,
           bool exact)
{
    return Finder(snapshot, unsaved, path, text).At(position, exact);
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

MissingHeaders FindMissingHeaders(const Snapshot& snapshot, const Unsaved& unsaved, const HeaderFolders& known,
                                  const std::vector<fs::path>& folders, const std::vector<fs::path>& system,
                                  const fs::path& path, std::string_view text, size_t position)
{
    return Finder(snapshot, unsaved, path, text).Missing(position, known, folders, system);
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
