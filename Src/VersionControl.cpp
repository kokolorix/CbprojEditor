#include "VersionControl.h"

#include <algorithm>

#include "NamePattern.h"

namespace vc {

State Combine(State a, State b)
{
    const auto unknown = [](State state) { return state == State::None || state == State::Unversioned; };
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
    const std::wstring key = KeyOf(path);
    const auto change = std::ranges::find_if(copy->changes, [&](const Change& other) {
        const std::wstring changed = KeyOf(copy->root / other.path);
        return changed == key || (other.state == State::Unversioned && other.folder && key.starts_with(changed + L'\\'));
    });
    return change == copy->changes.end() ? State::Normal : change->state;
}

const WorkingCopy* Snapshot::CopyOf(const std::filesystem::path& path) const
{
    const std::wstring key = KeyOf(path);
    const WorkingCopy* found = nullptr;
    for (const WorkingCopy& copy : copies) { // one may be within another one
        std::wstring root = KeyOf(copy.root);
        const bool inside = key == root || key.starts_with(root.ends_with(L'\\') ? root : root + L'\\');
        if (inside && (!found || copy.root.native().size() > found->root.native().size())) {
            found = &copy;
        }
    }
    return found;
}

} // namespace vc
