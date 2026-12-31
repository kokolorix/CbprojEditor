#include "VersionControl.h"

#include <windows.h>

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>

#include "NamePattern.h"

namespace vc {

namespace {

/// The path from the folder; empty for that itself, and nothing if it is not in there. Both are keys.
std::optional<std::wstring> RelativeTo(const std::wstring& folder, const std::wstring& path)
{
    if (path == folder) {
        return std::wstring();
    }
    const std::wstring start = folder.ends_with(L'\\') ? folder : folder + L'\\';
    return path.starts_with(start) ? std::optional(path.substr(start.size())) : std::nullopt;
}

bool EqualNoCase(std::wstring_view a, std::wstring_view b)
{
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

} // namespace

State Combine(State a, State b)
{
    const auto unknown = [](State state) {
        return state == State::None || state == State::Ignored || state == State::Unversioned;
    };
    if (unknown(a) && unknown(b)) {
        return std::max(a, b);
    }
    const auto whole = [](State state) { // what the change of a part is for the whole
        return state >= State::Unversioned && state != State::Conflicted ? State::Modified : state;
    };
    return std::max(whole(a), whole(b));
}

const wchar_t* Text(State state)
{
    switch (state) {
    case State::Ignored:
        return L"ignored";
    case State::Normal:
        return L"unchanged";
    case State::Unversioned:
        return L"not versioned";
    case State::Added:
        return L"added";
    case State::Modified:
        return L"modified";
    case State::Replaced:
        return L"replaced";
    case State::Deleted:
        return L"deleted";
    case State::Missing:
        return L"missing";
    case State::Conflicted:
        return L"in conflict";
    default:
        return L"";
    }
}

std::wstring Snapshot::KeyOf(const std::filesystem::path& path)
{
    return ToLower(path.lexically_normal().native());
}

void Snapshot::Restrict(const std::filesystem::path& folder)
{
    const std::wstring key = KeyOf(folder);
    std::erase_if(files, [&key](const auto& file) { return !RelativeTo(key, KeyOf(file.first)); });
    std::vector<WorkingCopy> inside;
    for (WorkingCopy& copy : copies) {
        const std::wstring root = KeyOf(copy.root);
        if (RelativeTo(key, root)) {
            inside.push_back(std::move(copy));
            continue;
        }
        const std::optional<std::wstring> place = RelativeTo(root, key);
        if (!place || std::ranges::any_of(copies, [&](const WorkingCopy& other) { // the folder is in one that is nearer
                const std::wstring nearer = KeyOf(other.root);
                return &other != &copy && RelativeTo(root, nearer) && RelativeTo(nearer, key);
            })) {
            continue;
        }
        WorkingCopy part{.root = folder, .error = std::move(copy.error)};
        for (Change& change : copy.changes) {
            const std::wstring changed = ToLower(change.path);
            if (const std::optional<std::wstring> below = RelativeTo(*place, changed)) {
                change.path = change.path.substr(change.path.size() - below->size());
                part.changes.push_back(std::move(change));
            } else if (change.folder && change.state != State::Modified && RelativeTo(changed, *place)) {
                part.changes.push_back({L"", change.state, true}); // it is a part of what is added, for example
            }
        }
        inside.insert(inside.begin(), std::move(part));
    }
    copies = std::move(inside);
}

State Snapshot::Of(const std::wstring& path) const
{
    if (files.empty()) {
        return State::None;
    }
    const auto found = files.find(ToLower(path));
    return found == files.end() ? State::None : found->second;
}

State Snapshot::Guess(const std::filesystem::path& path) const
{
    if (const State state = Of(path.native()); state != State::None) {
        return state;
    }
    const WorkingCopy* copy = CopyOf(path);
    if (!copy || !copy->error.empty() || files.contains(KeyOf(path))) {
        return State::None;
    }
    const std::wstring from = RelativeTo(KeyOf(copy->root), KeyOf(path)).value_or(L"");
    const auto change = std::ranges::find_if(copy->changes, [&from](const Change& other) {
        const bool below = other.folder && (other.state == State::Unversioned || other.state == State::Ignored);
        if (from.size() < other.path.size() || !EqualNoCase({from.data(), other.path.size()}, other.path)) {
            return false;
        }
        return from.size() == other.path.size() || (below && (other.path.empty() || from[other.path.size()] == L'\\'));
    });
    return change == copy->changes.end() ? State::Normal : change->state;
}

const WorkingCopy* Snapshot::CopyOf(const std::filesystem::path& path) const
{
    const std::wstring key = KeyOf(path);
    const WorkingCopy* found = nullptr;
    for (const WorkingCopy& copy : copies) { // one may be within another one
        if (RelativeTo(KeyOf(copy.root), key) && (!found || copy.root.native().size() > found->root.native().size())) {
            found = &copy;
        }
    }
    return found;
}

} // namespace vc
