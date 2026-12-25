#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

#include "Places.h"

/// A place where the user was.
struct Visited {
    Place place;
    int64_t time = 0; ///< The last time, in seconds since 1970.
};

/// Where the user was: the way back and forward in the open project or group, and the list of all places,
/// which outlasts the program and is shared by its instances.
///
/// Up to a few lines away it is still the same place, which then moves along. In the designer the whole form
/// is one place.
///
/// Two files next to the settings hold the list and, for each project or group, the last place in it. Each
/// line is a visit, the latest first, with these fields, separated by tabs, in UTF-8:
///
///     time, "design", "text" or "-", "projects" or "filesystem", line, column, group, project, file
///
/// Lines and columns count from 1.
class NavigationHistory {
public:
    static constexpr int kMinLength     = 10;
    static constexpr int kMaxLength     = 10000;
    static constexpr int kDefaultLength = 200;

    /// @param folder  Of the two files.
    explicit NavigationHistory(std::filesystem::path folder) : folder_(std::move(folder)) {}

    /// How many places the list keeps; more get lost when it is saved the next time.
    void SetLength(int length) { length_ = static_cast<size_t>(length); }

    /// Another project or group is open, or none. The way back leads through the places in the list that
    /// belong to it.
    void Open(const std::filesystem::path& group);
    /// The user is there now. Returns whether that is another place than before; the way forward is gone then.
    bool Visit(const Place& place);

    /// The next place on the way; nullptr if there is none.
    const Place* Next(bool back) const;
    /// The user has gone there.
    ///
    /// @param place  Where that is by now, such as in a file that has become shorter.
    void Go(bool back, const Place& place);
    /// It is not there any more.
    void Skip(bool back);

    /// All places, the latest first.
    std::vector<Visited> List() const;
    /// Takes places out of the list. The way back stays.
    void Remove(const std::vector<Visited>& visits);
    void Clear();
    /// Where the user was last in a project or a group.
    std::optional<Place> Last(const std::filesystem::path& group) const;

    /// Writes what is new. What other instances have written in the meantime stays.
    void Save();

private:
    void Arrive(const Place& place);
    std::filesystem::path ListFile() const { return folder_ / L"History.txt"; }
    std::filesystem::path LastFile() const { return folder_ / L"LastPlaces.txt"; }

    std::filesystem::path folder_;
    size_t length_ = kDefaultLength;
    std::vector<Place> trail_; ///< From the first place to the last one.
    size_t at_ = 0;            ///< Where the user is in it.
    std::vector<Visited> unsaved_; ///< Not in the files yet, the latest first.
};
