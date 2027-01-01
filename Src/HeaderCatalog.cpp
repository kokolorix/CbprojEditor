#include "HeaderCatalog.h"

#include <windows.h>

#include <algorithm>
#include <exception>
#include <functional>
#include <system_error>
#include <tuple>
#include <utility>

#include "NamePattern.h"
#include "SymbolIndex.h"
#include "TextFile.h"

namespace symbols {
namespace fs = std::filesystem;
namespace {

constexpr uintmax_t kMaxFileSize = 16 * 1024 * 1024; // as for the index
constexpr size_t kMaxFiles = 4000;                    // of a folder
constexpr size_t kMaxThreads = 8;

/// Returns nullptr if it was stopped.
std::shared_ptr<const HeaderFolder> ReadFolder(const HeaderCatalog::Folder& from, const std::function<bool()>& stop)
{
    auto folder = std::make_shared<HeaderFolder>();
    folder->path   = from.path;
    folder->system = from.system;
    std::error_code error;
    for (fs::directory_iterator it(from.path, error), end; !error && it != end && folder->files.size() < kMaxFiles; it.increment(error)) {
        if (stop()) {
            return nullptr;
        }
        const fs::path& path = it->path();
        const std::wstring extension = ToLower(path.extension().native());
        const bool header = extension == L".hpp" || (!from.system && (extension == L".h" || extension == L".hxx" || extension == L".hh"));
        std::error_code unknown;
        if (!header || !it->is_regular_file(unknown) || it->file_size(unknown) > kMaxFileSize || unknown) {
            continue;
        }
        folder->files.push_back(path.filename());
    }
    std::ranges::sort(folder->files);
    std::atomic<size_t> next = 0;
    std::mutex mutex;
    const auto run = [&] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (size_t i = next++; i < folder->files.size() && !stop(); i = next++) {
            try {
                const fs::path path = from.path / folder->files[i];
                if (const TextFile text = ReadTextFile(path); text.error.empty()) {
                    const std::shared_ptr<FileSymbols> symbols = Parse(path, text.text);
                    const std::lock_guard lock(mutex);
                    AddHeader(*folder, static_cast<uint32_t>(i), *symbols);
                }
            } catch (const std::exception&) { // such as no memory; then the file is missing
            }
        }
    };
    {
        std::vector<std::jthread> threads; // the first time most of it is waiting for the disk
        for (size_t i = 1; i < std::min(folder->files.size(), kMaxThreads); ++i) {
            threads.emplace_back(run);
        }
        run();
    }
    if (stop()) {
        return nullptr;
    }
    SortEntries(*folder);
    return folder;
}

} // namespace

void AddHeader(HeaderFolder& folder, uint32_t file, const FileSymbols& symbols)
{
    using Kind = Symbol::Kind;
    std::unordered_set<std::string> types; // what is in them does not count
    for (const Symbol& symbol : symbols.symbols) {
        if (symbol.kind == Kind::Class || symbol.kind == Kind::Enum) {
            types.insert(symbol.Full());
        }
    }
    const auto keep = [&folder](std::string_view text) {
        return text.empty() ? std::string_view() : std::string_view(*folder.texts.emplace(text).first);
    };
    for (const Symbol& symbol : symbols.symbols) {
        if ((symbol.kind == Kind::Class && !symbol.definition) || types.contains(std::string(symbol.scope)) ||
            !IsName(symbol.name)) {
            continue;
        }
        folder.entries.push_back({keep(symbol.name), keep(symbol.scope), file});
    }
}

void SortEntries(HeaderFolder& folder)
{
    const auto key = [](const HeaderFolder::Entry& entry) { return std::tuple(entry.name, entry.file, entry.scope); };
    std::ranges::sort(folder.entries, {}, key);
    const auto rest = std::ranges::unique(folder.entries, {}, key); // overloads
    folder.entries.erase(rest.begin(), rest.end());
    folder.entries.shrink_to_fit();
}

void HeaderCatalog::Update(std::vector<Folder> folders)
{
    {
        const std::lock_guard lock(mutex_);
        if (folders == folders_) {
            return;
        }
        folders_ = std::move(folders);
        pending_ = true;
        busy_    = true;
        ++version_;
    }
    if (!thread_.joinable()) {
        thread_ = std::jthread([this](std::stop_token stop) { Work(stop); });
    }
    wake_.notify_one();
}

void HeaderCatalog::Stop()
{
    if (thread_.joinable()) {
        thread_.request_stop();
        thread_.join();
    }
}

HeaderFolders HeaderCatalog::Get() const
{
    const std::lock_guard lock(mutex_);
    return read_;
}

void HeaderCatalog::Work(const std::stop_token& stop)
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    while (true) {
        std::vector<Folder> folders;
        uint64_t version = 0;
        {
            std::unique_lock lock(mutex_);
            if (!wake_.wait(lock, stop, [this] { return pending_; })) {
                return;
            }
            pending_ = false;
            folders  = folders_;
            version  = version_;
        }
        try {
            HeaderFolders read;
            const auto stopped = [&] { return stop.stop_requested() || version_ != version; };
            for (const Folder& folder : folders) {
                std::shared_ptr<const HeaderFolder>& known = known_[KeyOf(folder.path)];
                if (!known) {
                    known = ReadFolder(folder, stopped);
                }
                if (!known) {
                    break;
                }
                read.push_back(known);
                const std::lock_guard lock(mutex_);
                read_ = read;
            }
        } catch (const std::exception&) { // such as no memory; what was there before stays
        }
        const std::lock_guard lock(mutex_);
        busy_ = pending_;
    }
}

} // namespace symbols
