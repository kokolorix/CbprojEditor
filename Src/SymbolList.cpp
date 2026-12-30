#include "SymbolList.h"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace symbols {
namespace {

using Kind = Symbol::Kind;

std::string Lower(std::string_view text)
{
    std::string result(text);
    for (char& c : result) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
    }
    return result;
}

bool MatchesWildcards(std::string_view text, std::string_view pattern)
{
    size_t at   = 0;
    size_t from = 0;
    size_t star = pattern.npos; // the last one, and what it stands for so far
    size_t end  = 0;
    while (at < text.size()) {
        if (from < pattern.size() && pattern[from] == '*') {
            star = from++;
            end  = at;
        } else if (from < pattern.size() && (pattern[from] == '?' || pattern[from] == text[at])) {
            ++from;
            ++at;
        } else if (star != pattern.npos) {
            from = star + 1;
            at   = ++end;
        } else {
            return false;
        }
    }
    return pattern.find_first_not_of('*', from) == pattern.npos;
}

bool HasInOrder(std::string_view text, std::string_view letters)
{
    size_t found = 0;
    for (const char c : text) {
        found += found < letters.size() && c == letters[found] ? 1 : 0;
    }
    return found == letters.size();
}

/// The same for a declaration and its definition.
std::string KeyOf(const Symbol& symbol)
{
    return std::string(1, static_cast<char>('0' + static_cast<int>(symbol.kind))) + symbol.Label();
}

} // namespace

std::vector<Listed> List(const std::vector<std::shared_ptr<const FileSymbols>>& files)
{
    std::unordered_set<std::string> declared;
    for (const auto& file : files) {
        for (const Symbol& symbol : file->symbols) {
            if (!symbol.definition) {
                declared.insert(KeyOf(symbol));
            }
        }
    }
    std::unordered_set<std::string> defined; // of these
    if (!declared.empty()) {
        for (const auto& file : files) {
            for (const Symbol& symbol : file->symbols) {
                if (symbol.definition) {
                    if (std::string key = KeyOf(symbol); declared.contains(key)) {
                        defined.insert(std::move(key));
                    }
                }
            }
        }
    }
    std::vector<Listed> list;
    for (const auto& file : files) {
        for (const Symbol& symbol : file->symbols) {
            if (symbol.definition || !defined.contains(KeyOf(symbol))) {
                list.push_back({&symbol, file.get()});
            }
        }
    }
    return list;
}

Icon IconOf(const Symbol& symbol)
{
    switch (symbol.kind) {
    case Kind::Class:
        return Icon::SymbolClass;
    case Kind::Enum:
        return Icon::SymbolEnum;
    case Kind::Enumerator:
        return Icon::SymbolEnumerator;
    case Kind::Function:
        return Icon::SymbolFunction;
    case Kind::Type:
        return Icon::SymbolType;
    case Kind::Macro:
        return Icon::SymbolMacro;
    case Kind::Variable:
        break;
    }
    return Icon::SymbolVariable;
}

const wchar_t* KindText(const Symbol& symbol)
{
    switch (symbol.kind) {
    case Kind::Class:
        return L"class";
    case Kind::Enum:
        return L"enum";
    case Kind::Enumerator:
        return L"enumerator";
    case Kind::Function:
        return L"function";
    case Kind::Type:
        return L"type";
    case Kind::Macro:
        return L"macro";
    case Kind::Variable:
        break;
    }
    return L"variable";
}

std::string Declaration(const Symbol& symbol)
{
    const std::string type = symbol.type.empty() ? std::string() : std::string(symbol.type) + " ";
    switch (symbol.kind) {
    case Kind::Class:
        return "class " + symbol.Full() + (symbol.bases.empty() ? "" : " : " + std::string(symbol.bases));
    case Kind::Enum:
        return "enum " + symbol.Full();
    case Kind::Type:
        return "using " + symbol.Full() + (symbol.type.empty() ? "" : " = " + std::string(symbol.type));
    case Kind::Macro:
        return "#define " + std::string(symbol.name);
    case Kind::Function:
    case Kind::Variable:
    case Kind::Enumerator:
        break;
    }
    return type + symbol.Label();
}

Pattern::Pattern(std::string_view text, bool fuzzy) : fuzzy_(fuzzy)
{
    while (!text.empty()) {
        const size_t end = std::min(text.find(';'), text.size());
        std::string_view part = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        const size_t first = part.find_first_not_of(' ');
        if (first == part.npos) {
            continue;
        }
        part = part.substr(first, part.find_last_not_of(' ') - first + 1);
        std::string name;
        for (size_t i = 0; i < part.size(); ++i) {
            const bool arrow = part.substr(i).starts_with("->");
            if (i > 0 && (part[i] == '.' || arrow)) { // as one writes it for an object
                name += "::";
                i += arrow ? 1 : 0;
            } else {
                name += part[i];
            }
        }
        const bool wildcards = name.find_first_of("*?") != name.npos && !name.starts_with("operator");
        parts_.push_back({Lower(name), wildcards});
    }
}

Pattern::Rank Pattern::Match(const Symbol& symbol) const
{
    const std::string full = Lower(symbol.Full());
    const std::string_view name = std::string_view(full).substr(full.size() - symbol.name.size());
    Rank best = Rank::None;
    for (const auto& [text, wildcards] : parts_) {
        Rank rank = Rank::None;
        if (wildcards) {
            rank = MatchesWildcards(name, text) ? Rank::Name : MatchesWildcards(full, text) ? Rank::Scope : Rank::None;
        } else if (const size_t at = name.find(text); at != name.npos) {
            rank = at > 0 ? Rank::Name : name.size() == text.size() ? Rank::Exact : Rank::Beginning;
        } else if (full.find(text) != full.npos) {
            rank = Rank::Scope;
        } else if (fuzzy_ && HasInOrder(full, text)) {
            rank = Rank::Fuzzy;
        }
        best = std::min(best, rank);
    }
    return best;
}

const Symbol* SymbolAt(const FileSymbols& file, size_t position, size_t line)
{
    const Symbol* around = nullptr;
    const Symbol* here   = nullptr;
    for (const Symbol& symbol : file.symbols) { // in the order of the text
        if (symbol.end > 0) {
            if (symbol.begin <= position && position <= symbol.end && (!around || symbol.begin >= around->begin)) {
                around = &symbol;
            }
        } else if (symbol.position.line == line && (!here || symbol.at <= position)) {
            here = &symbol;
        }
        if (symbol.position.line > line && symbol.at > position && (symbol.end == 0 || symbol.begin > position)) {
            break;
        }
    }
    // Not a macro in the line of a function or the like, but what is declared in a class
    return here && (!around || here->at >= around->begin) ? here : around;
}

} // namespace symbols
