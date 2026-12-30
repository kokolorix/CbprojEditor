#include "SymbolIndex.h"

#include <windows.h>

#include <algorithm>
#include <exception>
#include <functional>
#include <optional>
#include <system_error>
#include <unordered_set>

#include "NamePattern.h"
#include "TextFile.h"

namespace symbols {
namespace fs = std::filesystem;
namespace {

constexpr uintmax_t kMaxFileSize = 16 * 1024 * 1024; // larger ones are generated data
constexpr size_t kMaxFiles = 30000;                   // with all headers
constexpr unsigned kMaxThreads = 4;

/// Like ParallelFor(), but leaves the processor to the window and to other programs.
void InBackground(size_t count, const std::function<bool()>& stop, const std::function<void(size_t)>& work)
{
    std::atomic<size_t> next = 0;
    const auto run = [&] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (size_t i = next++; i < count && !stop(); i = next++) {
            work(i);
        }
    };
    std::vector<std::jthread> threads;
    const unsigned most = std::clamp(std::thread::hardware_concurrency() / 2, 1u, kMaxThreads);
    for (size_t i = 1; i < std::min<size_t>(count, most); ++i) {
        threads.emplace_back(run);
    }
    run();
}

} // namespace

std::wstring KeyOf(const fs::path& path)
{
    return ToLower(path.native());
}

std::vector<Snapshot::Entry> Snapshot::Find(std::string_view name) const
{
    const auto [begin, end] = std::ranges::equal_range(entries_, name, {}, &Entry::name);
    return {begin, end};
}

const Snapshot::File* Snapshot::FindFile(const fs::path& path) const
{
    const auto it = files_.find(KeyOf(path));
    return it == files_.end() ? nullptr : &it->second;
}

/// Reads everything for one state of the sources.
class Index::Run {
public:
    /// @param another  The snapshot is for other sources.
    Run(Index& index, const Sources& sources, bool another, std::function<bool()> stop)
        : index_(index), sources_(sources), another_(another), stop_(std::move(stop))
    {
    }

    /// Returns false if it was stopped.
    bool Go()
    {
        AddProjects();
        if (!Read(0)) {
            return false;
        }
        if (another_ && fresh_ * 2 > files_.size()) { // enough for most of what the user looks for
            Publish(false);
        }
        // Then the headers from elsewhere, one level of includes after the other
        size_t done = 0;
        while (done < files_.size()) {
            const size_t end = files_.size();
            for (; done < end; ++done) {
                if (stop_()) {
                    return false;
                }
                FindIncludes(done);
            }
            if (!Read(end)) {
                return false;
            }
        }
        Publish(true);
        return true;
    }

private:
    struct File {
        fs::path path;
        std::wstring key;
        uint32_t project = 0; ///< Whose folders are searched for its includes.
        bool own = false;     ///< It is in a project.
        std::vector<uint32_t> projects;
        std::vector<size_t> includes;
        std::shared_ptr<const FileSymbols> symbols;
    };

    /// The index of the file; nothing if there are too many already.
    std::optional<size_t> Add(const fs::path& path, uint32_t project)
    {
        std::wstring key = KeyOf(path);
        const auto [it, added] = places_.try_emplace(key, files_.size());
        if (added) {
            if (files_.size() >= kMaxFiles) {
                places_.erase(it);
                return std::nullopt;
            }
            File& file = files_.emplace_back();
            file.path    = path;
            file.key     = std::move(key);
            file.project = project;
        }
        return it->second;
    }

    void AddProjects()
    {
        for (uint32_t i = 0; i < sources_.projects.size(); ++i) {
            for (const fs::path& path : sources_.projects[i].files) {
                if (const std::optional<size_t> place = Add(path, i)) {
                    files_[*place].own = true;
                    files_[*place].projects.push_back(i);
                }
            }
        }
    }

    /// The files from this one on.
    bool Read(size_t first)
    {
        std::vector<std::optional<Known>> read(files_.size() - first);
        InBackground(read.size(), stop_, [&](size_t i) {
            try {
                read[i] = ReadFile(files_[first + i]);
            } catch (const std::exception&) { // such as no memory; the file counts as one without symbols
            }
        });
        for (size_t i = 0; i < read.size(); ++i) { // also after a stop, so that the next run does not read them again
            if (read[i]) {
                fresh_ += index_.known_.contains(files_[first + i].key) ? 0 : 1;
                files_[first + i].symbols = read[i]->symbols;
                index_.known_.insert_or_assign(files_[first + i].key, std::move(*read[i]));
            }
        }
        return !stop_();
    }

    std::optional<Known> ReadFile(const File& file) const
    {
        const auto it = index_.known_.find(file.key);
        // The headers of C++Builder and of libraries hardly ever change while the program runs.
        if (it != index_.known_.end() && !file.own && IsSystem(file.key)) {
            return it->second;
        }
        std::error_code error;
        const fs::directory_entry entry(file.path, error); // asks for everything at once
        if (error || !entry.is_regular_file(error)) {
            return std::nullopt;
        }
        Known known{entry.last_write_time(error), entry.file_size(error), nullptr};
        if (it != index_.known_.end() && it->second.time == known.time && it->second.size == known.size) {
            return it->second;
        }
        if (known.size > kMaxFileSize) {
            return std::nullopt;
        }
        const TextFile text = ReadTextFile(file.path);
        known.symbols = text.error.empty() ? Parse(file.path, text.text) : Parse(file.path, {});
        return known;
    }

    bool IsSystem(const std::wstring& key) const
    {
        return std::ranges::any_of(systemKeys_, [&key](const std::wstring& folder) { return key.starts_with(folder); });
    }

    void FindIncludes(size_t place)
    {
        const std::shared_ptr<const FileSymbols> symbols = files_[place].symbols;
        if (!symbols) {
            return;
        }
        const uint32_t project = files_[place].project;
        const fs::path beside  = files_[place].path.parent_path();
        for (const Include& include : symbols->includes) {
            const fs::path name(FromUtf8(include.name));
            std::optional<fs::path> found = InFolder(beside, name);
            const auto search = [&](const std::vector<fs::path>& folders) {
                for (size_t i = 0; i < folders.size() && !found; ++i) {
                    found = InFolder(folders[i], name);
                }
            };
            if (project < sources_.projects.size()) {
                search(sources_.projects[project].includeFolders);
            }
            search(sources_.systemFolders);
            if (found) {
                if (const std::optional<size_t> added = Add(*found, project)) {
                    files_[place].includes.push_back(*added);
                }
            }
        }
    }

    /// Looks into each folder only once, which is much faster than to ask for each file.
    std::optional<fs::path> InFolder(const fs::path& folder, const fs::path& name)
    {
        const fs::path path = (folder / name).lexically_normal();
        const fs::path parent = path.parent_path();
        auto it = folders_.find(parent.native());
        if (it == folders_.end()) {
            std::unordered_set<std::wstring> names;
            std::error_code error;
            for (fs::directory_iterator entry(parent, error), end; !error && entry != end; entry.increment(error)) {
                names.insert(ToLower(entry->path().filename().native()));
            }
            it = folders_.emplace(parent.native(), std::move(names)).first;
        }
        return it->second.contains(ToLower(path.filename().native())) ? std::optional(path) : std::nullopt;
    }

    /// @param complete  Files that are not there any more are forgotten.
    void Publish(bool complete)
    {
        auto snapshot = std::make_shared<Snapshot>();
        size_t count = 0;
        for (const File& file : files_) {
            count += file.symbols ? file.symbols->symbols.size() : 0;
        }
        snapshot->entries_.reserve(count);
        snapshot->files_.reserve(files_.size());
        std::vector<Snapshot::File*> entries(files_.size());
        for (size_t i = 0; i < files_.size(); ++i) {
            const File& file = files_[i];
            if (!file.symbols) {
                continue;
            }
            entries[i] = &snapshot->files_[file.key];
            entries[i]->symbols  = file.symbols;
            entries[i]->projects = file.projects;
            for (const Symbol& symbol : file.symbols->symbols) {
                snapshot->entries_.push_back({symbol.name, &symbol, file.symbols.get()});
            }
        }
        for (size_t i = 0; i < files_.size(); ++i) {
            for (const size_t include : files_[i].includes) {
                if (entries[i] && entries[include]) {
                    entries[i]->includes.push_back(entries[include]);
                }
            }
        }
        std::ranges::stable_sort(snapshot->entries_, {}, &Snapshot::Entry::name);
        if (complete) {
            std::erase_if(index_.known_, [this](const auto& known) { return !places_.contains(known.first); });
        }
        const std::lock_guard lock(index_.mutex_);
        index_.snapshot_ = std::move(snapshot);
    }

    static std::vector<std::wstring> KeysOf(const std::vector<fs::path>& folders)
    {
        std::vector<std::wstring> keys;
        for (const fs::path& folder : folders) {
            keys.push_back(KeyOf(folder) + L"\\");
        }
        return keys;
    }

    Index& index_;
    const Sources& sources_;
    bool another_;
    std::function<bool()> stop_;
    std::vector<std::wstring> systemKeys_ = KeysOf(sources_.systemFolders);
    std::vector<File> files_;
    size_t fresh_ = 0; ///< How many of them were not known before.
    std::unordered_map<std::wstring, size_t> places_; ///< In files_, by KeyOf().
    std::unordered_map<std::wstring, std::unordered_set<std::wstring>> folders_;
};

void Index::Update(Sources sources)
{
    {
        const std::lock_guard lock(mutex_);
        if (sources == sources_ && thread_.joinable()) {
            return;
        }
        sources_ = std::move(sources);
        pending_ = true;
        busy_    = true;
        ++version_;
    }
    if (!thread_.joinable()) {
        thread_ = std::jthread([this](std::stop_token stop) { Work(stop); });
    }
    wake_.notify_one();
}

void Index::Refresh()
{
    {
        const std::lock_guard lock(mutex_);
        if (!thread_.joinable()) {
            return;
        }
        pending_ = true; // after the present run, if there is one
        busy_    = true;
    }
    wake_.notify_one();
}

void Index::Stop()
{
    if (thread_.joinable()) {
        thread_.request_stop();
        thread_.join();
    }
}

std::shared_ptr<const Snapshot> Index::Get() const
{
    const std::lock_guard lock(mutex_);
    return snapshot_;
}

void Index::Work(const std::stop_token& stop)
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    while (true) {
        Sources sources;
        uint64_t version = 0;
        {
            std::unique_lock lock(mutex_);
            if (!wake_.wait(lock, stop, [this] { return pending_; })) {
                return;
            }
            pending_ = false;
            sources  = sources_;
            version  = version_;
        }
        try {
            if (Run(*this, sources, version != complete_, [&] { return stop.stop_requested() || version_ != version; }).Go()) {
                complete_ = version;
            }
        } catch (const std::exception&) { // such as no memory; what was there before stays
        }
        const std::lock_guard lock(mutex_);
        busy_ = pending_;
    }
}

} // namespace symbols
