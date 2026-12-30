#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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
};

/// A file with changes that the index does not know.
using Unsaved = std::vector<std::shared_ptr<const FileSymbols>>;

/// Where to go from a place in a C++ file: from the use of a name to its definition, from there to the declaration and
/// back again.
///
/// @param text      Of the file, in UTF-8.
/// @param position  In the word or at its end.
/// @param unsaved   Other files than this one.
Found Find(const Snapshot& snapshot, const Unsaved& unsaved, const std::filesystem::path& path, std::string_view text,
           size_t position);

/// Where a target is in a text that may be newer than the index: the symbol with the same name and the same parameters that is
/// the nearest one. Without one it stays where it was.
TextPosition PlaceIn(const FileSymbols& present, const Target& target);

/// The source for a header or a form, the header for a source, whatever the case of the names is. Beside the file, among
/// the files of the projects or among its includes.
std::optional<std::filesystem::path> OtherFile(const Snapshot& snapshot, const std::filesystem::path& path);

/// Whether the extension is that of a source or a header.
bool IsCppFile(const std::filesystem::path& path);

} // namespace symbols
