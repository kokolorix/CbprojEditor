#include "Subversion.h"

#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <exception>
#include <format>
#include <fstream>
#include <iterator>
#include <string_view>
#include <unordered_set>
#include <utility>

#include "NamePattern.h"
#include "Sqlite.h"
#include "TextFile.h"

#pragma comment(lib, "advapi32.lib")

namespace svn {

using vc::State;

namespace {

constexpr unsigned kMaxThreads  = 4;     // they mostly wait for the disk
constexpr size_t kMaxExtended   = 240;   // characters of a path; a longer one needs a prefix
constexpr size_t kMaxLine       = 30000; // characters of a command line; Windows allows 32767
constexpr size_t kMaxKeyword    = 255;   // bytes of a keyword with its value, as in Subversion
constexpr int kOldestFormat     = 29;    // of the database, that of Subversion 1.7

// --- Properties ---

/// Reads a list of properties as in the database: "(name value name value)", each as it is or as its length and its bytes.
std::vector<std::pair<std::string, std::string>> Properties(std::string_view list)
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
    std::vector<std::pair<std::string, std::string>> properties;
    std::string key;
    std::string value;
    while (next(key) && next(value)) {
        properties.emplace_back(key, value);
    }
    return properties;
}

/// The value of one of them, see Properties(); empty if it is not there.
std::string PropertyIn(std::string_view list, std::string_view name)
{
    if (list.find(name) == std::string_view::npos) { // most files have none
        return {};
    }
    for (auto& [key, value] : Properties(list)) {
        if (key == name) {
            return std::move(value);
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

/// The copy of the content in the repository; empty if there is none.
///
/// @param checksum  See Node.
std::filesystem::path PristineOf(const std::filesystem::path& root, std::string_view checksum)
{
    const std::string_view sha1 = checksum.substr(std::min<size_t>(checksum.size(), 6)); // after "$sha1$"
    return sha1.size() < 3 ? std::filesystem::path()
                           : root / L".svn" / L"pristine" / sha1.substr(0, 2) / (std::string(sha1) + ".svn-base");
}

/// Compares the content with that of the repository, of which the working copy has a copy. Without one, or if the file
/// is very large, it counts as modified, as its size or its time has changed.
bool IsContentModified(const std::filesystem::path& root, const std::filesystem::path& file, int64_t size, const Node& node)
{
    if (!PropertyIn(node.values, "svn:special").empty()) {
        return false; // a symbolic link, which Windows has as a text
    }
    const std::filesystem::path pristine = PristineOf(root, node.checksum);
    if (pristine.empty()) {
        return true;
    }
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

/// Something on the disk without a node.
struct Extra {
    std::wstring path; ///< From the root.
    bool folder = false;
};

/// Looks at the versioned files of one folder.
///
/// @param nodes  Of what is in the folder.
/// @return What else is there.
std::vector<Extra> CheckFolder(const std::filesystem::path& root, const std::string& folder, const std::vector<Node*>& nodes,
                               ContentCache& cache)
{
    std::vector<Extra> extras;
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
            const std::wstring_view name = data.cFileName;
            const auto found     = names.find(ToLower(data.cFileName));
            const bool folderNow = data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
            if (found == names.end()) {
                if (name != L"." && name != L".." && _wcsicmp(data.cFileName, L".svn") != 0) {
                    extras.push_back({(path / name).native().substr(root.native().size() + (root.native().ends_with(L'\\') ? 0 : 1)),
                                      folderNow});
                }
                continue;
            }
            Node& node = *found->second;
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
    return extras;
}

/// Returns what is in the versioned folders without a node, in no particular order.
std::vector<Extra> CheckFiles(const std::filesystem::path& root, std::vector<Node>& nodes, ContentCache& cache,
                              const std::stop_token& stop)
{
    std::unordered_map<std::string, std::vector<Node*>> byFolder;
    for (Node& node : nodes) {
        if (!node.path.empty() && node.state != State::Deleted && node.state != State::Conflicted) {
            byFolder[ParentOf(node.path)].push_back(&node);
        }
        if (node.folder && node.state != State::Deleted) {
            byFolder.try_emplace(node.path); // also an empty one
        }
    }
    std::vector<const std::pair<const std::string, std::vector<Node*>>*> folders;
    std::ranges::transform(byFolder, std::back_inserter(folders), [](const auto& entry) { return &entry; });
    std::vector<std::vector<Extra>> extras(folders.size());
    std::atomic<size_t> next = 0;
    const auto work = [&] {
        for (size_t i = next++; i < folders.size() && !stop.stop_requested(); i = next++) {
            try {
                extras[i] = CheckFolder(root, folders[i]->first, folders[i]->second, cache);
            } catch (const std::exception&) { // such as no memory; its files count as unchanged
            }
        }
    };
    std::vector<std::jthread> threads;
    for (unsigned i = 1; i < std::clamp(std::thread::hardware_concurrency(), 1u, kMaxThreads); ++i) {
        threads.emplace_back(work);
    }
    work();
    threads.clear(); // waits for them
    std::vector<Extra> result;
    for (std::vector<Extra>& some : extras) {
        std::ranges::move(some, std::back_inserter(result));
    }
    return result;
}

/// The patterns that Subversion ignores by itself: those in the settings of the user, otherwise its own.
std::vector<std::wstring> DefaultPatterns()
{
    std::string patterns = "*.o *.lo *.la *.al .libs *.so *.so.[0-9]* *.a *.pyc *.pyo __pycache__ *.rej *~ #*# .#* .*.swp "
                           ".DS_Store [Tt]humbs.db";
    std::wstring folder(MAX_PATH, L'\0');
    folder.resize(std::min<size_t>(GetEnvironmentVariableW(L"APPDATA", folder.data(), MAX_PATH), MAX_PATH));
    std::string bytes;
    if (!folder.empty() && ReadFileBytes(std::filesystem::path(folder) / L"Subversion" / L"config", bytes).empty()) {
        bool within = false; // the section
        bool more   = false; // the next lines go on if they are indented
        for (const std::string& line : Split(bytes, "\r\n")) {
            if (line.front() == '#') {
                more = false;
            } else if (more && (line.front() == ' ' || line.front() == '\t')) {
                patterns += line;
            } else if (line.front() == '[') {
                within = line.starts_with("[miscellany]");
                more   = false;
            } else {
                const size_t equal = line.find_first_of("=:");
                const std::string name = line.substr(0, std::min(equal, line.find_last_not_of(" \t", equal - 1) + 1));
                more = within && equal != std::string::npos && _stricmp(name.c_str(), "global-ignores") == 0;
                patterns = more ? line.substr(equal + 1) : patterns;
            }
        }
    }
    std::vector<std::wstring> result;
    std::ranges::transform(Split(patterns, " \t\r\n\f\v"), std::back_inserter(result),
                           [](const std::string& pattern) { return FromUtf8(pattern); });
    return result;
}

/// Whether the name fits the pattern with *, ?, [a-z] and [!a-z], as Subversion compares them.
bool Matches(std::wstring_view pattern, std::wstring_view name)
{
    while (!pattern.empty()) {
        const wchar_t c = pattern.front();
        pattern.remove_prefix(1);
        if (c == L'*') {
            for (size_t i = 0; i <= name.size(); ++i) {
                if (Matches(pattern, name.substr(i))) {
                    return true;
                }
            }
            return false;
        }
        if (name.empty()) {
            return false;
        }
        const wchar_t present = name.front();
        name.remove_prefix(1);
        const size_t close = c == L'[' ? pattern.find(L']', pattern.starts_with(L'!') || pattern.starts_with(L'^') ? 2 : 1)
                                       : std::wstring_view::npos;
        if (close != std::wstring_view::npos) {
            std::wstring_view set = pattern.substr(0, close);
            pattern.remove_prefix(close + 1);
            const bool others = set.front() == L'!' || set.front() == L'^';
            set.remove_prefix(others ? 1 : 0);
            bool found = false;
            for (size_t i = 0; i < set.size(); ++i) {
                const bool range = i + 2 < set.size() && set[i + 1] == L'-';
                found = found || (present >= set[i] && present <= set[range ? i + 2 : i]);
                i += range ? 2 : 0;
            }
            if (found == others) {
                return false;
            }
            continue;
        }
        if (c == L'\\' && !pattern.empty()) { // the next character stands for itself
            if (present != pattern.front()) {
                return false;
            }
            pattern.remove_prefix(1);
        } else if (c != L'?' && c != present) {
            return false;
        }
    }
    return name.empty();
}

/// What the folders of a working copy tell to ignore.
class Ignores {
public:
    using Folders = std::unordered_map<std::wstring, const Node*>; ///< By path from the root in lower case.

    explicit Ignores(const Folders& folders) : folders_(folders), defaults_(DefaultPatterns()) {}

    /// @param path  Of something that is not versioned, from the root.
    bool Contains(const std::wstring& path)
    {
        const size_t slash = path.rfind(L'\\');
        const std::wstring name   = path.substr(slash == std::wstring::npos ? 0 : slash + 1);
        const std::wstring folder = ToLower(path.substr(0, slash == std::wstring::npos ? 0 : slash));
        const auto fits = [&name](const std::wstring& pattern) { return Matches(pattern, name); };
        if (std::ranges::any_of(defaults_, fits)) {
            return true;
        }
        const Patterns& own = Of(folder);
        if (std::ranges::any_of(own.here, fits)) {
            return true;
        }
        for (std::wstring above = folder;; above.resize(above.rfind(L'\\') == std::wstring::npos ? 0 : above.rfind(L'\\'))) {
            if (std::ranges::any_of(Of(above).below, fits)) {
                return true;
            }
            if (above.empty()) {
                return false;
            }
        }
    }

private:
    struct Patterns {
        std::vector<std::wstring> here;  ///< For what is in the folder.
        std::vector<std::wstring> below; ///< Also for what is further below.
    };

    const Patterns& Of(const std::wstring& folder)
    {
        const auto [place, added] = patterns_.try_emplace(folder);
        if (const auto node = folders_.find(folder); added && node != folders_.end()) {
            const auto read = [&node](const char* name, std::vector<std::wstring>& patterns) {
                std::ranges::transform(Split(PropertyIn(node->second->values, name), "\r\n"), std::back_inserter(patterns),
                                       [](const std::string& pattern) { return FromUtf8(pattern); });
            };
            read("svn:ignore", place->second.here);
            read("svn:global-ignores", place->second.below);
        }
        return place->second;
    }

    const Folders& folders_;
    std::vector<std::wstring> defaults_;
    std::unordered_map<std::wstring, Patterns> patterns_;
};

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
/// @param ignored  Whether ignored files are among the changes.
vc::WorkingCopy ReadCopy(const std::filesystem::path& root, const std::unordered_map<std::wstring, std::wstring>& wanted,
                         bool ignored, std::unordered_map<std::wstring, State>& keys,
                         std::vector<std::filesystem::path>& externals, ContentCache& cache, const std::stop_token& stop)
{
    vc::WorkingCopy copy{.root = root};
    Database database = ReadDatabase(root, stop);
    std::vector<Extra> extras = CheckFiles(root, database.nodes, cache, stop);
    if (stop.stop_requested()) {
        return copy;
    }
    for (const std::string& external : database.externals) {
        externals.push_back(root / std::filesystem::path(FromUtf8(external)).make_preferred());
    }
    const auto keyOf = [&root](const std::wstring& path) { return vc::Snapshot::KeyOf(root / path); };
    Ignores::Folders folders;
    std::unordered_set<std::wstring> versioned;
    std::unordered_set<std::wstring> hidden; // on the disk, but not checked, as they are deleted or in conflict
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
        if (node.state == State::Deleted || node.state == State::Conflicted) {
            hidden.insert(key);
        }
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
    for (const std::string& external : database.externals) {
        hidden.insert(ToLower(std::filesystem::path(FromUtf8(external)).make_preferred().native()));
    }
    Ignores ignores(folders);
    std::unordered_map<std::wstring, State> others; // what is not versioned, a folder as a whole
    for (Extra& extra : extras) {
        std::wstring key = ToLower(extra.path);
        if (hidden.contains(key) || (extra.folder && Roots::IsRoot(root / extra.path))) { // the latter is a copy of its own
            continue;
        }
        const State state = ignores.Contains(extra.path) ? State::Ignored : State::Unversioned;
        others.emplace(std::move(key), state);
        if (state == State::Unversioned || ignored) {
            copy.changes.push_back({std::move(extra.path), state, extra.folder});
        }
    }
    for (const auto& [key, path] : wanted) {
        if (versioned.contains(key)) {
            continue;
        }
        State& state = keys[keyOf(path)];
        state        = State::None;
        for (size_t end = key.find(L'\\');; end = key.find(L'\\', end + 1)) { // the topmost one that is not versioned
            const auto other = others.find(key.substr(0, end));
            if (other == others.end() && end != std::wstring::npos) {
                continue;
            }
            const bool itself = end == std::wstring::npos;
            if (other != others.end() && other->second == State::Unversioned &&
                (itself || (GetFileAttributesW(Extended(root / path).c_str()) != INVALID_FILE_ATTRIBUTES &&
                            !ignores.Contains(path)))) {
                state = State::Unversioned;
            }
            break;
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

vc::Snapshot ReadStatus(const std::vector<std::wstring>& files, const StatusOptions& options, ContentCache& cache,
                        const std::stop_token& stop)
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
    if (!options.root.empty()) { // even without a file in it
        if (const std::filesystem::path& root = roots.Of(options.root); !root.empty()) {
            copyAt(root);
        }
        const std::wstring folder = vc::Snapshot::KeyOf(options.root) + L'\\';
        std::erase_if(copies, [&folder](const Copy& copy) { // that Restrict() would drop
            const std::wstring root = vc::Snapshot::KeyOf(copy.root) + L'\\';
            return !root.starts_with(folder) && !folder.starts_with(root);
        });
        places.clear();
        for (size_t i = 0; i < copies.size(); ++i) {
            places.emplace(vc::Snapshot::KeyOf(copies[i].root), i);
        }
    }
    vc::Snapshot snapshot;
    for (size_t i = 0; i < copies.size() && !stop.stop_requested(); ++i) { // externals add more
        std::vector<std::filesystem::path> externals;
        const std::filesystem::path root = copies[i].root;
        try {
            snapshot.copies.push_back(ReadCopy(root, copies[i].wanted, options.ignored, snapshot.files, externals, cache, stop));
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
    if (!options.root.empty()) {
        snapshot.Restrict(options.root);
    }
    return snapshot;
}

bool InWorkingCopy(const std::filesystem::path& folder)
{
    return !Roots().Of(folder.lexically_normal()).empty();
}

namespace {

/// What the database has about one file or folder.
struct Entry {
    std::string checksum;
    std::string base;   ///< The properties in the repository, see Properties().
    std::string values; ///< The present ones.
};

/// Nothing if the repository does not have it at all.
std::optional<Entry> ReadEntry(sqlite::Database& database, const std::filesystem::path& root, const std::filesystem::path& path)
{
    std::string name = "'"; // as a string of SQL
    const size_t start = root.native().size() + (root.native().ends_with(L'\\') ? 0 : 1);
    for (const char c : ToUtf8(path.native().substr(std::min(start, path.native().size())))) {
        name += c == '\\' ? "/" : c == '\'' ? "''" : std::string(1, c);
    }
    name += "'";
    for (const char* const compare : {" = ", " COLLATE NOCASE = "}) { // the latter has to look at all of them
        const std::string where = std::string(" WHERE wc_id IN (SELECT id FROM wcroot) AND local_relpath") + compare + name;
        sqlite::Statement node(database, ("SELECT presence, checksum, properties FROM nodes" + where +
                                          " ORDER BY op_depth DESC LIMIT 1").c_str());
        if (!node.Next()) {
            continue;
        }
        if (node.Text(0) != "normal") {
            return std::nullopt;
        }
        Entry entry{std::string(node.Text(1)), std::string(node.Text(2)), std::string(node.Text(2))};
        sqlite::Statement actual(database, ("SELECT properties FROM actual_node" + where + " AND properties IS NOT NULL").c_str());
        if (actual.Next()) {
            entry.values = actual.Text(0);
        }
        return entry;
    }
    return std::nullopt;
}

/// Runs a program without a window and waits for it. Returns what it has written if it fails.
std::wstring RunHidden(std::wstring line)
{
    SECURITY_ATTRIBUTES inherited{sizeof(inherited), nullptr, TRUE};
    HANDLE pipe = nullptr;
    STARTUPINFOW startup{};
    startup.cb      = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    if (!CreatePipe(&pipe, &startup.hStdOutput, &inherited, 0)) {
        return std::format(L"There is no pipe (error {}).", GetLastError());
    }
    SetHandleInformation(pipe, HANDLE_FLAG_INHERIT, 0);
    startup.hStdError = startup.hStdOutput;
    PROCESS_INFORMATION process{};
    const bool started = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr,
                                        &startup, &process);
    const DWORD error  = GetLastError();
    CloseHandle(startup.hStdOutput);
    if (!started) {
        CloseHandle(pipe);
        return std::format(L"svn.exe cannot be started (error {}).", error);
    }
    std::string output;
    char buffer[1024];
    for (DWORD read = 0; ReadFile(pipe, buffer, sizeof(buffer), &read, nullptr) && read > 0;) {
        output.append(buffer, read);
    }
    CloseHandle(pipe);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    std::wstring text(output.size(), L'\0');
    text.resize(static_cast<size_t>(MultiByteToWideChar(CP_ACP, 0, output.data(), static_cast<int>(output.size()), text.data(),
                                                        static_cast<int>(text.size()))));
    return code == 0 ? std::wstring() : text.empty() ? std::format(L"svn.exe has failed ({}).", code) : text;
}

/// A file for the time that the object exists.
class TemporaryFile {
public:
    explicit TemporaryFile(const std::string& content)
    {
        wchar_t folder[MAX_PATH + 1]{};
        wchar_t name[MAX_PATH]{};
        if (GetTempPathW(ARRAYSIZE(folder), folder) == 0 || GetTempFileNameW(folder, L"cbp", 0, name) == 0) {
            return;
        }
        path_ = name;
        std::ofstream file(path_, std::ios::binary);
        file.write(content.data(), static_cast<std::streamsize>(content.size()));
        file.close();
        written_ = !file.fail();
    }
    ~TemporaryFile()
    {
        if (!path_.empty()) {
            DeleteFileW(path_.c_str());
        }
    }
    TemporaryFile(const TemporaryFile&) = delete;
    TemporaryFile& operator=(const TemporaryFile&) = delete;

    const std::filesystem::path& Path() const { return path_; }
    bool Written() const { return written_; }

private:
    std::filesystem::path path_;
    bool written_ = false;
};

} // namespace

std::optional<vc::Original> ReadOriginal(const std::filesystem::path& file, const std::stop_token& stop)
{
    const std::filesystem::path path = file.lexically_normal();
    Roots roots;
    const std::filesystem::path root = path.is_absolute() ? roots.Of(path.parent_path()) : std::filesystem::path();
    if (root.empty()) {
        return std::nullopt;
    }
    sqlite::Database database(root / L".svn" / L"wc.db", stop);
    const std::optional<Entry> entry = ReadEntry(database, root, path);
    if (!entry) {
        return std::nullopt;
    }
    const std::filesystem::path pristine = PristineOf(root, entry->checksum);
    std::string bytes;
    if (pristine.empty() || !ReadFileBytes(Extended(pristine), bytes).empty()) {
        return std::nullopt;
    }
    TextFile text = DecodeTextFile(bytes);
    // What the user has chosen may be only for the file as it is now, if it was saved with another encoding.
    if (const std::optional<UINT> chosen = ChosenCodePage(path);
        chosen && *chosen != CP_UTF8 && text.codePage == GetACP() && !text.byteOrderMark) {
        text = DecodeTextFile(std::move(bytes), *chosen);
    }
    if (!text.error.empty()) {
        return std::nullopt;
    }
    vc::Original original;
    original.normalize = [keywords = KeywordNames(PropertyIn(entry->values, "svn:keywords"))](std::string_view present) {
        return Plain(present, true, keywords);
    };
    original.text = original.normalize(text.text);
    return original;
}

// --- On a thread ---

void StatusReader::Start(std::vector<std::wstring> files, StatusOptions options, HWND window, UINT message)
{
    Cancel();
    files_   = std::move(files);
    options_ = std::move(options);
    thread_ = std::jthread([this, window, message, run = run_](std::stop_token stop) {
        try {
            snapshot_ = ReadStatus(files_, options_, cache_, stop);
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

std::wstring RevertProperties(const std::filesystem::path& path)
{
    const std::filesystem::path program = tortoise::Program().parent_path() / L"svn.exe";
    std::error_code error;
    if (!program.is_absolute() || !std::filesystem::exists(program, error)) {
        return L"This needs svn.exe. It comes with TortoiseSVN if \"command line client tools\" is chosen in its setup.";
    }
    std::vector<std::pair<std::string, std::string>> base;
    std::vector<std::pair<std::string, std::string>> present;
    try {
        Roots roots;
        const std::filesystem::path root = roots.Of(std::filesystem::is_directory(path, error) ? path : path.parent_path());
        if (root.empty()) {
            return path.native() + L" is in no working copy.";
        }
        sqlite::Database database(root / L".svn" / L"wc.db", {});
        const std::optional<Entry> entry = ReadEntry(database, root, path);
        if (!entry) {
            return path.native() + L" is not versioned.";
        }
        base    = Properties(entry->base);
        present = Properties(entry->values);
    } catch (const sqlite::Error& failed) {
        return failed.Message();
    }
    // The part after the last @ would be a revision.
    const std::wstring target = L" \"" + path.native() + (path.native().find(L'@') != std::wstring::npos ? L"@\"" : L"\"");
    const std::wstring start  = L"\"" + program.native() + L"\" --non-interactive ";
    for (const auto& [name, value] : present) {
        if (std::ranges::find(base, name, &std::pair<std::string, std::string>::first) == base.end()) {
            if (std::wstring failed = RunHidden(start + L"propdel \"" + FromUtf8(name) + L"\"" + target); !failed.empty()) {
                return failed;
            }
        }
    }
    for (const auto& property : base) {
        if (std::ranges::find(present, property) != present.end()) {
            continue;
        }
        const TemporaryFile file(property.second);
        if (!file.Written()) {
            return L"There is no temporary file for " + FromUtf8(property.first) + L".";
        }
        // Only the values of its own properties are texts for Subversion.
        const std::wstring encoding = property.first.starts_with("svn:") ? L"--encoding UTF-8 " : L"";
        if (std::wstring failed = RunHidden(start + L"propset --force " + encoding + L"-F \"" + file.Path().native() + L"\" \"" +
                                            FromUtf8(property.first) + L"\"" + target);
            !failed.empty()) {
            return failed;
        }
    }
    return {};
}

namespace configurator {

std::filesystem::path Program()
{
    for (const HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
        for (const DWORD view : {RRF_SUBKEY_WOW6464KEY, RRF_SUBKEY_WOW6432KEY}) {
            wchar_t path[MAX_PATH]{};
            DWORD size = sizeof(path);
            if (RegGetValueW(root, L"SOFTWARE\\VisualSVN\\VisualSVN Repository Configurator", L"RepoCfgPath",
                             RRF_RT_REG_SZ | view, nullptr, path, &size) == ERROR_SUCCESS &&
                GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) {
                return path;
            }
        }
    }
    return {};
}

std::wstring Run(const std::filesystem::path& folder, HWND window)
{
    std::wstring url;
    try {
        Roots roots;
        if (const std::filesystem::path root = roots.Of(folder); !root.empty()) {
            sqlite::Database database(root / L".svn" / L"wc.db", {});
            sqlite::Statement repository(database, "SELECT root FROM repository WHERE id = (SELECT repos_id FROM nodes "
                                                   "WHERE local_relpath = '' ORDER BY op_depth LIMIT 1)");
            url = repository.Next() ? FromUtf8(repository.Text(0)) : L"";
        }
    } catch (const sqlite::Error& failed) {
        return failed.Message();
    }
    if (!url.starts_with(L"http")) {
        return L"The Repository Configurator is only for repositories on a VisualSVN Server, with http or https.";
    }
    // As VisualSVN starts it.
    const std::wstring parameters = std::format(L"/hwnd {} \"{}\"", reinterpret_cast<uintptr_t>(window), url);
    const auto result = reinterpret_cast<INT_PTR>(
        ShellExecuteW(window, nullptr, Program().c_str(), parameters.c_str(), nullptr, SW_SHOWNORMAL));
    return result > 32 ? std::wstring() : std::format(L"The Repository Configurator cannot be started (error {}).", result);
}

} // namespace configurator

void OriginalReader::Start(std::vector<std::wstring> files, HWND window, UINT message)
{
    Cancel();
    files_  = std::move(files);
    thread_ = std::jthread([this, window, message, run = run_](std::stop_token stop) {
        for (const std::wstring& file : files_) {
            std::shared_ptr<const vc::Original>& original = originals_[file];
            try {
                if (std::optional<vc::Original> read = ReadOriginal(file, stop)) {
                    original = std::make_shared<const vc::Original>(*std::move(read));
                }
            } catch (const sqlite::Error&) { // the page with the changes tells
            } catch (const std::exception&) {
            }
        }
        PostMessageW(window, message, run, 0);
    });
}

void OriginalReader::Cancel()
{
    if (thread_.joinable()) {
        thread_.request_stop();
        thread_.join();
    }
    originals_.clear();
    ++run_;
}

bool OriginalReader::Take(WPARAM run, Originals& originals)
{
    if (run != run_ || !thread_.joinable()) {
        return false;
    }
    thread_.join();
    originals = std::exchange(originals_, {});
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
