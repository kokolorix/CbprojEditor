#include "SavedSearches.h"

#include <windows.h>
#include <shlwapi.h>

#include <algorithm>
#include <chrono>
#include <cwchar>
#include <format>
#include <iterator>
#include <optional>
#include <system_error>
#include <utility>

#include "Project.h"
#include "TextFile.h"
#include "Xml.h"

#pragma comment(lib, "shlwapi.lib")

namespace {

constexpr wchar_t kRoot[]     = L"CbprojEditor";
constexpr wchar_t kProjects[] = L"projects";
constexpr int kOldDays        = 6; // Everything before that is in one group.

/// The switches with their names in the file and in the details.
struct Option {
    bool SearchParameters::*value;
    const wchar_t* name;
    const wchar_t* text;
};
constexpr Option kNameOptions[]{{&SearchParameters::namesMatchCase, L"FilesMatchCase", L"match case"},
                                {&SearchParameters::namesRegex, L"FilesRegex", L"regular expression"},
                                {&SearchParameters::flat, L"Flat", L"without folders"}};
constexpr Option kTextOptions[]{{&SearchParameters::matchCase, L"MatchCase", L"match case"},
                                {&SearchParameters::wholeWord, L"WholeWord", L"whole word"},
                                {&SearchParameters::contentRegex, L"Regex", L"regular expression"}};
constexpr Option kProjectOptions[]{{&SearchParameters::contents, L"Contents", L"file contents"},
                                   {&SearchParameters::references, L"Requires", L"Requires"}};

/// Without characters that XML does not have.
std::wstring FileText(std::wstring text)
{
    std::erase_if(text, [](wchar_t c) { return c < L' ' && c != L'\t'; });
    return text;
}

xml::Node MakeNode(const wchar_t* name, const std::wstring& text = {})
{
    xml::Node node;
    node.name = name;
    node.text = FileText(text);
    return node;
}

xml::Node MakeSearch(const SearchParameters& search)
{
    xml::Node node = MakeNode(L"Search");
    const auto write = [&node, &search](const auto& options) {
        for (const Option& option : options) {
            node.attributes.emplace_back(option.name, search.*option.value ? L"true" : L"false");
        }
    };
    node.attributes.emplace_back(L"In", search.filesystem ? L"filesystem" : kProjects);
    if (search.filesystem) {
        write(kNameOptions);
        write(kTextOptions);
    } else {
        write(kProjectOptions);
    }
    // Elements, since a tab in an attribute would become a space.
    if (!search.names.empty()) {
        node.children.push_back(MakeNode(L"Files", search.names));
    }
    if (!search.content.empty()) {
        node.children.push_back(MakeNode(L"Text", search.content));
    }
    for (const std::filesystem::path& folder : search.folders) {
        node.children.push_back(MakeNode(L"Root", folder.native()));
    }
    return node;
}

SearchParameters ReadSearch(const xml::Node& node)
{
    SearchParameters search;
    const auto read = [&node, &search](const auto& options) {
        for (const Option& option : options) {
            if (const std::wstring_view value = node.Attribute(option.name); !value.empty()) {
                search.*option.value = EqualNoCase(value, L"true");
            }
        }
    };
    search.filesystem = !EqualNoCase(node.Attribute(L"In"), kProjects);
    search.names      = node.ChildText(L"Files");
    if (!search.filesystem) {
        read(kProjectOptions);
        return search;
    }
    read(kNameOptions);
    read(kTextOptions);
    search.content = node.ChildText(L"Text");
    for (const xml::Node& child : node.children) {
        if (child.name == L"Root" && !child.text.empty()) {
            search.folders.emplace_back(child.text);
        }
    }
    return search;
}

void Sort(std::vector<SearchEntry>& entries)
{
    std::ranges::stable_sort(entries, [](const SearchEntry& a, const SearchEntry& b) {
        return a.folder != b.folder ? a.folder : StrCmpLogicalW(a.name.c_str(), b.name.c_str()) < 0;
    });
}

void WriteEntries(const std::vector<SearchEntry>& entries, xml::Node& parent)
{
    for (const SearchEntry& entry : entries) {
        xml::Node node = entry.folder ? MakeNode(L"Folder") : MakeSearch(entry.search);
        node.attributes.emplace(node.attributes.begin(), L"Name", FileText(entry.name));
        if (entry.folder) {
            WriteEntries(entry.children, node);
        }
        parent.children.push_back(std::move(node));
    }
}

std::vector<SearchEntry> ReadEntries(const xml::Node& parent)
{
    std::vector<SearchEntry> entries;
    for (const xml::Node& node : parent.children) {
        SearchEntry entry;
        entry.name = node.Attribute(L"Name");
        if (node.name == L"Folder") {
            entry.folder   = true;
            entry.children = ReadEntries(node);
        } else if (node.name == L"Search") {
            entry.search = ReadSearch(node);
            if (entry.name.empty()) {
                entry.name = SearchTitle(entry.search);
            }
        } else {
            continue;
        }
        entries.push_back(std::move(entry));
    }
    Sort(entries); // it may have been edited by hand
    return entries;
}

/// Works for a constant entry as well. The folder that holds the entry with the ID, or null.
template <typename Entry>
Entry* ParentOf(Entry& folder, unsigned id)
{
    for (auto& child : folder.children) {
        if (child.id == id) {
            return &folder;
        }
        if (Entry* parent = ParentOf<Entry>(child, id)) {
            return parent;
        }
    }
    return nullptr;
}

template <typename Entry>
Entry* FindBelow(Entry& root, unsigned id)
{
    if (root.id == id) {
        return &root;
    }
    Entry* parent = ParentOf<Entry>(root, id);
    return parent ? &*std::ranges::find(parent->children, id, &SearchEntry::id) : nullptr;
}

bool Contains(const SearchEntry& folder, const SearchParameters& search)
{
    return std::ranges::any_of(folder.children, [&search](const SearchEntry& entry) {
        return entry.folder ? Contains(entry, search) : entry.search == search;
    });
}

/// Folders are the same by their name, searches by name and parameters, or else by one that has only other parameters.
void TakeIds(SearchEntry& folder, const SearchEntry& before)
{
    folder.id = before.id;
    std::vector<const SearchEntry*> old;
    std::ranges::transform(before.children, std::back_inserter(old), [](const SearchEntry& entry) { return &entry; });
    std::vector<SearchEntry*> open;
    std::ranges::transform(folder.children, std::back_inserter(open), [](SearchEntry& entry) { return &entry; });
    for (const bool exact : {true, false}) {
        std::erase_if(open, [&old, exact](SearchEntry* entry) {
            const auto found = std::ranges::find_if(old, [entry, exact](const SearchEntry* other) {
                return other->folder == entry->folder && other->name == entry->name &&
                       (!exact || other->search == entry->search);
            });
            if (found == old.end()) {
                return false;
            }
            TakeIds(*entry, **found);
            old.erase(found); // each one only once
            return true;
        });
    }
}

std::optional<std::chrono::sys_days> DayOf(std::wstring_view time)
{
    int year       = 0;
    unsigned month = 0;
    unsigned day   = 0;
    if (swscanf_s(std::wstring(time).c_str(), L"%d-%u-%u", &year, &month, &day) != 3) {
        return std::nullopt;
    }
    const std::chrono::year_month_day date{std::chrono::year(year), std::chrono::month(month), std::chrono::day(day)};
    return date.ok() ? std::optional<std::chrono::sys_days>(date) : std::nullopt;
}

/// The options that are on, in brackets.
template <size_t size>
std::wstring OptionText(const SearchParameters& search, const Option (&options)[size])
{
    std::wstring text;
    for (const Option& option : options) {
        if (search.*option.value) {
            text += (text.empty() ? L" (" : L", ") + std::wstring(option.text);
        }
    }
    return text.empty() ? text : text + L")";
}

} // namespace

std::wstring SearchTitle(const SearchParameters& search)
{
    std::wstring title = search.names;
    if (!search.content.empty()) {
        title = L"\"" + search.content + L"\"" + (search.names.empty() ? L"" : L" in " + search.names);
    }
    if (search.folders.size() == 1) {
        const std::filesystem::path& folder = search.folders.front();
        title += L" - " + (folder.has_filename() ? folder.filename() : folder).wstring();
    } else if (!search.folders.empty()) {
        title += std::format(L" - {} folders", search.folders.size());
    }
    return title;
}

std::wstring SearchDetails(const SearchParameters& search)
{
    if (!search.filesystem) {
        return L"Projects: " + search.names + OptionText(search, kProjectOptions);
    }
    std::wstring text;
    if (!search.names.empty()) {
        text += L"Files: " + search.names + OptionText(search, kNameOptions) + L"\r\n";
    }
    if (!search.content.empty()) {
        text += L"Text: " + search.content + OptionText(search, kTextOptions) + L"\r\n";
    }
    if (search.folders.empty()) {
        return text + L"In the folders of the open projects";
    }
    text += L"In ";
    for (const std::filesystem::path& folder : search.folders) {
        text += (&folder == &search.folders.front() ? L"" : L"\r\n") + folder.wstring();
    }
    return text;
}

std::wstring SearchDay(std::wstring_view time, std::wstring_view today)
{
    const auto day = DayOf(time);
    const auto now = DayOf(today);
    const auto ago = day && now ? (*now - *day).count() : kOldDays + 1;
    return ago <= 0          ? L"Today"
           : ago == 1        ? L"Yesterday"
           : ago <= kOldDays ? std::format(L"{} days ago", ago)
                             : std::format(L"More than {} days ago", kOldDays);
}

unsigned SearchEntry::NewId()
{
    static unsigned last = 0; // only the thread of the window makes entries
    return ++last;
}

SavedSearches SavedSearches::Read(const std::filesystem::path& file)
{
    SavedSearches searches;
    std::error_code error;
    if (!std::filesystem::exists(file, error)) {
        return searches;
    }
    const xml::Node root = xml::Load(file, xml::Space::Keep); // a text may begin with a space
    if (root.name != kRoot) {
        throw xml::Error(L"The file is not one of CbprojEditor.");
    }
    if (const xml::Node* recent = root.Child(L"AutoSaved")) {
        for (const xml::Node& node : recent->children) {
            if (node.name == L"Search") {
                searches.recent_.push_back({std::wstring(node.Attribute(L"Time")), ReadSearch(node)});
            }
        }
    }
    if (const xml::Node* saved = root.Child(L"Saved")) {
        searches.root_.children = ReadEntries(*saved);
    }
    return searches;
}

std::wstring SavedSearches::Write(const std::filesystem::path& file) const
{
    xml::Node root   = MakeNode(kRoot);
    xml::Node recent = MakeNode(L"AutoSaved");
    for (const RecentSearch& search : recent_) {
        xml::Node node = MakeSearch(search.search);
        node.attributes.emplace(node.attributes.begin(), L"Time", FileText(search.time));
        recent.children.push_back(std::move(node));
    }
    xml::Node saved = MakeNode(L"Saved");
    WriteEntries(root_.children, saved);
    root.children = {std::move(recent), std::move(saved)};
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    return WriteFileBytes(file, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n" + xml::Write(root));
}

void SavedSearches::KeepIds(const SavedSearches& before)
{
    TakeIds(root_, before.root_);
    for (RecentSearch& recent : recent_) { // there each search is only once
        const auto found = std::ranges::find(before.recent_, recent.search, &RecentSearch::search);
        if (found != before.recent_.end()) {
            recent.id = found->id;
        }
    }
}

const SearchEntry* SavedSearches::Find(unsigned id) const
{
    return FindBelow(root_, id);
}

const RecentSearch* SavedSearches::FindRecent(unsigned id) const
{
    const auto found = std::ranges::find(recent_, id, &RecentSearch::id);
    return found == recent_.end() ? nullptr : &*found;
}

const SearchEntry& SavedSearches::FolderOf(unsigned id) const
{
    if (const SearchEntry* entry = Find(id); entry && entry->folder) {
        return *entry;
    }
    const SearchEntry* parent = ParentOf(root_, id);
    return parent ? *parent : root_;
}

unsigned SavedSearches::Add(SearchEntry entry, unsigned folder)
{
    const unsigned id = entry.id;
    if (!entry.folder) { // it is no longer one of the others
        std::erase_if(recent_, [&entry](const RecentSearch& recent) { return recent.search == entry.search; });
    }
    SearchEntry* target = FindBelow(root_, folder);
    if (!target || !target->folder) {
        target = &root_;
    }
    target->children.push_back(std::move(entry));
    Sort(target->children);
    return id;
}

bool SavedSearches::Rename(unsigned id, const std::wstring& name)
{
    SearchEntry* parent = ParentOf(root_, id);
    if (!parent) {
        return false;
    }
    std::ranges::find(parent->children, id, &SearchEntry::id)->name = name;
    Sort(parent->children);
    return true;
}

bool SavedSearches::Replace(unsigned id, const SearchParameters& search)
{
    SearchEntry* entry = FindBelow(root_, id);
    if (!entry || entry->folder) {
        return false;
    }
    if (entry->name == SearchTitle(entry->search)) { // the user has given it no name
        entry->name = SearchTitle(search);
    }
    entry->search = search;
    Sort(ParentOf(root_, id)->children);
    return true;
}

bool SavedSearches::Remove(unsigned id)
{
    SearchEntry* parent = ParentOf(root_, id);
    return (parent ? std::erase_if(parent->children, [id](const SearchEntry& entry) { return entry.id == id; })
                   : std::erase_if(recent_, [id](const RecentSearch& recent) { return recent.id == id; })) > 0;
}

bool SavedSearches::CanMove(unsigned id, unsigned folder) const
{
    const SearchEntry* parent = ParentOf(root_, id);
    const SearchEntry* target = Find(folder);
    return parent && target && target->folder && parent != target && !FindBelow(*Find(id), folder);
}

bool SavedSearches::Move(unsigned id, unsigned folder)
{
    if (!CanMove(id, folder)) {
        return false;
    }
    std::vector<SearchEntry>& from = ParentOf(root_, id)->children;
    const auto found  = std::ranges::find(from, id, &SearchEntry::id);
    SearchEntry entry = std::move(*found);
    from.erase(found);
    Add(std::move(entry), folder);
    return true;
}

bool SavedSearches::AddRecent(const SearchParameters& search, const std::wstring& time)
{
    if (search.Empty() || Contains(root_, search)) {
        return false;
    }
    std::erase_if(recent_, [&search](const RecentSearch& recent) { return recent.search == search; });
    recent_.insert(recent_.begin(), {time, search});
    recent_.resize(std::min(recent_.size(), kMaxRecent));
    return true;
}
