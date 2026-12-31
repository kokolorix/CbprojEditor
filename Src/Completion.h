#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "SymbolSearch.h"

/// What the editor offers while C++ is typed. Complete(), CallAt() and MeaningAt() are in SymbolSearch.cpp, as they need to
/// know the types of expressions.
namespace symbols {

struct Completion {
    std::string name;        ///< What is inserted.
    std::string type;        ///< Of a variable, or what a function returns.
    std::string declaration; ///< Such as "int TForm1::Width"; empty for a keyword.
    std::optional<Symbol::Kind> kind; ///< Nothing for a keyword.
    size_t overloads = 0;    ///< How many others have the same name.
    std::filesystem::path path; ///< Where it is declared, for DescriptionAt(); empty if there is nothing to read.
    size_t at = 0;
    int distance = 0;        ///< The smaller, the more likely it is meant.
    size_t rank = 0;         ///< How well it matches what is typed, see Matches().
};

/// What can be meant at a place in the text.
struct Completions {
    size_t begin = 0; ///< The word that it replaces.
    size_t end = 0;
    std::vector<Completion> items; ///< The best ones first.
    bool complete = true; ///< Otherwise there are more, and it has to be asked again after the next letter.
    bool member = false;  ///< Behind ".", "->" or "::".
    std::optional<size_t> arrow; ///< The place of a "." behind a pointer, which has to be "->".
};

/// How well a name matches the letters that were typed: 0 for the beginning, then likewise without regard to the case, the
/// beginnings of its words as "BC" in "ButtonClick", and a part of it. Nothing if it does not match.
std::optional<size_t> Matches(std::string_view name, std::string_view typed);

/// What Matches() returns for a part that is not the beginning of a word.
constexpr size_t kPart = 4;

/// By the alphabet, whatever the case is.
bool IsBefore(std::string_view a, std::string_view b);
/// The best ones first.
void Sort(std::vector<Completion>& items, std::string_view typed);

/// What may be typed at a place: behind an object its members, otherwise the variables, the members of the class, and what
/// the headers declare. Nothing in a comment, a string or a directive.
///
/// @param asked  The user has asked for it. Otherwise nothing is offered where a new name is declared.
Completions Complete(const Snapshot& snapshot, const Unsaved& unsaved, const std::filesystem::path& path,
                     std::string_view text, size_t position, bool asked);

/// The functions that the brackets around a place belong to.
struct Call {
    struct Signature {
        std::string name;
        std::string declaration; ///< If its text cannot be read.
        std::filesystem::path path;
        size_t at = 0;
        size_t least = 0; ///< Arguments.
        size_t most = 0;
    };
    size_t open = 0;     ///< The bracket.
    size_t argument = 0; ///< The one at the place, from 0.
    size_t count = 0;    ///< How many there are so far.
    std::vector<Signature> signatures; ///< In the order of the header. Empty if there is no such function.
};
Call CallAt(const Snapshot& snapshot, const Unsaved& unsaved, const std::filesystem::path& path, std::string_view text,
            size_t position);

/// What the word at a place stands for.
struct Meaning {
    size_t begin = 0; ///< The word.
    size_t end = 0;
    std::string name;
    std::string declaration; ///< Empty if nobody knows it for sure.
    size_t overloads = 0;    ///< How many others it may be.
    std::filesystem::path path; ///< See Completion.
    size_t at = 0;
};
Meaning MeaningAt(const Snapshot& snapshot, const Unsaved& unsaved, const std::filesystem::path& path, std::string_view text,
                  size_t position);

/// A declaration as it is written in the file, in one line, with the comment for it.
struct Description {
    std::string declaration; ///< "void __fastcall Show(int Left, int Top = 0)"; empty if it is not there any more.
    std::string comment;     ///< Without its marks; also that behind it in the same line.
    std::vector<std::pair<size_t, size_t>> parameters; ///< Where they begin and end in the declaration.
};
/// @param text  Of the file.
/// @param at    Of the name.
Description DescriptionAt(std::string_view text, size_t at, std::string_view name);

} // namespace symbols
