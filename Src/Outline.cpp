#include "Outline.h"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

namespace outline {
namespace {

constexpr size_t kMaxText      = 300; ///< Bytes of a declaration.
constexpr size_t kMinSeparator = 8;   ///< Signs in a line of dashes.

bool IsSpace(char c)
{
    return static_cast<unsigned char>(c) <= ' ';
}

std::string_view Trimmed(std::string_view text)
{
    while (!text.empty() && IsSpace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && IsSpace(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

/// "//-----------" or "/*=========*/"
bool IsSeparator(std::string_view line)
{
    line = Trimmed(line);
    if (line.starts_with("/*")) {
        if (!line.ends_with("*/") || line.size() < 4) {
            return false;
        }
    } else if (!line.starts_with("//")) {
        return false;
    }
    return line.size() >= kMinSeparator + 2 && line.find_first_not_of("-=*#/~_+ ") == line.npos;
}

/// A line of a comment without its signs.
std::string_view CommentText(std::string_view line)
{
    line = Trimmed(line);
    if (line.ends_with("*/")) {
        line.remove_suffix(2);
    }
    const size_t begin = line.find_first_not_of("/*!< \t-=");
    return begin == line.npos ? std::string_view() : line.substr(begin, line.find_last_not_of(" \t-=*") + 1 - begin);
}

/// For what is before it: "int Count; ///< How many".
bool BelongsToPrevious(std::string_view line)
{
    line = Trimmed(line);
    return line.starts_with("///<") || line.starts_with("//!<") || line.starts_with("/**<") || line.starts_with("/*!<");
}

bool IsAccess(std::string_view word)
{
    return word == "public" || word == "private" || word == "protected" || word == "__published" || word == "signals" ||
           word == "__automated";
}

bool LooksLikeMacro(std::string_view name)
{
    return name.size() > 2 && cpp::IsWord(name.front()) && std::ranges::none_of(name, [](char c) { return c >= 'a' && c <= 'z'; });
}

/// A declaration, unlike what only stands between them.
bool IsDeclaration(Kind kind)
{
    return kind != Kind::Access && kind != Kind::Directive && kind != Kind::Comment;
}

/// Something that empty lines set apart from its neighbors.
bool IsBlock(const Item& item)
{
    return item.kind != Kind::Access && item.kind != Kind::Directive;
}

class Reader {
public:
    Reader(std::string_view text, const symbols::FileSymbols& file) : text_(text), file_(file) {}

    Outline Run()
    {
        ReadLines();
        ReadElements();
        MatchBrackets();
        for (const symbols::Symbol& symbol : file_.symbols) {
            if (symbol.kind == symbols::Symbol::Kind::Function && symbol.end > symbol.begin) {
                functions_.push_back(&symbol);
            }
        }
        std::ranges::sort(functions_, {}, &symbols::Symbol::begin);
        Scan(kNone, 0, elements_.size(), 0, lines_.size());
        if (!outline_.complete) {
            for (Item& item : outline_.items) {
                item.movable = false;
            }
        }
        return std::move(outline_);
    }

private:
    enum class Condition : uint8_t { None, If, Never, Else, End };
    struct Line {
        size_t begin = 0;
        size_t end = 0;       ///< With the line end.
        bool code = false;
        bool comment = false;
        bool inside = false;  ///< Begins within a comment or a string.
    };
    /// A token or a directive.
    struct Element {
        std::string_view text;
        size_t at = 0;
        bool directive = false;
        Condition condition = Condition::None;
        size_t match = kNone; ///< The other bracket.
        size_t End() const { return at + text.size(); }
    };
    struct Region {
        size_t at = 0;
        size_t id = 0;
    };

    // --- Lines ---

    void ReadLines()
    {
        Line line;
        for (size_t i = 0; i < text_.size(); ++i) {
            if (text_[i] == '\n' || (text_[i] == '\r' && !(i + 1 < text_.size() && text_[i + 1] == '\n'))) {
                line.end = i + 1;
                lines_.push_back(line);
                line = {.begin = i + 1};
            }
        }
        if (line.begin < text_.size()) {
            line.end = text_.size();
            lines_.push_back(line);
        }
    }

    size_t LineOf(size_t position) const
    {
        const auto next = std::ranges::upper_bound(lines_, position, {}, &Line::begin);
        return next == lines_.begin() ? 0 : static_cast<size_t>(next - lines_.begin()) - 1;
    }
    std::string_view TextOf(size_t line) const { return text_.substr(lines_[line].begin, lines_[line].end - lines_[line].begin); }
    bool IsComment(size_t line) const { return lines_[line].comment && !lines_[line].code; }
    bool IsBlank(size_t line) const { return !lines_[line].comment && !lines_[line].code; }

    // --- Tokens and directives ---

    void ReadElements()
    {
        plain_ = std::string(text_);
        std::vector<Element> directives;
        cpp::ForEachPart(text_, [&](cpp::Part part, std::string_view piece) {
            const size_t at = static_cast<size_t>(piece.data() - text_.data());
            if (part == cpp::Part::Code) {
                size_t line = LineOf(at);
                for (size_t i = at; i < at + piece.size(); ++i) {
                    line += i >= lines_[line].end ? 1 : 0;
                    lines_[line].code = lines_[line].code || !IsSpace(text_[i]);
                }
                return;
            }
            if (part == cpp::Part::Directive && Trimmed(piece).empty()) { // behind a comment
                return;
            }
            const size_t last = LineOf(at + piece.size() - 1);
            for (size_t line = LineOf(at); line <= last; ++line) {
                (part == cpp::Part::Comment ? lines_[line].comment : lines_[line].code) = true;
                lines_[line].inside = lines_[line].inside || lines_[line].begin > at;
            }
            if (part != cpp::Part::String) {
                for (size_t i = at; i < at + piece.size(); ++i) {
                    plain_[i] = IsSpace(plain_[i]) ? plain_[i] : ' ';
                }
            }
            if (part == cpp::Part::Directive && piece.starts_with('#')) {
                directives.push_back({.text = piece, .at = at, .directive = true, .condition = ConditionOf(piece)});
            }
        });
        code_ = symbols::CodeOnly(text_);
        size_t next = 0;
        size_t hidden = 0; // the depth within "#if 0"
        const auto directivesUpTo = [&](size_t at) {
            for (; next < directives.size() && directives[next].at < at; ++next) {
                const Element& directive = directives[next];
                const Condition condition = directive.condition;
                if (hidden > 0) {
                    hidden += condition == Condition::If || condition == Condition::Never ? 1 : condition == Condition::End ? static_cast<size_t>(-1) : 0;
                    if (hidden > 1 || (hidden == 1 && condition != Condition::Else)) {
                        continue;
                    }
                    hidden = 0;
                } else if (condition == Condition::Never) {
                    hidden = 1;
                }
                elements_.push_back(directive);
            }
        };
        for (const cpp::Token& token : cpp::Tokens(code_)) {
            directivesUpTo(token.at);
            if (hidden == 0) {
                elements_.push_back({.text = token.text, .at = token.at});
            }
        }
        directivesUpTo(text_.size());
    }

    static std::string_view WordOf(std::string_view directive)
    {
        const size_t begin = directive.find_first_not_of("# \t");
        if (begin == directive.npos) {
            return {};
        }
        size_t end = begin;
        while (end < directive.size() && cpp::IsWord(directive[end])) {
            ++end;
        }
        return directive.substr(begin, end - begin);
    }

    static Condition ConditionOf(std::string_view directive)
    {
        const std::string_view word = WordOf(directive);
        if (word == "if") {
            const std::string_view rest = Trimmed(directive.substr(directive.find("if") + 2));
            return rest == "0" ? Condition::Never : Condition::If;
        }
        return word.starts_with("if")     ? Condition::If
               : word.starts_with("el")   ? Condition::Else
               : word == "endif"          ? Condition::End
                                          : Condition::None;
    }

    /// Each branch begins with the brackets that were open before the first one, and behind the last one it goes on as
    /// after the first. The parser of the symbols does the same.
    void MatchBrackets()
    {
        struct Branch {
            std::vector<size_t> before;
            std::optional<std::vector<size_t>> first;
            size_t region = 0;
        };
        std::vector<Branch> branches;
        std::vector<size_t> open;
        size_t region = 0;
        size_t count  = 0;
        regions_.push_back({});
        for (size_t i = 0; i < elements_.size(); ++i) {
            Element& element = elements_[i];
            switch (element.condition) {
            case Condition::If:
            case Condition::Never:
                branches.push_back({open, std::nullopt, region});
                region = ++count;
                regions_.push_back({element.End(), region});
                break;
            case Condition::Else:
                if (branches.empty()) {
                    outline_.complete = false;
                    break;
                }
                if (!branches.back().first) {
                    branches.back().first = std::move(open);
                }
                open   = branches.back().before;
                region = ++count;
                regions_.push_back({element.End(), region});
                break;
            case Condition::End:
                if (branches.empty()) {
                    outline_.complete = false;
                    break;
                }
                if (branches.back().first) {
                    open = std::move(*branches.back().first);
                }
                region = branches.back().region;
                branches.pop_back();
                regions_.push_back({element.End(), region});
                break;
            default:
                break;
            }
            if (element.directive || element.text.size() != 1) {
                continue;
            }
            const char c = element.text.front();
            if (c == '(' || c == '[' || c == '{') {
                open.push_back(i);
            } else if (c == ')' || c == ']' || c == '}') {
                const char wanted = c == ')' ? '(' : c == ']' ? '[' : '{';
                if (open.empty() || elements_[open.back()].text.front() != wanted) {
                    outline_.complete = false;
                    continue;
                }
                element.match = open.back();
                if (elements_[open.back()].match == kNone) { // the first of several branches counts
                    elements_[open.back()].match = i;
                }
                open.pop_back();
            }
        }
        outline_.complete = outline_.complete && open.empty() && branches.empty();
    }

    size_t RegionAt(size_t position) const
    {
        return (std::ranges::upper_bound(regions_, position, {}, &Region::at) - 1)->id;
    }

    // --- Items ---

    struct Statement {
        size_t next = 0;    ///< The element behind it.
        size_t open = kNone; ///< Of a namespace or a class.
        size_t body = kNone; ///< The brace where the declaration ends.
        const symbols::Symbol* function = nullptr; ///< With a body.
        bool space = false; ///< A namespace.
        bool ended = false;
    };

    /// @param from, to     The elements.
    /// @param line, last   The lines; the last one not included.
    void Scan(size_t parent, size_t from, size_t to, size_t line, size_t last)
    {
        const bool inClass = parent != kNone && outline_.items[parent].kind == Kind::Class;
        bool published = false;
        for (size_t i = from; i < to;) {
            const Element& element = elements_[i];
            if (!element.directive && element.text == ";") {
                ++i;
                continue;
            }
            Item item;
            item.parent = parent;
            item.at     = element.at;
            size_t next = i + 1;
            const bool before = published;
            Statement statement;
            if (element.directive) {
                item.kind = Kind::Directive;
                item.text = Squeezed(text_.substr(element.at, element.text.size()));
            } else if (const size_t colon = inClass && IsAccess(element.text) ? i + (i + 2 < to && elements_[i + 2].text == ":" ? 2 : 1) : kNone;
                       colon != kNone && colon < to && elements_[colon].text == ":") {
                item.kind = Kind::Access;
                item.text = Squeezed(std::string_view(plain_).substr(element.at, elements_[colon].at - element.at)) + ":";
                published = element.text == "__published";
                next      = colon + 1;
            } else {
                statement = FindEnd(i, to);
                next      = std::max(statement.next, i + 1);
                Describe(item, i, statement);
            }
            item.published = published;

            size_t first  = LineOf(element.at);
            size_t behind = LineOf(elements_[next - 1].End() - 1) + 1;
            if (element.directive) { // which has its line end
                behind = std::max(first + 1, behind);
            }
            while (behind < lines_.size() && lines_[behind].inside && IsComment(behind)) {
                ++behind;
            }
            item.whole = (i == 0 || LineOf(elements_[i - 1].End() - 1) < first) &&
                         (next >= elements_.size() || LineOf(elements_[next].at) >= behind) &&
                         !(behind < lines_.size() && lines_[behind].inside);
            if (IsDeclaration(item.kind) && item.whole) {
                while (behind < last && IsComment(behind) && BelongsToPrevious(TextOf(behind))) {
                    ++behind;
                }
                first = AttachComment(item, first, line);
            }
            item.whole = item.whole && !lines_[first].inside;
            AddComments(parent, line, first, before);
            item.begin   = lines_[first].begin;
            item.end     = lines_[behind - 1].end;
            item.region  = RegionAt(item.begin);
            item.movable = IsDeclaration(item.kind) && item.whole && statement.ended && !AfterMacro(i, next) &&
                           HasWholeConditions(i, next);
            line = std::max(line, behind);
            outline_.items.push_back(std::move(item));
            if (statement.open != kNone) {
                const size_t close = elements_[statement.open].match;
                Scan(outline_.items.size() - 1, statement.open + 1, close, LineOf(elements_[statement.open].at) + 1,
                     LineOf(elements_[close].at));
            }
            i = next;
        }
        AddComments(parent, line, last, published);
    }

    /// Goes up over the comment that belongs to what begins in a line, and over the line of dashes above it.
    ///
    /// @param limit  The first line that can belong to it.
    /// @return The line where it begins then.
    size_t AttachComment(Item& item, size_t first, size_t limit) const
    {
        size_t top = first;
        while (top > limit && IsComment(top - 1) && !(top - 1 > limit && BelongsToPrevious(TextOf(top - 1)))) {
            --top;
        }
        size_t separator = kNone; // the last one
        for (size_t i = top; i < first; ++i) {
            separator = IsDashes(i) ? i : separator;
        }
        if (separator != kNone && separator + 1 == first) { // a box: the one above the text is its beginning
            for (size_t i = separator; i-- > top;) {
                if (IsDashes(i)) {
                    separator = i;
                    break;
                }
            }
        }
        if (separator != kNone) {
            top = separator;
        }
        for (size_t i = top; i < first; ++i) {
            AddCommentText(item.comment, i);
        }
        if (separator == kNone) { // there may be empty lines below it
            size_t above = top;
            while (above > limit && IsBlank(above - 1)) {
                --above;
            }
            if (above > limit && IsComment(above - 1) && IsDashes(above - 1)) {
                separator = above - 1;
                top       = separator;
            }
        }
        item.separated = separator != kNone;
        return top;
    }

    bool IsDashes(size_t line) const { return !lines_[line].inside && IsSeparator(TextOf(line)); }

    void AddCommentText(std::string& comment, size_t line) const
    {
        if (const std::string_view text = CommentText(TextOf(line)); !text.empty() && !IsSeparator(TextOf(line))) {
            comment += (comment.empty() ? "" : "\n") + std::string(text);
        }
    }

    /// Those that belong to nothing.
    void AddComments(size_t parent, size_t from, size_t to, bool published)
    {
        for (size_t line = from; line < to;) {
            if (!IsComment(line)) {
                ++line;
                continue;
            }
            Item item;
            item.kind      = Kind::Comment;
            item.parent    = parent;
            item.published = published;
            item.begin     = lines_[line].begin;
            item.at        = item.begin;
            item.whole     = !lines_[line].inside;
            item.separated = IsDashes(line);
            for (; line < to && IsComment(line); ++line) {
                const bool none = item.comment.empty();
                AddCommentText(item.comment, line);
                if (none && !item.comment.empty()) {
                    item.at = text_.find_first_not_of(" \t", lines_[line].begin);
                }
                item.end = lines_[line].end;
            }
            item.separator   = item.comment.empty();
            item.text        = item.comment.substr(0, item.comment.find('\n'));
            item.declaration = item.text;
            item.region      = RegionAt(item.begin);
            outline_.items.push_back(std::move(item));
        }
    }

    /// Whether an element up to a brace is one of these words, outside of brackets.
    bool Has(size_t from, size_t to, std::string_view word) const
    {
        for (size_t i = from; i < to; ++i) {
            if (elements_[i].text == word) {
                return true;
            }
            if (elements_[i].text == "(" && elements_[i].match != kNone) {
                i = elements_[i].match;
            }
        }
        return false;
    }

    /// Where the declaration ends that begins at an element.
    Statement FindEnd(size_t begin, size_t to) const
    {
        Statement result;
        bool assigned = false;
        size_t k = begin;
        const auto end = [&](size_t next) { // with a needless semicolon
            const bool more = next < to && elements_[next].text == ";" && LineOf(elements_[next].at) == LineOf(elements_[next - 1].at);
            result.next  = next + (more ? 1 : 0);
            result.ended = true;
            return result;
        };
        while (k < to) {
            const Element& element = elements_[k];
            const std::string_view text = element.text;
            if (element.directive) {
                ++k;
            } else if (text == ";") {
                result.next  = k + 1;
                result.ended = true;
                return result;
            } else if (text == "template" && k + 1 < to && elements_[k + 1].text == "<") {
                k = BehindAngles(k + 1, to);
            } else if (text == "}") { // that of something else
                break;
            } else if (text == "{" && element.match != kNone) {
                const size_t close = element.match;
                result.body = result.body == kNone ? k : result.body;
                if (const symbols::Symbol* function = FunctionAround(elements_[begin].at, element.at)) {
                    const size_t last = ElementAt(function->end - 1);
                    if (last == kNone || last >= to) {
                        break;
                    }
                    result.function = function;
                    k = last + 1;
                    while (k + 1 < to && elements_[k].text == "catch" && elements_[k + 1].match != kNone) { // of its body
                        const size_t handler = elements_[k + 1].match + 1;
                        k = handler < to && elements_[handler].text == "{" && elements_[handler].match != kNone
                                ? elements_[handler].match + 1
                                : handler;
                    }
                    return end(k);
                }
                if (!assigned && (Has(begin, k, "namespace") || (elements_[k - 1].text == "\"" && Has(begin, k, "extern")))) {
                    result.open  = k;
                    result.space = true;
                    return end(close + 1);
                }
                if (!assigned && !Has(begin, k, "enum") && !Has(begin, k, ")") &&
                    (Has(begin, k, "class") || Has(begin, k, "struct") || Has(begin, k, "union") || Has(begin, k, "__interface")) &&
                    result.open == kNone) {
                    result.open = k;
                } else if (!assigned && k > begin && EndsHead(elements_[k - 1].text) && Has(begin, k, "(") &&
                           !GoesOn(close + 1, to)) { // the body of something that is not known, such as of a macro
                    return end(close + 1);
                }
                k = close + 1;
            } else if ((text == "(" || text == "[") && element.match != kNone) {
                k = element.match + 1;
            } else {
                assigned = assigned || text == "=";
                ++k;
            }
        }
        result.next = std::min(k, to);
        return result;
    }

    static bool EndsHead(std::string_view text)
    {
        return text == ")" || text == "const" || text == "noexcept" || text == "override" || text == "final";
    }

    bool GoesOn(size_t next, size_t to) const
    {
        constexpr std::array<std::string_view, 6> kGoesOn{",", ";", "(", "{", ".", ")"};
        return next < to && std::ranges::find(kGoesOn, elements_[next].text) != kGoesOn.end();
    }

    size_t BehindAngles(size_t open, size_t to) const
    {
        int depth = 0;
        for (size_t i = open; i < to; ++i) {
            const std::string_view text = elements_[i].text;
            depth += text == "<" ? 1 : text == ">" ? -1 : 0;
            if (depth == 0) {
                return i + 1;
            }
            if (text == ";" || text == "{") {
                break;
            }
            if (text == "(" && elements_[i].match != kNone) {
                i = elements_[i].match;
            }
        }
        return open + 1;
    }

    /// The function that begins in a statement and whose body, or the initializer of a member, is at a brace.
    const symbols::Symbol* FunctionAround(size_t begin, size_t brace) const
    {
        const auto found = std::ranges::lower_bound(functions_, begin, {}, &symbols::Symbol::begin);
        return found != functions_.end() && (*found)->begin < brace && (*found)->end > brace ? *found : nullptr;
    }

    /// The element at a place, or kNone.
    size_t ElementAt(size_t position) const
    {
        const auto found = std::ranges::lower_bound(elements_, position, {}, &Element::at);
        return found != elements_.end() && found->at == position ? static_cast<size_t>(found - elements_.begin()) : kNone;
    }

    /// Whether it begins with a macro in a line of its own, which may or may not belong to it.
    bool AfterMacro(size_t begin, size_t next) const
    {
        if (begin + 1 >= next || !LooksLikeMacro(elements_[begin].text) || elements_[begin + 1].text != "(" ||
            elements_[begin + 1].match == kNone || elements_[begin + 1].match + 1 >= next) {
            return false;
        }
        const size_t close = elements_[begin + 1].match;
        const std::string_view text = elements_[close + 1].text;
        return text != "{" && text != ";" && text != ":" && LineOf(elements_[close].at) < LineOf(elements_[close + 1].at);
    }

    bool HasWholeConditions(size_t begin, size_t next) const
    {
        int depth = 0;
        for (size_t i = begin; i < next; ++i) {
            const Condition condition = elements_[i].condition;
            depth += condition == Condition::If || condition == Condition::Never ? 1 : condition == Condition::End ? -1 : 0;
            if (depth < 0 || (depth == 0 && condition == Condition::Else)) {
                return false;
            }
        }
        return depth == 0;
    }

    // --- What the outline shows ---

    /// In one line, without comments and directives if it comes from plain_.
    static std::string Squeezed(std::string_view text)
    {
        std::string result;
        bool space = false;
        for (const char c : Trimmed(text)) {
            if (IsSpace(c)) {
                space = true;
                continue;
            }
            if (result.size() >= kMaxText && (static_cast<unsigned char>(c) & 0xC0) != 0x80) {
                return result + "...";
            }
            if (space) {
                result += ' ';
                space = false;
            }
            result += c;
        }
        return result;
    }

    std::string Plain(size_t begin, size_t end) const { return Squeezed(std::string_view(plain_).substr(begin, end - begin)); }

    void Describe(Item& item, size_t begin, const Statement& statement) const
    {
        const size_t from = elements_[begin].at;
        size_t last = std::max(statement.next, begin + 1) - 1;
        const size_t to = elements_[last].End();
        while (last > begin && elements_[last].text == ";") {
            --last;
        }
        item.declaration = Plain(from, statement.body == kNone ? elements_[last].End() : elements_[statement.body].at);
        if (statement.space) {
            item.kind = Kind::Namespace;
            item.text = item.declaration;
            return;
        }
        // The symbols that it declares itself
        const size_t open  = statement.open == kNone ? to : elements_[statement.open].at;
        const size_t close = statement.open == kNone ? to : elements_[elements_[statement.open].match].at;
        std::vector<const symbols::Symbol*> own;
        for (auto symbol = std::ranges::lower_bound(file_.symbols, from, {}, &symbols::Symbol::at);
             symbol != file_.symbols.end() && symbol->at < to; ++symbol) {
            if (symbol->kind != symbols::Symbol::Kind::Macro && (symbol->at < open || symbol->at > close)) {
                own.push_back(&*symbol);
            }
        }
        const auto find = [&own](symbols::Symbol::Kind kind) -> const symbols::Symbol* {
            const auto found = std::ranges::find(own, kind, &symbols::Symbol::kind);
            return found == own.end() ? nullptr : *found;
        };
        using Symbol = symbols::Symbol::Kind;
        const symbols::Symbol* symbol = statement.function;
        if (statement.open != kNone) {
            item.kind = Kind::Class;
            symbol    = find(Symbol::Class);
            symbol    = symbol || own.empty() ? symbol : own.front();
        } else if (symbol || (symbol = find(Symbol::Function)) != nullptr) {
            item.kind = Kind::Function;
            DescribeFunction(item, *symbol, to);
            return;
        } else if ((symbol = find(Symbol::Enum)) != nullptr) {
            item.kind = Kind::Enum;
        } else if ((symbol = find(Symbol::Class)) != nullptr) {
            item.kind = Kind::Class;
        } else if ((symbol = find(Symbol::Type)) != nullptr) {
            item.kind = Kind::Type;
        } else if (find(Symbol::Variable)) {
            item.kind = Kind::Variable;
            for (const symbols::Symbol* variable : own) {
                if (variable->kind == Symbol::Variable) {
                    item.text += (item.text.empty() ? "" : ", ") + std::string(variable->name);
                    symbol = symbol ? symbol : variable;
                }
            }
        }
        if (symbol) {
            item.at = symbol->at;
        }
        if (item.text.empty()) {
            item.text = symbol ? std::string(symbol->name) : item.declaration;
        }
    }

    /// The name and the parameters as they are written.
    void DescribeFunction(Item& item, const symbols::Symbol& symbol, size_t to) const
    {
        item.at   = symbol.at;
        item.text = symbol.name;
        const size_t name = ElementAt(symbol.at);
        if (name == kNone) {
            return;
        }
        size_t open = name + 1;
        if (elements_[name].text == "operator" && open + 2 < elements_.size() && elements_[open].text == "(" &&
            elements_[open + 1].text == ")") {
            open += 2;
        }
        while (open < elements_.size() && elements_[open].at < to && elements_[open].text != "(") {
            ++open;
        }
        if (open < elements_.size() && elements_[open].at < to && elements_[open].match != kNone) {
            const size_t close = elements_[open].match;
            const bool constant = close + 1 < elements_.size() && elements_[close + 1].text == "const";
            item.text = Plain(symbol.at, elements_[close + (constant ? 1 : 0)].End());
        }
        size_t first = name; // where its scope begins
        while (first > 1 && elements_[first - 1].text == "::") {
            size_t part = first - 2;
            if (elements_[part].text == ">") {
                int depth = 0;
                for (; part > 0; --part) {
                    depth += elements_[part].text == ">" ? 1 : elements_[part].text == "<" ? -1 : 0;
                    if (depth == 0) {
                        break;
                    }
                }
                part -= part > 0 ? 1 : 0;
            }
            if (elements_[part].directive || !cpp::IsWord(elements_[part].text.front())) {
                break;
            }
            first = part;
        }
        if (first < name) {
            item.owner = Plain(elements_[first].at, elements_[name - 1].at);
        }
    }

    std::string_view text_;
    const symbols::FileSymbols& file_;
    Outline outline_;
    std::string plain_; ///< The text with spaces in place of comments and directives.
    std::string code_;  ///< See symbols::CodeOnly().
    std::vector<Line> lines_;
    std::vector<Element> elements_;
    std::vector<Region> regions_;
    std::vector<const symbols::Symbol*> functions_; ///< Those with a body, by their beginning.
};

/// The items in the same namespace or class, and where one of them is among these.
struct Siblings {
    Siblings(const Outline& outline, size_t item)
    {
        for (size_t i = 0; i < outline.items.size(); ++i) {
            if (outline.items[i].parent == outline.items[item].parent) {
                if (i == item) {
                    place = items.size();
                }
                items.push_back(i);
            }
        }
    }
    std::vector<size_t> items;
    size_t place = 0;
};

/// The siblings of an item before and behind the place where it would go.
struct Slot {
    size_t index = 0; ///< Of the one behind it.
    const Item* before = nullptr;
    const Item* behind = nullptr;
    bool same = false; ///< The item is there already.
};

Slot FindSlot(const Outline& outline, const Siblings& siblings, size_t target, bool after)
{
    const auto found = std::ranges::find(siblings.items, target);
    Slot slot;
    slot.index = static_cast<size_t>(found - siblings.items.begin()) + (after ? 1 : 0);
    const auto same = [&] { return slot.index == siblings.place || slot.index == siblings.place + 1; };
    // The line of dashes at the end of the file stays there.
    while (!same() && slot.index > 0 && outline.items[siblings.items[siblings.place]].separated &&
           outline.items[siblings.items[slot.index - 1]].separator) {
        --slot.index;
    }
    slot.same   = same();
    slot.before = slot.index > 0 ? &outline.items[siblings.items[slot.index - 1]] : nullptr;
    slot.behind = slot.index < siblings.items.size() ? &outline.items[siblings.items[slot.index]] : nullptr;
    return slot;
}

/// The branch of #if at a slot.
size_t RegionOf(const Outline& outline, const Siblings& siblings, const Slot& slot)
{
    if (slot.behind) {
        return slot.behind->region;
    }
    // Behind the last one: after #endif that of its #if
    size_t depth = 0;
    for (size_t i = slot.index; i-- > 0;) {
        const Item& item = outline.items[siblings.items[i]];
        const bool directive = item.kind == Kind::Directive;
        if (directive && item.text.starts_with("#endif")) {
            ++depth;
        } else if (directive && item.text.starts_with("#if")) {
            if (depth == 0) {
                return kNone; // it ends elsewhere
            }
            if (--depth == 0) {
                return item.region;
            }
        } else if (depth == 0) {
            return directive && item.text.starts_with("#el") ? kNone : item.region;
        }
    }
    return 0;
}

/// Whether the directive only divides the text, such as #if or #pragma region.
bool Structures(std::string_view directive)
{
    return directive.starts_with("#if") || directive.starts_with("#el") || directive.starts_with("#endif") ||
           directive.starts_with("#pragma region") || directive.starts_with("#pragma endregion");
}

} // namespace

Outline Read(std::string_view text, const symbols::FileSymbols& file)
{
    return Reader(text, file).Run();
}

bool SameItems(const Outline& a, const Outline& b)
{
    return std::ranges::equal(a.items, b.items, [](const Item& x, const Item& y) {
        return x.kind == y.kind && x.parent == y.parent && x.text == y.text && x.owner == y.owner && x.comment == y.comment &&
               x.separator == y.separator;
    });
}

size_t ItemAt(const Outline& outline, size_t position)
{
    size_t found = kNone;
    for (size_t i = 0; i < outline.items.size() && outline.items[i].begin <= position; ++i) {
        if (position < outline.items[i].end && !outline.items[i].separator) {
            found = i;
        }
    }
    return found;
}

std::wstring Problem(const Outline& outline, size_t item, size_t target, bool after)
{
    const Item& moved = outline.items[item];
    if (!outline.complete) {
        return L"Nothing can be moved, as the brackets or the #if of the file do not match";
    }
    if (!moved.movable) {
        return !IsDeclaration(moved.kind) ? L"Only declarations can be moved"
                                          : L"This cannot be moved, as it does not have its lines for itself";
    }
    if (outline.items[target].parent != moved.parent) {
        return L"It can only be moved within the same namespace or class";
    }
    const Siblings siblings(outline, item);
    const Slot slot = FindSlot(outline, siblings, target, after);
    if (slot.same) {
        return {};
    }
    if ((slot.before && !slot.before->whole) || (slot.behind && !slot.behind->whole)) {
        return L"There is no line for it at this place";
    }
    if (RegionOf(outline, siblings, slot) != moved.region) {
        return L"It cannot be moved into or out of a part with #if";
    }
    if (moved.published && !(slot.before && slot.before->published)) {
        return L"It has to stay in __published, where the form looks for it";
    }
    return {};
}

size_t Neighbor(const Outline& outline, size_t item, bool down)
{
    const Siblings siblings(outline, item);
    for (size_t i = siblings.place; down ? ++i < siblings.items.size() : i-- > 0;) {
        const size_t other = siblings.items[i];
        const Item& next   = outline.items[other];
        if (next.kind == Kind::Directive && !Structures(next.text)) {
            break; // such as the #include at the top, which only the mouse goes past
        }
        if (next.kind != Kind::Comment && Problem(outline, item, other, down).empty() &&
            !FindSlot(outline, siblings, other, down).same) {
            return other;
        }
    }
    return kNone;
}

size_t Change::Moved(size_t position) const
{
    const size_t removed = removedEnd - removedBegin;
    if (position >= blockBegin && position < blockEnd) {
        return insertedAt - (insertedAt >= removedEnd ? removed : 0) + before + position - blockBegin;
    }
    const size_t shifted = position >= removedEnd ? position - removed : std::min(position, removedBegin);
    return shifted + (position >= insertedAt ? inserted : 0);
}

Change Move(const Outline& outline, std::string_view text, size_t item, size_t target, bool after)
{
    const Item& moved = outline.items[item];
    const Siblings siblings(outline, item);
    const Slot slot = FindSlot(outline, siblings, target, after);
    Change change;
    change.at = moved.at;
    if (slot.same) {
        return change;
    }
    // Only empty lines; there may be a lone semicolon between two items.
    const auto between = [text](size_t begin, size_t end) {
        const std::string_view gap = begin < end ? text.substr(begin, end - begin) : std::string_view();
        return Trimmed(gap).empty() ? gap : std::string_view();
    };
    // One of the gaps around it goes with it, the smaller one.
    const Item* previous = siblings.place > 0 ? &outline.items[siblings.items[siblings.place - 1]] : nullptr;
    const Item* next = siblings.place + 1 < siblings.items.size() ? &outline.items[siblings.items[siblings.place + 1]] : nullptr;
    const bool hasPrevious = previous && IsBlock(*previous);
    const bool hasNext     = next && IsBlock(*next);
    const std::string_view above = hasPrevious ? between(previous->end, moved.begin) : std::string_view();
    const std::string_view below = hasNext ? between(moved.end, next->begin) : std::string_view();
    change.blockBegin   = moved.begin;
    change.blockEnd     = moved.end;
    change.removedBegin = moved.begin;
    change.removedEnd   = moved.end;
    if (hasPrevious && (!hasNext || above.size() <= below.size())) {
        change.removedBegin -= above.size();
    } else if (hasNext) {
        change.removedEnd += below.size();
    }
    std::string gap(above.size() > below.size() ? above : below);

    const size_t firstEnd = text.find_first_of("\r\n");
    const std::string lineEnd = firstEnd == text.npos ? "\n" : text.substr(firstEnd).starts_with("\r\n") ? "\r\n" : std::string(1, text[firstEnd]);
    const auto ended = [](std::string_view part) { return part.empty() || part.back() == '\n' || part.back() == '\r'; };
    std::string block(text.substr(moved.begin, moved.end - moved.begin));
    if (!ended(block)) {
        block += lineEnd;
    }
    std::string inserted;
    if (slot.before && IsBlock(*slot.before)) {
        change.insertedAt = slot.before->end;
        if (slot.behind && IsBlock(*slot.behind)) {
            gap = between(slot.before->end, slot.behind->begin);
        }
        if (!ended(text.substr(0, change.insertedAt))) { // at the end of the file, which stays without a line end
            gap.insert(0, lineEnd);
            block.resize(block.size() - lineEnd.size());
        }
        change.before = gap.size();
        inserted      = gap + block;
    } else if (slot.behind && IsBlock(*slot.behind)) {
        change.insertedAt = slot.behind->begin;
        inserted          = block + gap;
    } else {
        change.insertedAt = slot.before ? slot.before->end : slot.behind->begin;
        if (!ended(text.substr(0, change.insertedAt))) {
            change.before = lineEnd.size();
            block.insert(0, lineEnd);
            block.resize(block.size() - lineEnd.size());
        }
        inserted = block;
    }
    change.inserted = inserted.size();
    change.begin    = std::min(change.removedBegin, change.insertedAt);
    change.end      = std::max(change.removedEnd, change.insertedAt);
    if (change.insertedAt <= change.removedBegin) {
        change.text = inserted;
        change.text += text.substr(change.insertedAt, change.removedBegin - change.insertedAt);
    } else {
        change.text = text.substr(change.removedEnd, change.insertedAt - change.removedEnd);
        change.text += inserted;
    }
    change.at = change.Moved(moved.at);
    return change;
}

} // namespace outline
