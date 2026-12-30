#include "ExplorerScan.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cwchar>
#include <iterator>
#include <utility>

#include "TextFile.h"
#include "ZipArchive.h"

namespace fs = std::filesystem;

namespace {

/// Hits are handed over in batches of this size, or after this time.
constexpr size_t kBatchSize = 200;
constexpr auto kBatchTime = std::chrono::milliseconds(150);

/// Characters of a line shown around a match.
constexpr size_t kPreviewBefore = 40;
constexpr size_t kPreviewLength = 200;

/// Lines longer than this are searched only in their first part: std::regex recurses.
constexpr size_t kMaxLineLength = 64 * 1024;

bool Skipped(const std::wstring& folder)
{
    return folder == L".git" || folder == L".svn" || folder == L".hg";
}

bool LessName(const std::wstring& a, const std::wstring& b)
{
    const int result =
        CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE);
    if (result != CSTR_EQUAL) {
        return result == CSTR_LESS_THAN;
    }
    return a < b;
}

/// The text with the characters that mean something in ECMAScript escaped.
std::wstring Escape(std::wstring_view text)
{
    std::wstring escaped;
    for (const wchar_t c : text) {
        if (std::wcschr(L"\\^$.|?*+()[]{}/", c) != nullptr && c != L'\0') {
            escaped += L'\\';
        }
        escaped += c;
    }
    return escaped;
}

/// Searches line by line until a stop request. The total counts the matches beyond the limit as well.
std::vector<ExplorerScan::Match> SearchText(std::wstring_view text, const std::wregex& regex, size_t limit,
                                            const std::stop_token& stop, size_t& total)
{
    std::vector<ExplorerScan::Match> matches;
    total = 0;
    size_t line = 0;
    size_t start = 0;
    while (start <= text.size() && !stop.stop_requested()) {
        const size_t end = std::min(text.find_first_of(L"\r\n", start), text.size());
        const std::wstring_view current = text.substr(start, std::min(end - start, kMaxLineLength));
        try {
            using Iterator = std::regex_iterator<std::wstring_view::const_iterator>;
            for (Iterator it(current.begin(), current.end(), regex), last; it != last; ++it) {
                const size_t column = static_cast<size_t>(it->position(0));
                const size_t length = static_cast<size_t>(it->length(0));
                if (length == 0) {
                    continue; // e.g. ^ or a*: nothing to show
                }
                ++total;
                if (matches.size() >= limit) {
                    continue;
                }
                ExplorerScan::Match match;
                match.line = line;
                match.column = column;
                match.length = length;

                // The preview: some context before, leading blanks dropped.
                size_t from = column > kPreviewBefore ? column - kPreviewBefore : 0;
                while (from < column && (current[from] == L' ' || current[from] == L'\t')) {
                    ++from;
                }
                match.preview = std::wstring(current.substr(from, kPreviewLength));
                for (wchar_t& c : match.preview) {
                    if (c == L'\t') {
                        c = L' ';
                    }
                }
                match.previewStart = column - from;
                if (current.find_first_not_of(L" \t") < from) { // more than blanks is left out
                    match.preview.insert(0, L"…"); // ellipsis
                    ++match.previewStart;
                }
                matches.push_back(std::move(match));
            }
        } catch (const std::regex_error&) {
            // Too complex for this line (error_complexity, error_stack): go on with the next.
        }
        ++line;
        start = end + (text.substr(end, 2) == L"\r\n" ? 2 : 1);
    }
    return matches;
}

struct Walker {
    const ExplorerScan::Query& query;
    std::stop_token stop;
    const ExplorerScan::Sink& sink;
    ExplorerScan::Summary summary;
    std::wregex names;
    std::wregex content;
    bool hasNames = false;
    bool hasContent = false;
    std::vector<ExplorerScan::Hit> batch;
    std::chrono::steady_clock::time_point lastFlush = std::chrono::steady_clock::now();

    bool Stopped()
    {
        if (stop.stop_requested()) {
            return true;
        }
        if (summary.visited >= ExplorerScan::kMaxVisited || summary.matches >= ExplorerScan::kMaxMatches ||
            summary.hits >= ExplorerScan::kMaxHits) {
            summary.limited = true;
            return true;
        }
        return false;
    }

    void Flush(bool force)
    {
        const auto now = std::chrono::steady_clock::now();
        if (!batch.empty() && (force || batch.size() >= kBatchSize || now - lastFlush >= kBatchTime)) {
            sink(std::move(batch));
            batch.clear();
            lastFlush = now;
        }
    }

    void Report(ExplorerScan::Hit&& hit)
    {
        ++summary.hits;
        batch.push_back(std::move(hit));
        Flush(false);
    }

    bool NameMatches(const std::wstring& name) const
    {
        if (!hasNames) {
            return true;
        }
        try {
            return std::regex_search(name, names);
        } catch (const std::regex_error&) {
            return false;
        }
    }

    /// Applies the filter to the name, and the search to the text, which is read only for that.
    template <typename ReadText>
    void Consider(ExplorerScan::Hit&& hit, const std::wstring& name, bool searchable, ReadText&& read)
    {
        if (!NameMatches(name)) {
            return;
        }
        if (!hasContent) {
            Report(std::move(hit));
            return;
        }
        if (!searchable) {
            return;
        }
        const TextFile file = read();
        if (!file.error.empty()) {
            return;
        }
        ++summary.searched;
        size_t total = 0;
        const size_t room = ExplorerScan::kMaxMatches - std::min(summary.matches, ExplorerScan::kMaxMatches);
        hit.matches =
            SearchText(FromUtf8(file.text), content, std::min(room, ExplorerScan::kMaxMatchesPerFile), stop, total);
        summary.matches += total;
        if (total > hit.matches.size()) {
            summary.limited = true;
        }
        if (!hit.matches.empty()) {
            Report(std::move(hit));
        }
    }

    void VisitArchive(size_t root, const std::vector<std::wstring>& parts, const fs::path& archive)
    {
        const Zip::Directory directory = Zip::ReadDirectory(archive, stop);
        const Zip::Tree tree = Zip::BuildTree(directory);
        const size_t archivePart = parts.empty() ? ExplorerScan::Hit::kNone : parts.size() - 1;

        // Depth first in the order of the tree, as the explorer shows it.
        struct Pending {
            int node;
            std::vector<std::wstring> parts;
        };
        std::vector<Pending> stack;
        const Zip::Tree::Node& top = tree.nodes.front();
        for (auto it = top.children.rbegin(); it != top.children.rend(); ++it) {
            stack.push_back({*it, parts});
        }
        while (!stack.empty() && !Stopped()) {
            Pending current = std::move(stack.back());
            stack.pop_back();
            const Zip::Tree::Node& node = tree.nodes[static_cast<size_t>(current.node)];
            ++summary.visited;
            current.parts.push_back(node.name);

            ExplorerScan::Hit hit;
            hit.root = root;
            hit.parts = current.parts;
            hit.archivePart = archivePart;
            hit.folder = node.folder;
            hit.file = archive;
            hit.entry = node.path;
            if (node.folder) {
                if (!hasContent && NameMatches(node.name)) {
                    Report(std::move(hit));
                }
                for (auto it = node.children.rbegin(); it != node.children.rend(); ++it) {
                    stack.push_back({*it, current.parts});
                }
                continue;
            }
            const Zip::Entry& entry = directory.entries[static_cast<size_t>(node.entry)];
            Consider(std::move(hit), node.name, entry.Readable() && entry.size <= ExplorerScan::kMaxSearchBytes,
                     [&] {
                         std::vector<uint8_t> data;
                         TextFile file;
                         if (Zip::Read(archive, directory, entry, ExplorerScan::kMaxSearchBytes, data, file.error)) {
                             file = DecodeTextFile({data.begin(), data.end()});
                         }
                         return file;
                     });
        }
    }

    void VisitFile(size_t root, const std::vector<std::wstring>& parts, const fs::path& path)
    {
        ++summary.visited;
        const bool archive = Zip::HasArchiveExtension(path);
        std::error_code error;
        const uint64_t size = hasContent ? fs::file_size(path, error) : 0; // it takes time and only the search needs it

        ExplorerScan::Hit hit;
        hit.root = root;
        hit.parts = parts;
        hit.file = path;
        hit.archive = archive;
        hit.archivePart = archive && !parts.empty() ? parts.size() - 1 : ExplorerScan::Hit::kNone;
        const std::wstring name = path.filename().wstring();
        Consider(std::move(hit), name, !error && size <= ExplorerScan::kMaxSearchBytes,
                 [&] { return ReadTextFile(path); });
        if (archive && !Stopped()) {
            VisitArchive(root, parts, path);
        }
    }

    void VisitFolder(size_t root, const std::vector<std::wstring>& parts, const fs::path& folder)
    {
        std::vector<std::pair<std::wstring, bool>> children; // name, folder
        std::error_code error;
        for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, error), end;
             !error && it != end; it.increment(error)) {
            std::error_code typeError;
            const bool link = it->is_symlink(typeError);
            const bool directory = !link && it->is_directory(typeError);
            if (link && fs::is_directory(it->path(), typeError)) {
                continue; // not followed: it could lead in a circle
            }
            children.emplace_back(it->path().filename().wstring(), directory);
            if (stop.stop_requested()) {
                return;
            }
        }
        std::sort(children.begin(), children.end(), [](const auto& a, const auto& b) {
            if (a.second != b.second) {
                return a.second;
            }
            return LessName(a.first, b.first);
        });
        for (const auto& [name, directory] : children) {
            if (Stopped()) {
                return;
            }
            std::vector<std::wstring> childParts = parts;
            childParts.push_back(name);
            const fs::path path = folder / name;
            if (!directory) {
                VisitFile(root, childParts, path);
                continue;
            }
            if (Skipped(name)) {
                continue;
            }
            ++summary.visited;
            if (!hasContent && NameMatches(name)) {
                ExplorerScan::Hit hit;
                hit.root = root;
                hit.parts = childParts;
                hit.folder = true;
                hit.file = path;
                Report(std::move(hit));
            }
            VisitFolder(root, childParts, path);
        }
    }
};

} // namespace

namespace ExplorerScan {

bool Compile(const std::wstring& pattern, bool matchCase, std::wregex& regex, std::wstring& error)
{
    try {
        auto flags = std::regex_constants::ECMAScript | std::regex_constants::optimize;
        if (!matchCase) {
            flags |= std::regex_constants::icase;
        }
        regex.assign(pattern, flags);
        return true;
    } catch (const std::regex_error& problem) {
        const std::string what = problem.what();
        error = L"Invalid regular expression: " + std::wstring(what.begin(), what.end());
        return false;
    }
}

std::wstring NamePattern(const std::wstring& text, bool regex)
{
    if (regex) {
        return text;
    }
    std::wstring pattern;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t end = std::min(text.find(L';', start), text.size());
        std::wstring_view part(text.data() + start, end - start);
        while (!part.empty() && part.front() == L' ') {
            part.remove_prefix(1);
        }
        while (!part.empty() && part.back() == L' ') {
            part.remove_suffix(1);
        }
        if (!part.empty()) {
            const bool wild = part.find_first_of(L"*?") != std::wstring_view::npos;
            std::wstring alternative = wild ? L"^" : L"";
            for (const wchar_t c : part) {
                if (c == L'*') {
                    alternative += L".*";
                } else if (c == L'?') {
                    alternative += L'.';
                } else {
                    alternative += Escape(std::wstring_view(&c, 1));
                }
            }
            if (wild) {
                alternative += L'$';
            }
            pattern += (pattern.empty() ? L"" : L"|") + alternative;
        }
        start = end + 1;
    }
    return pattern;
}

std::wstring TextPattern(const std::wstring& text, bool regex, bool wholeWord)
{
    if (text.empty()) {
        return text;
    }
    const std::wstring pattern = regex ? text : Escape(text);
    return wholeWord ? L"\\b(?:" + pattern + L")\\b" : pattern;
}

bool Prepare(const Query& query, std::wregex& names, std::wregex& content, std::wstring& error)
{
    const std::wstring namePattern = NamePattern(query.names, query.namesRegex);
    const std::wstring textPattern = TextPattern(query.content, query.contentRegex, query.wholeWord);
    if (!namePattern.empty() && !Compile(namePattern, query.namesMatchCase, names, error)) {
        return false;
    }
    if (!textPattern.empty() && !Compile(textPattern, query.matchCase, content, error)) {
        return false;
    }
    return true;
}

Summary Run(const Query& query, std::stop_token stop, const Sink& sink)
{
    Walker walker{query, stop, sink, {}, {}, {}, false, false, {}};
    std::wstring error;
    if (!Prepare(query, walker.names, walker.content, error)) {
        return walker.summary;
    }
    walker.hasNames = !NamePattern(query.names, query.namesRegex).empty();
    walker.hasContent = !query.content.empty();
    if (!walker.hasNames && !walker.hasContent) {
        return walker.summary;
    }
    for (size_t root = 0; root < query.roots.size() && !walker.Stopped(); ++root) {
        const fs::path& path = query.roots[root];
        std::error_code typeError;
        if (fs::is_directory(path, typeError)) {
            walker.VisitFolder(root, {}, path);
        } else if (fs::exists(path, typeError)) {
            walker.VisitFile(root, {}, path);
        }
    }
    walker.Flush(true);
    return walker.summary;
}

} // namespace ExplorerScan
