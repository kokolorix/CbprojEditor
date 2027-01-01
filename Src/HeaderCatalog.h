#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Symbols.h"

namespace symbols {

/// What the headers of a folder declare outside of classes, so that the header for a name can be found although no file
/// includes it yet.
struct HeaderFolder {
    struct Entry {
        std::string_view name;
        std::string_view scope; ///< As in Symbol.
        uint32_t file = 0;      ///< In files.
    };

    HeaderFolder() = default;
    HeaderFolder(const HeaderFolder&) = delete;
    HeaderFolder& operator=(const HeaderFolder&) = delete;

    std::filesystem::path path;
    bool system = false;                      ///< Of C++Builder.
    std::vector<std::filesystem::path> files; ///< Only their names.
    std::vector<Entry> entries;               ///< By name.
    std::unordered_set<std::string> texts;    ///< What the entries refer to. Its elements never move.
};

/// Adds what a header declares; the entries are sorted later. A class that is only announced does not count.
///
/// @param file  In folder.files.
void AddHeader(HeaderFolder& folder, uint32_t file, const FileSymbols& symbols);
void SortEntries(HeaderFolder& folder);

using HeaderFolders = std::vector<std::shared_ptr<const HeaderFolder>>;

/// Reads the headers that are directly in some folders, each folder once, on threads of its own and with a low priority.
class HeaderCatalog {
public:
    struct Folder {
        std::filesystem::path path;
        bool system = false; ///< There only the .hpp files count, which are those of the units.
        bool operator==(const Folder&) const = default;
    };

    HeaderCatalog() = default;
    ~HeaderCatalog() { Stop(); }
    HeaderCatalog(const HeaderCatalog&) = delete;
    HeaderCatalog& operator=(const HeaderCatalog&) = delete;

    /// Returns at once.
    void Update(std::vector<Folder> folders);
    /// Waits for the files that are being read at the moment.
    void Stop();

    /// Those that have been read so far.
    HeaderFolders Get() const;
    bool Busy() const { return busy_; }

private:
    void Work(const std::stop_token& stop);

    mutable std::mutex mutex_;
    std::condition_variable_any wake_;
    std::vector<Folder> folders_; ///< Guarded by the mutex, as the next two.
    bool pending_ = false;
    HeaderFolders read_;
    std::atomic<uint64_t> version_ = 0; ///< Of the folders; reading for older ones ends early.
    std::atomic<bool> busy_ = false;
    std::unordered_map<std::wstring, std::shared_ptr<const HeaderFolder>> known_; ///< By KeyOf(); only for the thread.
    std::jthread thread_;
};

} // namespace symbols
