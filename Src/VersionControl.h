#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

/// What a version control system tells about files. Subversion.h fills it in; nothing here depends on that one.
namespace vc {

/// In the order in which one of them prevails for a folder, see Combine().
enum class State : uint8_t {
    None,        ///< In no working copy, or ignored there.
    Normal,      ///< As in the repository.
    Unversioned, ///< Not added yet.
    Added,
    Modified,
    Replaced,
    Deleted,
    Missing, ///< Versioned, but not on the disk.
    Conflicted,
};

inline bool IsChanged(State state) { return state >= State::Added; }
/// Of everything that a node contains: a conflict comes first, then any other change. Not versioned is only a node without
/// anything that is.
State Combine(State a, State b);
/// Such as "modified"; empty for None.
const wchar_t* Text(State state);

struct Change {
    std::wstring path; ///< From the root of the working copy; empty for the root itself.
    State state = State::Modified;
    bool folder     = false;
    bool properties = false; ///< Those of Subversion are changed, but not the content.

    bool operator==(const Change&) const = default;
};

struct WorkingCopy {
    std::filesystem::path root;
    std::wstring error;          ///< Why its state cannot be read; empty if it can.
    std::vector<Change> changes; ///< By path. Of a folder that is added, deleted or not versioned as a whole only that one.

    bool operator==(const WorkingCopy&) const = default;
};

/// The state of the files at one moment.
struct Snapshot {
    std::vector<WorkingCopy> copies;
    std::unordered_map<std::wstring, State> files; ///< Those that were asked for, by their paths in lower case.
                                                  ///< One that is ignored has None.

    static std::wstring KeyOf(const std::filesystem::path& path);
    /// None if the file was not asked for, with exactly this path but for the case.
    State Of(const std::wstring& path) const;
    /// Likewise for any path: what is not among the changes counts as unchanged within a working copy.
    State Guess(const std::filesystem::path& path) const;
    /// The working copy that contains the path, or nullptr.
    const WorkingCopy* CopyOf(const std::filesystem::path& path) const;

    bool operator==(const Snapshot&) const = default;
};

} // namespace vc
