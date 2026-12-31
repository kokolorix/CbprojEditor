#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

/// What a version control system tells about files. Subversion.h fills it in; nothing here depends on that one.
namespace vc {

/// In the order in which one of them prevails for a folder, see Combine().
enum class State : uint8_t {
    None,        ///< In no working copy, or a file that is ignored there.
    Ignored,     ///< Only among the changes, not as the state of a file.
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

/// A file as it is in the repository, to compare it with a text.
struct Original {
    std::string text; ///< UTF-8, in the form that normalize() gives.
    std::function<std::string(std::string_view)> normalize; ///< Leaves out what does not count, such as the line ends.
};

/// The state of the files at one moment.
struct Snapshot {
    std::vector<WorkingCopy> copies;
    std::unordered_map<std::wstring, State> files; ///< Those that were asked for, by their paths in lower case.
                                                  ///< One that is ignored has None.

    static std::wstring KeyOf(const std::filesystem::path& path);
    /// Leaves only what is in the folder. If that is within a working copy, it takes its place as the root.
    void Restrict(const std::filesystem::path& folder);

    /// None if the file was not asked for, with exactly this path but for the case.
    State Of(const std::wstring& path) const;
    /// Likewise for any path: what is not among the changes counts as unchanged within a working copy.
    State Guess(const std::filesystem::path& path) const;
    /// The working copy that contains the path, or nullptr.
    const WorkingCopy* CopyOf(const std::filesystem::path& path) const;

    bool operator==(const Snapshot&) const = default;
};

} // namespace vc
