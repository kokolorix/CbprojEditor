#include "Subversion.h"

#include <shlwapi.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <exception>
#include <format>
#include <iterator>
#include <string_view>
#include <unordered_set>
#include <utility>

#include "NamePattern.h"
#include "Sqlite.h"
#include "TextFile.h"

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shlwapi.lib")

namespace svn {

using vc::State;

namespace {

constexpr unsigned kMaxThreads  = 4;     // they mostly wait for the disk
constexpr size_t kMaxExtended   = 240;   // characters of a path; a longer one needs a prefix
constexpr size_t kMaxLine       = 30000; // characters of a command line; Windows allows 32767
constexpr size_t kMaxKeyword    = 255;   // bytes of a keyword with its value, as in Subversion
constexpr int kOldestFormat     = 29;    // of the database, that of Subversion 1.7

// --- Properties ---

/// The value of a property in the notation of the database: "(svn:eol-style native svn:keywords 6 Id Rev)". What is no
/// plain word has its length before it.
std::string PropertyIn(std::string_view list, std::string_view name)
{
    size_t at = 0;
    const auto next = [&](std::string& atom) {
        while (at < list.size() && (list[at] == ' ' || list[at] == '\n' || list[at] == '(')) {
            ++at;
        }
        if (at >= list.size() || list[at] == ')') {
            return false;
        }
        if (list[at] >= '0' && list[at] <= '9') {
            size_t length = 0;
            const auto [end, error] = std::from_chars(list.data() + at, list.data() + list.size(), length);
            at = static_cast<size_t>(end - list.data()) + 1;
            if (error != std::errc() || at > list.size() || length > list.size() - at) {
                return false;
            }
            atom = list.substr(at, length);
            at += length;
            return true;
        }
        const size_t end = std::min(list.find_first_of(" \n()", at), list.size());
        atom = list.substr(at, end - at);
        at   = end;
        return true;
    };
    std::string key;
    std::string value;
    while (next(key) && next(value)) {
        if (key == name) {
            return value;
        }
    }
    return {};
}

std::vector<std::string> Split(std::string_view text, std::string_view separators)
{
    std::vector<std::string> parts;
    for (size_t start = text.find_first_not_of(separators); start != std::string_view::npos;) {
        const size_t end = std::min(text.find_first_of(separators, start), text.size());
        parts.emplace_back(text.substr(start, end - start));
        start = text.find_first_not_of(separators, end);
    }
    return parts;
}

// --- The content of a file ---

/// The names that Subversion replaces in a file with this value of svn:keywords, with their other spellings.
std::vector<std::string> KeywordNames(const std::string& property)
{
    static const std::vector<std::vector<std::string>> same{
        {"LastChangedRevision", "Revision", "Rev"}, {"LastChangedDate", "Date"}, {"LastChangedBy", "Author"},
        {"HeadURL", "URL"},                         {"Id"},                      {"Header"},
    };
    std::vector<std::string> names;
    for (const std::string& word : Split(property, " \t\r\n\f\v")) {
        const std::string name = word.substr(0, word.find('=')); // a definition of the user follows
        const auto group = std::ranges::find_if(same, [&name](const auto& spellings) {
            return std::ranges::any_of(spellings, [&name](const std::string& other) {
                return _stricmp(other.c_str(), name.c_str()) == 0;
            });
        });
        if (group != same.end()) {
            names.insert(names.end(), group->begin(), group->end());
        } else {
            names.push_back(name);
        }
    }
    return names;
}

/// Without what Subversion changes in a working copy: line ends become '\n' and "$Rev: 5 $" becomes "$Rev$".
std::string Plain(std::string_view text, bool lineEnds, const std::vector<std::string>& keywords)
{
    std::string result;
    result.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (lineEnds && text[i] == '\r') {
            result += '\n';
            i += i + 1 < text.size() && text[i + 1] == '\n';
            continue;
        }
        result += text[i];
        if (text[i] != '$' || keywords.empty()) {
            continue;
        }
        const std::string_view rest = text.substr(i + 1, kMaxKeyword - 1);
        const auto name = std::ranges::find_if(keywords, [&rest](const std::string& keyword) {
            return rest.starts_with(keyword) && rest.size() > keyword.size() && rest[keyword.size()] == ':';
        });
        if (name == keywords.end()) {
            continue;
        }
        const size_t end = rest.find_first_of("$\r\n", name->size());
        if (end != std::string_view::npos && rest[end] == '$') {
            result += *name;
            result += '$';
            i += end + 1;
        }
    }
    return result;
}

/// For the functions of Windows, which take a longer path only with a prefix.
std::filesystem::path Extended(const std::filesystem::path& path)
{
    const std::wstring& text = path.native();
    if (text.size() < kMaxExtended || text.starts_with(L"\\\\?\\")) {
        return path;
    }
    return text.starts_with(L"\\\\") ? L"\\\\?\\UNC\\" + text.substr(2) : L"\\\\?\\" + text;
}

// --- A working copy ---

struct Node {
    std::string path; ///< In UTF-8 with '/', from the root.
    bool folder = false;
    State state = State::Normal;
    bool listed = false;     ///< It is the change itself and not only within an added or a deleted folder.
    bool properties = false; ///< They are changed.
    bool conflict = false;
    std::string checksum;    ///< "$sha1$" and the digits.
    int64_t size = -1;       ///< Of the file when it was the same as in the repository; -1 if that is not known.
    int64_t time = 0;        ///< Likewise, in microseconds since 1970.
    std::string values;      ///< All properties.
};

struct Database {
    std::vector<Node> nodes;
    std::vector<std::string> externals; ///< The folders of other working copies in this one.
};

std::string ParentOf(const std::string& path)
{
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

/// How deep the path is; 0 for the root.
int DepthOf(std::string_view path)
{
    return path.empty() ? 0 : 1 + static_cast<int>(std::ranges::count(path, '/'));
}

/// Everything at once, so that TortoiseSVN need not wait for the disk.
Database ReadDatabase(const std::filesystem::path& root, const std::stop_token& stop)
{
    sqlite::Database file(root / L".svn" / L"wc.db", stop);
    sqlite::Statement transaction(file, "BEGIN"); // all from the same moment
    transaction.Next();
    if (sqlite::Statement format(file, "PRAGMA user_version"); !format.Next() || format.Number(0) < kOldestFormat) {
        throw sqlite::Error(L"The working copy has an old format. TortoiseSVN can upgrade it.");
    }
    Database result;
    std::vector<Node>& nodes = result.nodes;
    {
        // A path has several rows if it is added, deleted or replaced: 0 is that of the repository, and the others have the
        // depth of the folder that was changed as a whole. The last one counts.
        sqlite::Statement rows(file, "SELECT local_relpath, op_depth, presence, kind, checksum, translated_size, "
                                     "last_mod_time, properties FROM nodes ORDER BY wc_id, local_relpath, op_depth");
        bool below = false; // there is something that the present row hides
        bool shown = false; // the last node is there after all rows
        const auto finish = [&] {
            if (!nodes.empty() && !shown) {
                nodes.pop_back();
            }
        };
        while (rows.Next() && !stop.stop_requested()) {
            const std::string_view path = rows.Text(0);
            if (nodes.empty() || nodes.back().path != path) {
                finish();
                nodes.emplace_back().path = path;
                below = false;
            }
            const int64_t depth             = rows.Number(1);
            const std::string_view presence = rows.Text(2);
            const bool there                = presence == "normal" || presence == "incomplete";
            Node& node = nodes.back();
            shown      = there || presence == "base-deleted";
            node.state = !there        ? State::Deleted
                         : depth == 0  ? State::Normal
                         : below       ? State::Replaced
                                       : State::Added;
            node.listed = depth > 0 && depth == DepthOf(path);
            below       = there;
            if (there) {
                node.folder   = rows.Text(3) == "dir";
                node.checksum = rows.Text(4);
                node.size     = rows.Null(5) ? -1 : rows.Number(5);
                node.time     = rows.Number(6);
                node.values   = rows.Text(7);
            }
        }
        finish();
    }
    {
        std::unordered_map<std::string_view, size_t> places;
        for (size_t i = 0; i < nodes.size(); ++i) {
            places.emplace(nodes[i].path, i);
        }
        sqlite::Statement rows(file, "SELECT local_relpath, properties, conflict_data FROM actual_node "
                                     "WHERE properties IS NOT NULL OR conflict_data IS NOT NULL");
        std::vector<Node> more; // in conflict although they are not there
        while (rows.Next()) {
            const auto place = places.find(rows.Text(0));
            Node& node = place != places.end() ? nodes[place->second] : more.emplace_back();
            if (place == places.end()) {
                node.path  = rows.Text(0);
                node.state = State::Conflicted;
            }
            node.conflict = !rows.Null(2);
            if (!rows.Null(1)) {
                node.properties = true;
                node.values     = rows.Text(1);
            }
        }
        std::erase_if(more, [](const Node& node) { return !node.conflict; });
        places.clear(); // it refers to the nodes
        std::ranges::move(more, std::back_inserter(nodes));
    }
    sqlite::Statement rows(file, "SELECT local_relpath FROM externals WHERE kind = 'dir' AND presence = 'normal'");
    while (rows.Next()) {
        result.externals.emplace_back(rows.Text(0));
    }
    return result;
}

int64_t MicrosecondsOf(const FILETIME& time)
{
    constexpr int64_t kSince1601 = 11'644'473'600'000'000;
    return ((static_cast<int64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime) / 10 - kSince1601;
}

/// Compares the content with that of the repository, of which the working copy has a copy. Without one, or if the file
/// is very large, it counts as modified, as its size or its time has changed.
bool IsContentModified(const std::filesystem::path& root, const std::filesystem::path& file, int64_t size, const Node& node)
{
    if (!PropertyIn(node.values, "svn:special").empty()) {
        return false; // a symbolic link, which Windows has as a text
    }
    const std::string_view sha1 = std::string_view(node.checksum).substr(std::min<size_t>(node.checksum.size(), 6)); // "$sha1$"
    if (sha1.size() < 3) {
        return true;
    }
    const std::filesystem::path pristine = root / L".svn" / L"pristine" / sha1.substr(0, 2) / (std::string(sha1) + ".svn-base");
    const bool lineEnds = !PropertyIn(node.values, "svn:eol-style").empty();
    const std::vector<std::string> keywords = KeywordNames(PropertyIn(node.values, "svn:keywords"));
    if (!lineEnds && keywords.empty()) {
        std::error_code error;
        if (std::filesystem::file_size(Extended(pristine), error) != static_cast<uintmax_t>(size) || error) {
            return true;
        }
    }
    std::string before;
    std::string now;
    if (!ReadFileBytes(Extended(pristine), before).empty() || !ReadFileBytes(Extended(file), now).empty()) {
        return true;
    }
    return before != now && Plain(before, lineEnds, keywords) != Plain(now, lineEnds, keywords);
}

/// Looks at the versioned files of one folder.
///
/// @param nodes  Of what is in the folder.
void CheckFolder(const std::filesystem::path& root, const std::string& folder, const std::vector<Node*>& nodes,
                 ContentCache& cache)
{
    std::unordered_map<std::wstring, Node*> names;
    for (Node* node : nodes) {
        names.emplace(ToLower(FromUtf8(std::string_view(node->path).substr(folder.empty() ? 0 : folder.size() + 1))), node);
    }
    std::filesystem::path path = root;
    if (!folder.empty()) {
        path /= std::filesystem::path(FromUtf8(folder)).make_preferred();
    }
    WIN32_FIND_DATAW data{};
    const HANDLE find = FindFirstFileExW(Extended(path / L"*").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch,
                                         nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            const auto found = names.find(ToLower(data.cFileName));
            if (found == names.end()) {
                continue;
            }
            Node& node        = *found->second;
            const bool folderNow = data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
            if (folderNow != node.folder) {
                continue; // something else is in its place
            }
            names.erase(found);
            if (node.folder || node.checksum.empty()) {
                continue;
            }
            const int64_t size = (static_cast<int64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
            const int64_t time = MicrosecondsOf(data.ftLastWriteTime);
            if (size == node.size && time == node.time) {
                continue;
            }
            const std::filesystem::path file = path / data.cFileName;
            ContentCache::Key key{file.native(), size, time, node.checksum + node.values};
            std::optional<bool> modified = cache.Find(key);
            if (!modified) {
                modified = IsContentModified(root, file, size, node);
                cache.Add(std::move(key), *modified);
            }
            if (*modified && !node.listed) { // otherwise it is added or replaced anyway
                node.state  = State::Modified;
                node.listed = true;
            }
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
    for (const auto& [name, node] : names) {
        node->state  = State::Missing;
        node->listed = find != INVALID_HANDLE_VALUE; // otherwise the folder itself is missing
    }
}

void CheckFiles(const std::filesystem::path& root, std::vector<Node>& nodes, ContentCache& cache, const std::stop_token& stop)
{
    std::unordered_map<std::string, std::vector<Node*>> byFolder;
    for (Node& node : nodes) {
        if (!node.path.empty() && node.state != State::Deleted && node.state != State::Conflicted) {
            byFolder[ParentOf(node.path)].push_back(&node);
        }
    }
    std::vector<const std::pair<const std::string, std::vector<Node*>>*> folders;
    std::ranges::transform(byFolder, std::back_inserter(folders), [](const auto& entry) { return &entry; });
    std::atomic<size_t> next = 0;
    const auto work = [&] {
        for (size_t i = next++; i < folders.size() && !stop.stop_requested(); i = next++) {
            try {
                CheckFolder(root, folders[i]->first, folders[i]->second, cache);
            } catch (const std::exception&) { // such as no memory; its files count as unchanged
            }
        }
    };
    std::vector<std::jthread> threads;
    for (unsigned i = 1; i < std::clamp(std::thread::hardware_concurrency(), 1u, kMaxThreads); ++i) {
        threads.emplace_back(work);
    }
    work();
}

/// Whether one of the patterns of a property fits the name; they are separated by line ends.
bool Matches(const std::string& patterns, const std::wstring& name)
{
    return std::ranges::any_of(Split(patterns, "\r\n"), [&name](const std::string& pattern) {
        return PathMatchSpecW(name.c_str(), FromUtf8(pattern).c_str()) != FALSE;
    });
}

/// Whether a path without a node is ignored, by the properties of the folders above it.
///
/// @param folders  Those of the working copy, by path in lower case.
/// @param path     Likewise, from the root.
bool IsIgnored(const std::unordered_map<std::wstring, const Node*>& folders, std::wstring path)
{
    bool nearest = true;             // no folder above it was versioned so far
    std::vector<std::wstring> names; // of the path and of the folders in it that are not versioned
    for (;;) {
        const size_t slash = path.rfind(L'\\');
        if (nearest) {
            names.push_back(path.substr(slash == std::wstring::npos ? 0 : slash + 1));
        }
        path.resize(slash == std::wstring::npos ? 0 : slash);
        if (const auto folder = folders.find(path); folder != folders.end()) {
            const std::string everywhere = PropertyIn(folder->second->values, "svn:global-ignores"); // also further below
            if (std::ranges::any_of(names, [&everywhere](const std::wstring& name) { return Matches(everywhere, name); }) ||
                (nearest && Matches(PropertyIn(folder->second->values, "svn:ignore"), names.back()))) {
                return true;
            }
            nearest = false;
        }
        if (path.empty()) {
            return false;
        }
    }
}

/// The folder with the working copy that contains a folder; empty if there is none.
class Roots {
public:
    const std::filesystem::path& Of(const std::filesystem::path& folder)
    {
        const auto [place, unknown] = known_.try_emplace(vc::Snapshot::KeyOf(folder));
        std::filesystem::path& root = place->second; // stays where it is when others are added
        if (unknown) {
            if (IsRoot(folder)) {
                root = folder;
            } else if (folder.has_relative_path()) {
                root = Of(folder.parent_path());
            }
        }
        return root;
    }
    static bool IsRoot(const std::filesystem::path& folder)
    {
        const DWORD attributes = GetFileAttributesW(Extended(folder / L".svn" / L"wc.db").c_str());
        return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
    }

private:
    std::unordered_map<std::wstring, std::filesystem::path> known_;
};

/// @param wanted  The files whose state is asked for, by their path from the root in lower case, with that as it is.
/// @param keys    Gets their states, by KeyOf().
vc::WorkingCopy ReadCopy(const std::filesystem::path& root, const std::unordered_map<std::wstring, std::wstring>& wanted,
                         std::unordered_map<std::wstring, State>& keys, std::vector<std::filesystem::path>& externals,
                         ContentCache& cache, const std::stop_token& stop)
{
    vc::WorkingCopy copy{.root = root};
    Database database = ReadDatabase(root, stop);
    CheckFiles(root, database.nodes, cache, stop);
    if (stop.stop_requested()) {
        return copy;
    }
    for (const std::string& external : database.externals) {
        externals.push_back(root / std::filesystem::path(FromUtf8(external)).make_preferred());
    }
    const auto keyOf = [&root](const std::wstring& path) { return vc::Snapshot::KeyOf(root / path); };
    std::unordered_map<std::wstring, const Node*> folders;
    std::unordered_set<std::wstring> versioned;
    for (Node& node : database.nodes) {
        const bool content = node.state == State::Modified;
        if (node.conflict) {
            node.state  = State::Conflicted;
            node.listed = true;
        } else if (node.properties && node.state == State::Normal) {
            node.state  = State::Modified;
            node.listed = true;
        }
        std::wstring path = std::filesystem::path(FromUtf8(node.path)).make_preferred().native();
        std::wstring key  = ToLower(path);
        if (wanted.contains(key)) {
            keys[keyOf(path)] = node.state;
            versioned.insert(key);
        }
        if (node.listed) {
            copy.changes.push_back({path, node.state, node.folder, node.properties && node.state == State::Modified && !content});
        }
        if (node.folder && node.state != State::Deleted) {
            folders.emplace(std::move(key), &node);
        }
    }
    std::unordered_set<std::wstring> unversioned; // the folders that are in the changes already
    for (const auto& [key, path] : wanted) {
        if (!versioned.contains(key) && GetFileAttributesW(Extended(root / path).c_str()) != INVALID_FILE_ATTRIBUTES &&
            !IsIgnored(folders, key)) {
            keys[keyOf(path)] = State::Unversioned;
            // Of a folder that is not versioned itself only the topmost one, like svn status.
            size_t end = path.find(L'\\');
            while (end != std::wstring::npos && folders.contains(key.substr(0, end))) {
                end = path.find(L'\\', end + 1);
            }
            if (end == std::wstring::npos) {
                copy.changes.push_back({path, State::Unversioned});
            } else if (unversioned.insert(key.substr(0, end)).second) {
                copy.changes.push_back({path.substr(0, end), State::Unversioned, true});
            }
        } else if (!versioned.contains(key)) {
            keys[keyOf(path)] = State::None;
        }
    }
    std::ranges::sort(copy.changes, [](const vc::Change& a, const vc::Change& b) {
        return _wcsicmp(a.path.c_str(), b.path.c_str()) < 0;
    });
    return copy;
}

} // namespace

std::optional<bool> ContentCache::Find(const Key& key) const
{
    const std::lock_guard lock(mutex_);
    const auto found = entries_.find(key.path);
    return found != entries_.end() && found->second.key == key ? std::optional(found->second.modified) : std::nullopt;
}

void ContentCache::Add(Key key, bool modified)
{
    const std::lock_guard lock(mutex_);
    std::wstring path = key.path;
    entries_.insert_or_assign(std::move(path), Entry{std::move(key), modified});
}

vc::Snapshot ReadStatus(const std::vector<std::wstring>& files, ContentCache& cache, const std::stop_token& stop)
{
    struct Copy {
        std::filesystem::path root;
        std::unordered_map<std::wstring, std::wstring> wanted; ///< See ReadCopy().
    };
    std::vector<Copy> copies;
    std::unordered_map<std::wstring, size_t> places; // by KeyOf() of the root
    const auto copyAt = [&](const std::filesystem::path& root) {
        const auto [place, added] = places.try_emplace(vc::Snapshot::KeyOf(root), copies.size());
        if (added) {
            copies.push_back({root, {}});
        }
        return place->second;
    };
    Roots roots;
    for (const std::wstring& text : files) {
        const std::filesystem::path file = std::filesystem::path(text).lexically_normal();
        if (stop.stop_requested()) {
            return {};
        }
        if (!file.is_absolute()) {
            continue;
        }
        if (const std::filesystem::path& root = roots.Of(file.parent_path()); !root.empty()) {
            const std::wstring& name = file.native();
            const size_t start       = root.native().size() + (root.native().ends_with(L'\\') ? 0 : 1);
            const std::wstring path  = name.substr(start);
            copies[copyAt(root)].wanted.emplace(ToLower(path), path);
        }
    }
    vc::Snapshot snapshot;
    for (size_t i = 0; i < copies.size() && !stop.stop_requested(); ++i) { // externals add more
        std::vector<std::filesystem::path> externals;
        const std::filesystem::path root = copies[i].root;
        try {
            snapshot.copies.push_back(ReadCopy(root, copies[i].wanted, snapshot.files, externals, cache, stop));
        } catch (const sqlite::Error& error) {
            snapshot.copies.push_back({root, error.Message(), {}});
        }
        for (const std::filesystem::path& external : externals) {
            if (Roots::IsRoot(external)) {
                copyAt(external);
            }
        }
    }
    for (const std::wstring& text : files) { // also by the path as it was asked for
        if (std::wstring key = ToLower(text); !snapshot.files.contains(key)) {
            const auto state = snapshot.files.find(vc::Snapshot::KeyOf(text));
            if (state != snapshot.files.end()) {
                const State value = state->second;
                snapshot.files.emplace(std::move(key), value);
            }
        }
    }
    return snapshot;
}

// --- On a thread ---

void StatusReader::Start(std::vector<std::wstring> files, HWND window, UINT message)
{
    Cancel();
    files_  = std::move(files);
    thread_ = std::jthread([this, window, message, run = run_](std::stop_token stop) {
        try {
            snapshot_ = ReadStatus(files_, cache_, stop);
        } catch (const std::exception&) { // such as no memory
            snapshot_ = {};
        }
        PostMessageW(window, message, run, 0);
    });
}

void StatusReader::Cancel()
{
    if (Running()) {
        thread_.request_stop();
        thread_.join();
    }
    snapshot_ = {};
    ++run_;
}

bool StatusReader::Take(WPARAM run, vc::Snapshot& snapshot)
{
    if (run != run_ || !Running()) {
        return false;
    }
    thread_.join();
    snapshot  = std::move(snapshot_);
    snapshot_ = {};
    return true;
}

// --- TortoiseSVN ---

namespace tortoise {

std::filesystem::path Program()
{
    for (const HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
        wchar_t path[MAX_PATH]{};
        DWORD size = sizeof(path);
        if (RegGetValueW(root, L"SOFTWARE\\TortoiseSVN", L"ProcPath", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, path,
                         &size) == ERROR_SUCCESS &&
            GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) {
            return path;
        }
    }
    return {};
}

std::wstring Run(const wchar_t* command, const std::vector<std::filesystem::path>& paths, HWND window, UINT message)
{
    const std::filesystem::path program = Program();
    if (program.empty()) {
        return L"TortoiseSVN is not installed.";
    }
    std::wstring line = std::format(L"\"{}\" /command:{} /path:\"", program.native(), command);
    for (size_t i = 0; i < paths.size(); ++i) {
        line += (i > 0 ? L"*" : L"") + paths[i].native();
    }
    line += L"\"";
    if (line.size() > kMaxLine) {
        return L"These are too many files for one command. Choose the folder that they are in.";
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
        return std::format(L"{} cannot be started (error {}).", program.native(), GetLastError());
    }
    CloseHandle(process.hThread);
    // Without an end at the end of this program, as the dialog may stay open longer.
    std::thread([handle = process.hProcess, window, message] {
        WaitForSingleObject(handle, INFINITE);
        CloseHandle(handle);
        PostMessageW(window, message, 0, 0);
    }).detach();
    return {};
}

} // namespace tortoise

} // namespace svn
