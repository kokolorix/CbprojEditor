#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <vector>

/// The files that were open in a project or a group, so that they are open again the next time.
///
/// `WorkingFiles.txt` next to the settings has them for the groups that were used last. It is shared by all instances of
/// the program. Each line has fields separated by tabs, in UTF-8. The line of a group is followed by those of its files, in
/// the order of the tabs:
///
///     "group", path
///     "file", "kept" or "preview", "projects" or "filesystem", use, caret, line, project, path
///
/// The use counts from 0 for the file that was shown last. The caret is a position in bytes, the line the first one that
/// was to be seen; both count from 0.
namespace WorkingFiles {

struct File {
    std::filesystem::path path;
    std::filesystem::path project; ///< Where it was opened from; empty if that is no project.
    bool preview = false;
    bool filesystem = false; ///< Opened from that page.
    size_t use = 0;
    size_t caret = 0;
    size_t line = 0;
};

/// Nothing if the group was never saved. Otherwise there may be no files, as all of them were closed.
std::optional<std::vector<File>> Load(const std::filesystem::path& folder, const std::filesystem::path& group);

/// @param folder  Of the settings.
/// @return False if that fails, which is no reason to disturb the user.
bool Save(const std::filesystem::path& folder, const std::filesystem::path& group, const std::vector<File>& files);

} // namespace WorkingFiles
