#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Icons.h"
#include "Symbols.h"

/// Lists of symbols to choose from: in the bar above a file and in the dialog for all files.
namespace symbols {

/// Both belong to the file.
struct Listed {
    const Symbol* symbol = nullptr;
    const FileSymbols* file = nullptr;
};

/// The symbols of the files in their order, without the declarations of what is defined in one of these files.
std::vector<Listed> List(const std::vector<std::shared_ptr<const FileSymbols>>& files);

/// How a symbol looks in a list.
Icon IconOf(Symbol::Kind kind);
inline Icon IconOf(const Symbol& symbol)
{
    return IconOf(symbol.kind);
}
/// Such as "class" or "function".
const wchar_t* KindText(const Symbol& symbol);
/// About as it is written in the file: "void TForm1::Button1Click(TObject*)", "class TForm1 : TForm".
std::string Declaration(const Symbol& symbol);

/// What the user looks for: a part of the name, also with its scope as in "TForm1::But" or "TForm1.But". A pattern with
/// "*" or "?" has to match all of the name or of the name with its scope, and ";" separates several patterns. The case of
/// the letters from A to Z is ignored.
class Pattern {
public:
    Pattern() = default;
    /// @param text   In UTF-8.
    /// @param fuzzy  The letters may have others between them.
    explicit Pattern(std::string_view text, bool fuzzy = false);

    bool Empty() const { return parts_.empty(); }

    /// The best one first.
    enum class Rank { Exact, Beginning, Name, Scope, Fuzzy, None };
    Rank Match(const Symbol& symbol) const;

private:
    struct Part {
        std::string text; ///< In lower case.
        bool wildcards = false;
    };
    std::vector<Part> parts_;
    bool fuzzy_ = false;
};

/// The one that a place in the file belongs to: what is declared in this line, otherwise the innermost function, class or
/// enumeration around it. nullptr if there is none.
///
/// @param position  In bytes.
/// @param line      From 0.
const Symbol* SymbolAt(const FileSymbols& file, size_t position, size_t line);

} // namespace symbols
