#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "CppText.h"
#include "TextFile.h"

/// What a C++ file declares, found out without a compiler. Nothing has to be complete or correct: macros are not
/// replaced, all branches of #if count, and what is not understood is skipped.
namespace symbols {

struct Symbol {
    enum class Kind : uint8_t { Class, Enum, Enumerator, Function, Variable, Type, Macro };
    enum class Access : uint8_t { Public, Protected, Private }; ///< Public is also __published, and what is in no class.

    std::string_view name;       ///< Without its scope; "~TForm1" for a destructor, "operator==" for an operator.
    std::string_view scope;      ///< "Vcl::Forms::TForm", as far as the file tells; empty if there is none.
    std::string_view type;       ///< Of a variable, a property or an alias, and what a function returns.
    std::string_view parameters; ///< The types only, such as "TObject*,int", with " const" for such a method.
    std::string_view bases;      ///< Of a class, separated by commas.
    size_t at = 0;               ///< Of the name, in the text in UTF-8.
    size_t begin = 0;            ///< Of the whole declaration; with the end only for what has a body.
    size_t end = 0;
    TextPosition position;       ///< Of the name.
    uint16_t least = 0;          ///< How many arguments a function needs and takes; the most is 1 for a property with an index.
    uint16_t most = 0;
    Kind kind = Kind::Variable;
    Access access = Access::Public;
    bool definition = false;     ///< Otherwise there may be one somewhere else.

    /// The name with its scope.
    std::string Full() const;
    /// Likewise with the types of the parameters, such as "TForm1::Button1Click(TObject*)".
    std::string Label() const;
};

struct Include {
    std::string_view name; ///< As written, such as "boost\foreach.hpp".
    size_t at = 0;         ///< Of the name in the text.
    /// The macro without which the headers of C++Builder leave it out, such as "INC_VCLDB_HEADERS" in basepch0.h; empty if
    /// there is none.
    std::string_view needs;
};

/// The symbols of a file. The texts in them belong to it, not to the text it was read from.
struct FileSymbols {
    FileSymbols() = default;
    FileSymbols(const FileSymbols&) = delete;
    FileSymbols& operator=(const FileSymbols&) = delete;

    std::filesystem::path path;
    std::vector<Symbol> symbols; ///< In the order of the text.
    std::vector<Include> includes;
    std::vector<std::string_view> usings; ///< The namespaces of "using namespace" for the whole file.

    std::string_view Keep(std::string_view text) { return text.empty() ? std::string_view() : *texts_.emplace(text).first; }

private:
    std::unordered_set<std::string> texts_; ///< Its elements never move.
};

/// @param text  In UTF-8.
std::shared_ptr<FileSymbols> Parse(const std::filesystem::path& path, std::string_view text);

/// The text without comments and directives; of a string only the first quotation mark stays. All places stay the same.
std::string CodeOnly(std::string_view text);

using Tokens = std::vector<cpp::Token>;

/// Whether the token is a word that is neither a number nor a keyword.
bool IsName(std::string_view token);
/// Whether it is a keyword that can stand in a type, such as "int" or "const".
bool IsTypeWord(std::string_view token);
/// The token that belongs to a bracket, or the number of tokens if there is none. "<" and ">" count as brackets only if
/// that is where it begins.
size_t MatchForward(const Tokens& tokens, size_t open);
/// Likewise; the number of tokens if there is none.
size_t MatchBackward(const Tokens& tokens, size_t close);

struct Variable {
    size_t name = 0; ///< The token.
    std::string type;
};
/// The variables that a declaration such as "TEdit *Edit1, *Edit2 = nullptr" declares; empty if it is something else.
std::vector<Variable> ParseVariables(const Tokens& tokens, size_t begin, size_t end);

} // namespace symbols
