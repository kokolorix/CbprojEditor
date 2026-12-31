#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "VersionControl.h"

namespace svn {

/// Whether the content of a file differs, as long as neither the file nor the one to compare it with changes. Subversion
/// goes by size and time; only if these differ the content counts, which should not be read each time.
class ContentCache {
public:
    struct Key {
        std::wstring path;
        int64_t size = 0;
        int64_t time = 0;
        std::string checksum; ///< Of the version in the repository, with the properties that decide on the translation.

        bool operator==(const Key&) const = default;
    };
    /// Returns nothing if it is not known.
    std::optional<bool> Find(const Key& key) const;
    void Add(Key key, bool modified);

private:
    struct Entry {
        Key key;
        bool modified;
    };
    mutable std::mutex mutex_;
    std::unordered_map<std::wstring, Entry> entries_; ///< By path.
};

struct StatusOptions {
    std::filesystem::path root; ///< Only what is in this folder counts; empty for everything.
    bool ignored = false;       ///< The ignored files are among the changes as well.
};

/// Finds the working copies that the files are in, and what is changed there, also in other files. TortoiseSVN brings no
/// svn.exe unless one asks for it, so this reads the database of the working copy itself, as `svn status` does. It
/// neither asks the server nor changes anything.
vc::Snapshot ReadStatus(const std::vector<std::wstring>& files, const StatusOptions& options, ContentCache& cache, const std::stop_token& stop);

/// Whether the folder or one above it is a working copy.
bool InWorkingCopy(const std::filesystem::path& folder);

/// Takes back the changes of the properties of the file or folder, but not those of the content or below it. TortoiseSVN
/// has no command for that, so it needs the svn.exe that can be installed with it. Returns the reason if that fails, otherwise an empty string.
std::wstring RevertProperties(const std::filesystem::path& path);

/// VisualSVN Repository Configurator, which manages the repositories of a VisualSVN Server.
namespace configurator {

/// Empty if it is not installed.
std::filesystem::path Program();
/// Opens it for the repository of the working copy. Returns the reason if that fails, otherwise an empty string.
std::wstring Run(const std::filesystem::path& folder, HWND window);

} // namespace configurator

/// The file as it was at the last update or commit. Nothing if the repository does not have it, or if it is not a text.
std::optional<vc::Original> ReadOriginal(const std::filesystem::path& file, const std::stop_token& stop);

/// Reads the state on a thread of its own.
class StatusReader {
public:
    ~StatusReader() { Cancel(); }

    /// Starts reading, instead of a run that is still going on. When done, the window gets the message; Take() then
    /// returns the result.
    void Start(std::vector<std::wstring> files, StatusOptions options, HWND window, UINT message);
    /// The message may still arrive, but Take() returns false.
    void Cancel();
    bool Running() const { return thread_.joinable(); }

    /// Returns false if the message belongs to a canceled run.
    bool Take(WPARAM run, vc::Snapshot& snapshot);

private:
    std::vector<std::wstring> files_;
    StatusOptions options_;
    ContentCache cache_;
    vc::Snapshot snapshot_; ///< Written by the thread, read after joining it.
    WPARAM run_ = 0;        ///< Tells the messages of successive runs apart.
    std::jthread thread_;
};

/// Likewise the originals of some files.
class OriginalReader {
public:
    using Originals = std::map<std::wstring, std::shared_ptr<const vc::Original>>; ///< By path; nullptr if there is none.

    ~OriginalReader() { Cancel(); }

    /// As those of StatusReader.
    void Start(std::vector<std::wstring> files, HWND window, UINT message);
    void Cancel();
    bool Take(WPARAM run, Originals& originals);

private:
    std::vector<std::wstring> files_;
    Originals originals_;
    WPARAM run_ = 0;
    std::jthread thread_;
};

/// The dialogs of TortoiseSVN.
namespace tortoise {

/// Of TortoiseProc.exe; empty if TortoiseSVN is not installed.
std::filesystem::path Program();
/// Opens the dialog of a command, such as "commit", which can have switches after it. When it is closed, the window
/// gets the message. Returns the reason if that fails, otherwise an empty string.
std::wstring Run(const wchar_t* command, const std::vector<std::filesystem::path>& paths, HWND window, UINT message);

} // namespace tortoise

} // namespace svn
