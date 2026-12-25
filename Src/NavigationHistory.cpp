#include "NavigationHistory.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <format>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

#include "Project.h"
#include "TextFile.h"

namespace {

constexpr size_t kNearLines = 10;  // up to here it is the same place
constexpr size_t kMaxTrail  = 1000;
constexpr size_t kMaxGroups = 200; // whose last place is kept
constexpr DWORD kLockTime   = 2000; // ms

using Visits = std::vector<Visited>;

bool Same(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return EqualNoCase(a.native(), b.native());
}

size_t LineOf(const Place& place)
{
    return place.position ? place.position->line : 0;
}

/// Whether going from one to the other is no jump. The page on the left does not matter.
bool Near(const Place& a, const Place& b)
{
    if (!Same(a.file, b.file) || a.designer != b.designer) {
        return false;
    }
    const auto [low, high] = std::minmax({LineOf(a), LineOf(b)});
    return a.designer.value_or(false) || high - low <= kNearLines;
}

bool SameEntry(const Visited& a, const Visited& b)
{
    return Same(a.place.group, b.place.group) && Near(a.place, b.place);
}

bool SameGroup(const Visited& a, const Visited& b)
{
    return Same(a.place.group, b.place.group);
}

/// Keeps two instances from writing at the same time.
class Lock {
public:
    Lock() : mutex_(CreateMutexW(nullptr, FALSE, L"Local\\CbprojEditor.NavigationHistory"))
    {
        const DWORD result = mutex_ ? WaitForSingleObject(mutex_, kLockTime) : WAIT_FAILED;
        owned_ = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }
    ~Lock()
    {
        if (owned_) {
            ReleaseMutex(mutex_);
        }
        if (mutex_) {
            CloseHandle(mutex_);
        }
    }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;

private:
    HANDLE mutex_;
    bool owned_ = false;
};

// --- The files ---

std::string Line(const Visited& visit)
{
    const Place& place = visit.place;
    const TextPosition position = place.position.value_or(TextPosition{});
    return std::format("{}\t{}\t{}\t{}\t{}\t{}\t{}\t{}\n", visit.time,
                       !place.designer ? "-" : *place.designer ? "design" : "text",
                       place.filesystem ? "filesystem" : "projects", position.line + 1, position.column + 1,
                       ToUtf8(place.group.native()), ToUtf8(place.project.native()), ToUtf8(place.file.native()));
}

template <typename T>
bool ReadNumber(std::string_view text, T& number)
{
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    return error == std::errc() && end == text.data() + text.size();
}

std::optional<Visited> ReadLine(std::string_view line)
{
    std::array<std::string_view, 8> fields;
    for (size_t i = 0; i < fields.size(); ++i) {
        const size_t tab = line.find('\t');
        if ((tab == std::string_view::npos) != (i + 1 == fields.size())) {
            return std::nullopt;
        }
        fields[i] = line.substr(0, tab);
        line.remove_prefix(tab == std::string_view::npos ? line.size() : tab + 1);
    }
    Visited visit;
    TextPosition position;
    if (!ReadNumber(fields[0], visit.time) || !ReadNumber(fields[3], position.line) || position.line == 0 ||
        !ReadNumber(fields[4], position.column) || position.column == 0 || fields[7].empty()) {
        return std::nullopt;
    }
    --position.line;
    --position.column;
    visit.place.position   = position;
    visit.place.designer   = fields[1] == "-" ? std::nullopt : std::optional(fields[1] == "design");
    visit.place.filesystem = fields[2] == "filesystem";
    visit.place.group      = FromUtf8(fields[5]);
    visit.place.project    = FromUtf8(fields[6]);
    visit.place.file       = FromUtf8(fields[7]);
    return visit;
}

Visits Read(const std::filesystem::path& file)
{
    Visits visits;
    std::string bytes;
    ReadFileBytes(file, bytes); // without the file there are none
    for (std::string_view rest = bytes; !rest.empty();) {
        const size_t end = std::min(rest.find('\n'), rest.size());
        std::string_view line = rest.substr(0, end);
        rest.remove_prefix(std::min(end + 1, rest.size()));
        if (line.ends_with('\r')) { // edited by hand
            line.remove_suffix(1);
        }
        if (std::optional<Visited> visit = ReadLine(line)) {
            visits.push_back(std::move(*visit));
        }
    }
    return visits;
}

/// Returns false if that fails, which is no reason to disturb the user.
bool Write(const std::filesystem::path& file, const Visits& visits)
{
    std::string bytes;
    for (const Visited& visit : visits) {
        bytes += Line(visit);
    }
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    return WriteFileBytes(file, bytes).empty();
}

/// Puts new visits at the top, in place of those that are the same.
template <typename F>
Visits Merge(Visits visits, const Visits& more, size_t length, const F& same)
{
    for (auto visit = more.rbegin(); visit != more.rend(); ++visit) {
        std::erase_if(visits, [&](const Visited& present) { return same(present, *visit); });
        visits.insert(visits.begin(), *visit);
    }
    visits.resize(std::min(visits.size(), length));
    return visits;
}

/// Those that can be the last place of a project or a group.
Visits InGroups(const Visits& visits)
{
    Visits result;
    std::ranges::copy_if(visits, std::back_inserter(result), [](const Visited& visit) {
        return !visit.place.group.empty() && !visit.place.filesystem;
    });
    return result;
}

} // namespace

void NavigationHistory::Open(const std::filesystem::path& group)
{
    trail_.clear();
    if (!group.empty()) {
        for (Visited& visit : List()) {
            if (Same(visit.place.group, group)) {
                trail_.push_back(std::move(visit.place));
            }
        }
        std::ranges::reverse(trail_);
    }
    at_ = trail_.empty() ? 0 : trail_.size() - 1;
}

bool NavigationHistory::Visit(const Place& place)
{
    const bool same = !trail_.empty() && Near(trail_[at_], place);
    if (!same) {
        if (!trail_.empty()) {
            trail_.resize(++at_);
        }
        trail_.push_back(place);
        if (trail_.size() > kMaxTrail) {
            trail_.erase(trail_.begin());
            --at_;
        }
    }
    Place there = place;
    if (const Place& present = trail_[at_]; same && place.filesystem && !present.filesystem) {
        // The tab "Filesystem" shows the file as well, but the way back leads to the projects.
        there.group      = present.group;
        there.project    = present.project;
        there.filesystem = false;
    }
    Arrive(there);
    return !same;
}

/// The user is at the present place of the trail.
void NavigationHistory::Arrive(const Place& place)
{
    const Place before = std::exchange(trail_[at_], place);
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    Visited visit{place, std::chrono::duration_cast<std::chrono::seconds>(now).count()};
    // It may have moved on in small steps, further than what counts as the same.
    if (!unsaved_.empty() && Same(before.group, place.group) && Near(before, place) &&
        SameEntry(unsaved_.front(), Visited{before})) {
        unsaved_.erase(unsaved_.begin());
    }
    unsaved_ = Merge(std::move(unsaved_), {std::move(visit)}, kMaxLength, SameEntry);
}

const Place* NavigationHistory::Next(bool back) const
{
    if (back) {
        return at_ > 0 ? &trail_[at_ - 1] : nullptr;
    }
    return at_ + 1 < trail_.size() ? &trail_[at_ + 1] : nullptr;
}

void NavigationHistory::Go(bool back, const Place& place)
{
    if (Next(back)) {
        at_ += back ? static_cast<size_t>(-1) : 1;
        Arrive(place);
    }
}

void NavigationHistory::Skip(bool back)
{
    if (Next(back)) {
        trail_.erase(trail_.begin() + static_cast<ptrdiff_t>(back ? at_ - 1 : at_ + 1));
        at_ -= back;
    }
}

std::vector<Visited> NavigationHistory::List() const
{
    return Merge(Read(ListFile()), unsaved_, length_, SameEntry);
}

void NavigationHistory::Remove(const std::vector<Visited>& visits)
{
    const Lock lock;
    Visits all = List();
    std::erase_if(all, [&visits](const Visited& present) {
        return std::ranges::any_of(visits, [&present](const Visited& visit) { return SameEntry(present, visit); });
    });
    if (Write(LastFile(), Merge(Read(LastFile()), InGroups(unsaved_), kMaxGroups, SameGroup)) && Write(ListFile(), all)) {
        unsaved_.clear();
    }
}

void NavigationHistory::Clear()
{
    Save(); // the last places stay
    const Lock lock;
    Write(ListFile(), {});
}

std::optional<Place> NavigationHistory::Last(const std::filesystem::path& group) const
{
    for (const Visited& visit : Merge(Read(LastFile()), InGroups(unsaved_), kMaxGroups, SameGroup)) {
        if (Same(visit.place.group, group)) {
            return visit.place;
        }
    }
    return std::nullopt;
}

void NavigationHistory::Save()
{
    if (!unsaved_.empty()) {
        const Lock lock;
        if (Write(LastFile(), Merge(Read(LastFile()), InGroups(unsaved_), kMaxGroups, SameGroup)) &&
            Write(ListFile(), List())) {
            unsaved_.clear(); // otherwise the next time
        }
    }
}
