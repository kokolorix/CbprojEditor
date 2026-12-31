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
#include <utility>
#include <vector>

#include "Symbols.h"

namespace symbols {

/// What the index is about: the C++ files of the projects, and where these find their headers.
struct Sources {
    struct Project {
        std::vector<std::filesystem::path> files;
        std::vector<std::filesystem::path> includeFolders;

        bool operator==(const Project&) const = default;
    };
    std::vector<Project> projects;
    std::vector<std::filesystem::path> systemFolders; ///< For the headers of C++Builder.

    bool operator==(const Sources&) const = default;
};

/// In lower case, for comparing.
std::wstring KeyOf(const std::filesystem::path& path);

/// The state of the index at some time. It never changes, so any thread can use it.
class Snapshot {
public:
    struct Entry {
        std::string_view name;
        const Symbol* symbol = nullptr;
        const FileSymbols* file = nullptr;
    };
    struct File {
        std::shared_ptr<const FileSymbols> symbols;
        std::vector<const File*> includes; ///< Those that were found.
        std::vector<uint32_t> projects;    ///< Which have the file themselves.
    };

    /// All symbols with this name.
    std::vector<Entry> Find(std::string_view name) const;
    /// nullptr if it is not there.
    const File* FindFile(const std::filesystem::path& path) const;
    const std::unordered_map<std::wstring, File>& Files() const { return files_; }
    size_t Count() const { return entries_.size(); }
    /// All of them, by name.
    const std::vector<Entry>& Entries() const { return entries_; }

private:
    friend class Index;
    std::unordered_map<std::wstring, File> files_; ///< By KeyOf(). The files never move.
    std::vector<Entry> entries_; ///< By name.
};

/// Reads the C++ files of the projects and all headers that they include, on threads of its own and with a low priority.
/// A file is read again only if it has changed.
class Index {
public:
    Index() = default;
    ~Index() { Stop(); }
    Index(const Index&) = delete;
    Index& operator=(const Index&) = delete;

    /// Returns at once. What is already being read is not waited for.
    void Update(Sources sources);
    /// Looks for changed files again.
    void Refresh();
    /// Waits for the files that are being read at the moment.
    void Stop();

    /// Never nullptr. The files of the projects come first, the headers from elsewhere at the end.
    std::shared_ptr<const Snapshot> Get() const;
    bool Busy() const { return busy_; }

private:
    struct Known {
        std::filesystem::file_time_type time;
        uintmax_t size = 0;
        std::shared_ptr<const FileSymbols> symbols;
    };
    class Run;

    void Work(const std::stop_token& stop);

    mutable std::mutex mutex_;
    std::condition_variable_any wake_;
    Sources sources_;                ///< Guarded by the mutex, as the next three.
    bool pending_ = false;
    std::shared_ptr<const Snapshot> snapshot_ = std::make_shared<Snapshot>();
    std::atomic<uint64_t> version_ = 0; ///< Of the sources; a run for older ones ends early.
    uint64_t complete_ = 0;             ///< The version that the snapshot is for; only for the thread.
    std::atomic<bool> busy_ = false;
    std::unordered_map<std::wstring, Known> known_; ///< By KeyOf(); only for the thread.
    std::jthread thread_;
};

} // namespace symbols
