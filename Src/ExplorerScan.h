#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <regex>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

/// The filter and the search of the explorer (ExplorerView), taken over from ClipWatch. They run on
/// a thread of their own.
///
/// The filter looks at the names of files and folders, the search at the lines of the text files
/// whose names pass the filter. ZIP archives count as folders. The folders .git, .svn and .hg,
/// binary files and links to folders are left out.
namespace ExplorerScan {

constexpr uint64_t kMaxSearchBytes = 32ull * 1024 * 1024; ///< Larger files are not searched.
constexpr size_t kMaxHits = 20000;                        ///< Limits, so that every scan has an end.
constexpr size_t kMaxMatches = 20000;
constexpr size_t kMaxMatchesPerFile = 1000;
constexpr size_t kMaxVisited = 1000000;

struct Query {
    std::vector<std::filesystem::path> roots; ///< Folders, archives or files.
    std::wstring names;                       ///< See NamePattern(); empty for all.
    bool namesRegex = false;
    bool namesMatchCase = false;
    std::wstring content;                     ///< Empty for no search.
    bool contentRegex = false;
    bool matchCase = false;
    bool wholeWord = false;
};

/// The filter as a regular expression: with wildcards as in Explorer, several separated by ";". One
/// without wildcards matches any name that contains it.
std::wstring NamePattern(const std::wstring& text, bool regex);

/// Compiles the expressions of the query; an empty one stays as it is. Returns false and the reason
/// if one is invalid.
bool Prepare(const Query& query, std::wregex& names, std::wregex& content, std::wstring& error);

/// A place that the search has found.
struct Match {
    size_t line = 0;   ///< From 0.
    size_t column = 0; ///< From 0, in UTF-16 units.
    size_t length = 0;
    std::wstring preview;    ///< The line around the match, without leading blanks.
    size_t previewStart = 0; ///< Of the match in the preview.
};

/// A file, a folder or an entry of an archive that matches.
struct Hit {
    static constexpr size_t kNone = static_cast<size_t>(-1);

    size_t root = 0;                 ///< Index into Query::roots.
    std::vector<std::wstring> parts; ///< The names from the root down to the item; empty for the root itself.
    size_t archivePart = kNone;      ///< Index into parts of the archive that the item is, or is in.
    bool folder = false;
    bool archive = false;            ///< The item is an archive itself.
    std::vector<Match> matches;      ///< Of the search.
    std::filesystem::path file;      ///< The item, or the archive that it is in.
    std::wstring entry;              ///< Its path in the archive.
};

struct Summary {
    size_t visited = 0;
    size_t searched = 0; ///< Files whose text was read.
    size_t hits = 0;
    size_t matches = 0;
    bool limited = false; ///< A limit was reached, so there may be more.
};

/// Gets the hits in batches, on the thread of the scan.
using Sink = std::function<void(std::vector<Hit>&& hits)>;

/// Returns when all roots are done or after a stop request.
Summary Run(const Query& query, std::stop_token stop, const Sink& sink);

} // namespace ExplorerScan
