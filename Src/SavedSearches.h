#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

/// What the fields and buttons above one of the trees on the left ask for.
struct SearchParameters {
    bool filesystem = true; ///< For the tab "Filesystem"; otherwise for the filter of the projects.
    std::wstring names;     ///< The filter for names.
    std::wstring content;   ///< The text to find in files; only in the filesystem.
    // In the filesystem, see ExplorerScan::Query.
    bool namesMatchCase = false;
    bool namesRegex = false;
    bool flat = false;
    bool matchCase = false;
    bool wholeWord = false;
    bool contentRegex = false;
    std::vector<std::filesystem::path> folders; ///< Empty for those of the open projects.
    // In the projects, see FilterBar.
    bool contents = false;
    bool references = true;

    bool Empty() const { return names.empty() && content.empty(); }
    bool operator==(const SearchParameters&) const = default;
};

/// The parameters in short, such as: "TODO" in *.cpp
std::wstring SearchTitle(const SearchParameters& search);
/// All parameters on several lines.
std::wstring SearchDetails(const SearchParameters& search);

/// A saved search, or a folder of them.
struct SearchEntry {
    std::wstring name;
    bool folder = false;
    SearchParameters search;           ///< Not of a folder.
    std::vector<SearchEntry> children; ///< Of a folder: first the folders, then the searches, each by name.
    unsigned id = NewId();             ///< Tells the entries apart while the program runs; not in the file.

    static unsigned NewId();
};

/// A search that was saved automatically.
struct RecentSearch {
    std::wstring time; ///< Local, such as "2026-12-28 23:34:17".
    SearchParameters search;
    unsigned id = SearchEntry::NewId();
};

/// The content of the tab "Saved Searches". It is in an XML file, in which the folders are nested as in the tab.
class SavedSearches {
public:
    static constexpr size_t kMaxRecent = 100;

    /// Empty if there is no such file. Throws xml::Error if it cannot be read.
    static SavedSearches Read(const std::filesystem::path& file);
    /// Returns the reason if that fails, otherwise an empty string.
    std::wstring Write(const std::filesystem::path& file) const;

    /// Gives the entries that were there before the IDs they had, after the file was read again.
    void KeepIds(const SavedSearches& before);

    /// The folder that holds everything the user has saved. It has no name.
    const SearchEntry& Root() const { return root_; }
    /// The latest first.
    const std::vector<RecentSearch>& Recent() const { return recent_; }

    /// Null if there is none.
    const SearchEntry* Find(unsigned id) const;
    const RecentSearch* FindRecent(unsigned id) const;
    /// The folder with this ID, or the one that holds the entry; otherwise the root.
    const SearchEntry& FolderOf(unsigned id) const;

    /// Puts the entry into the folder, or into the root if that is gone. Returns the ID of the entry.
    unsigned Add(SearchEntry entry, unsigned folder);
    bool Rename(unsigned id, const std::wstring& name);
    bool Replace(unsigned id, const SearchParameters& search);
    /// Removes a saved entry, with all in it, or an automatically saved one.
    bool Remove(unsigned id);
    /// Whether the entry can go into the folder: not if it is there already, nor into itself.
    bool CanMove(unsigned id, unsigned folder) const;
    bool Move(unsigned id, unsigned folder);

    /// Puts the search at the top, unless the user has saved the same one. Returns whether that changes anything.
    bool AddRecent(const SearchParameters& search, const std::wstring& time);
    void ClearRecent() { recent_.clear(); }

private:
    SearchEntry root_{.folder = true};
    std::vector<RecentSearch> recent_;
};

/// The group of an automatically saved search: "Today", "Yesterday", "3 days ago" and so on.
///
/// @param time   See RecentSearch.
/// @param today  Likewise; only the date matters.
std::wstring SearchDay(std::wstring_view time, std::wstring_view today);
