#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ReferenceSearch.h"
#include "SymbolSearch.h"

/// Changes to code that go through several files. Nothing here writes; the window takes the new texts. What cannot be done
/// is told by throwing a std::wstring.
namespace refactoring {

/// The texts are in UTF-8, with the line ends of the file.
struct FileChange {
    std::filesystem::path path;
    std::string before;
    std::string after;
};

/// The present text of a file, also if it is not saved yet; nothing if it cannot be read.
using ReadText = std::function<std::optional<std::string>(const std::filesystem::path&)>;

/// Where the lines of a text are.
class Lines {
public:
    explicit Lines(std::string_view text);

    size_t Count() const { return begins_.size(); }
    /// The line with this place, from 0.
    size_t Of(size_t at) const;
    size_t Begin(size_t line) const { return begins_[line]; }
    /// Without its line end.
    std::string_view Text(size_t line) const;
    /// The place after its line end.
    size_t Next(size_t line) const { return line + 1 < begins_.size() ? begins_[line + 1] : text_.size(); }

private:
    std::string_view text_;
    std::vector<size_t> begins_;
};

/// That of the first line, or CR LF if there is only one line.
std::string LineEndOf(std::string_view text);
/// The text with other line ends, whichever it has.
std::string WithLineEnds(std::string_view text, std::string_view lineEnd);

/// The innermost function whose body or head is around the place, or nullptr.
const symbols::Symbol* FunctionAt(const symbols::FileSymbols& file, size_t position);

/// Adds the same method of the base classes and of the classes derived from them, if it is virtual. A new name or other
/// parameters concern them all.
void AddOverrides(const symbols::Snapshot& snapshot, const symbols::Unsaved& unsaved, symbols::Subject& subject,
                  const ReadText& read);

/// The first file of the subject below one of the folders, such as a header of C++Builder, which nobody should change.
std::optional<std::filesystem::path> FileBelow(const symbols::Subject& subject,
                                               const std::vector<std::filesystem::path>& folders);

/// What stands in the way of a new name, although it may be meant that way; empty if there is nothing.
std::wstring RenameWarning(const symbols::Snapshot& snapshot, const symbols::Subject& subject, const std::string& name,
                           const ReadText& read);
/// Puts the new name in all these places.
std::vector<FileChange> Rename(const symbols::Subject& subject, const std::string& name,
                               const std::vector<ReferenceSearch::File>& files, const ReadText& read);

/// A line of the preview of changes.
struct PreviewLine {
    enum class Kind { File, Gap, Same, Added, Removed };
    Kind kind = Kind::Same;
    std::string text; ///< Without a line end.
};
/// The lines that differ, with a few around them.
std::vector<PreviewLine> Preview(const std::vector<FileChange>& changes);

} // namespace refactoring
