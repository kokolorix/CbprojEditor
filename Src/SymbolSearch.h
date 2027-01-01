#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "HeaderCatalog.h"
#include "SymbolIndex.h"

namespace symbols {

struct Target {
    std::filesystem::path path;
    TextPosition position;
    std::string label;       ///< Such as "TForm1::Button1Click(TObject*)", in UTF-8.
    bool definition = false;
};

struct Found {
    std::string word;            ///< What was looked for, in UTF-8; empty if there is nothing to look for.
    std::string include;         ///< In place of a word, as written.
    std::vector<Target> targets; ///< The best ones; more than one if it is not clear which is meant.
    bool here = false;           ///< The place declares the word itself, and there is no other one.
    bool definition = false;     ///< Likewise, whether it is the definition.
    size_t begin = 0;            ///< Of an operator in the text, with "operator" where it is declared.
    size_t end = 0;              ///< 0 if it is something else.
};

/// A file with changes that the index does not know.
using Unsaved = std::vector<std::shared_ptr<const FileSymbols>>;

/// Where to go from a place in a C++ file: from the use of a name to its definition, from there to the declaration and
/// back again.
///
/// The use of an operator, such as "==" or the "(" behind an object, leads to its function if the operands have one.
///
/// @param text      Of the file, in UTF-8.
/// @param position  In the word or at its end.
/// @param exact     Only what begins at the position or is around it, not a word that ends there.
/// @param unsaved   Other files than this one.
Found Find(const Snapshot& snapshot, const Unsaved& unsaved, const std::filesystem::path& path, std::string_view text,
           size_t position, bool exact = false);

/// Where a target is in a text that may be newer than the index: the symbol with the same name and the same parameters that is
/// the nearest one. Without one it stays where it was.
TextPosition PlaceIn(const FileSymbols& present, const Target& target);

struct Reference {
    enum class Kind {
        Use,
        Declaration,
        Definition,
        Form, ///< In the file of a form.
        Text, ///< In a comment or a string, which may mean anything.
    };
    Kind kind = Kind::Use;
    bool certain = true; ///< Otherwise the type of the object before it, or the name itself, is not known.
    size_t at = 0;       ///< In the text, in bytes.
    TextPosition position;
    std::wstring line;   ///< Its text, without the spaces around it.
    size_t start = 0;    ///< Of the name in it.
};

/// A symbol whose uses are to be found.
struct Subject {
    std::string word;  ///< As it is used, in UTF-8; empty if there is nothing to look for.
    std::string label; ///< With its scope and parameters.
    Symbol::Kind kind = Symbol::Kind::Variable;
    std::unordered_set<std::string> keys; ///< Its declarations and definitions; none if nobody knows it.
    std::vector<std::filesystem::path> files; ///< Where these are.
    std::optional<size_t> local; ///< Where a variable of a function is declared, in the only one of the files.
    bool member = false;         ///< Of a class.
    std::filesystem::path from;  ///< Where the user has asked for it, see Again().
    Reference origin;
};

/// What the place in a C++ file is about, see Find(). For a constructor or a destructor that is the class.
Subject SubjectAt(const Snapshot& snapshot, const Unsaved& unsaved, const std::filesystem::path& path,
                  std::string_view text, size_t position);
/// Likewise for a symbol of the file with this text.
Subject SubjectOf(const Snapshot& snapshot, const Unsaved& unsaved, const Target& target, std::string_view text);

/// The subject as the index knows it now, or as it is after changes to the files.
///
/// @param text  Of the file that it is from.
Subject Again(const Snapshot& snapshot, const Unsaved& unsaved, const Subject& subject, std::string_view text);

/// Where the text of a C++ file or of a form names the subject, in the order of the text. Something else with the same name
/// is left out. Any thread can call this.
std::vector<Reference> ReferencesIn(const Snapshot& snapshot, const Unsaved& unsaved, const Subject& subject,
                                    const std::filesystem::path& path, std::string_view text);

/// Where a reference is in a text that may be newer: in the nearest line with the same text. Without one it stays where it was.
TextPosition PlaceIn(std::string_view text, const Subject& subject, const Reference& reference);

/// The source for a header or a form, the header for a source, whatever the case of the names is. Beside the file, among
/// the files of the projects or among its includes.
std::optional<std::filesystem::path> OtherFile(const Snapshot& snapshot, const std::filesystem::path& path);

/// A header that could be included.
struct Header {
    std::string name;    ///< As it has to be written, in UTF-8.
    bool system = false; ///< In angle brackets.
};

struct MissingHeaders {
    std::vector<Header> headers; ///< The best ones first; empty if nothing is missing or nobody knows the name.
    std::string unknown;         ///< The name if no file that is read has it, and no header is known for it.
};

/// The headers that declare the name at a place in a C++ file, if the file does not include any of them, not even through
/// others.
///
/// @param known    Further headers, that maybe nobody includes yet.
/// @param folders  Where the compiler of the file looks for them, besides those of C++Builder.
/// @param system   Those of C++Builder.
MissingHeaders FindMissingHeaders(const Snapshot& snapshot, const Unsaved& unsaved, const HeaderFolders& known,
                                  const std::vector<std::filesystem::path>& folders,
                                  const std::vector<std::filesystem::path>& system, const std::filesystem::path& path,
                                  std::string_view text, size_t position);

/// Whether the extension is that of a source or a header.
bool IsCppFile(const std::filesystem::path& path);
/// Whether it is a .dfm or .fmx file.
bool IsFormFile(const std::filesystem::path& path);

} // namespace symbols
