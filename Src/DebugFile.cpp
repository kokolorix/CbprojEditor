#include "DebugFile.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <iterator>
#include <string_view>
#include <system_error>
#include <utility>

#include "InstanceLock.h"
#include "Project.h"
#include "TextFile.h"

namespace {

constexpr wchar_t kLockName[] = L"Local\\CbprojEditor.Debug";

bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return EqualNoCase(a.native(), b.native());
}

bool SamePlace(const debug::Breakpoint& a, const debug::Breakpoint& b)
{
    return a.line == b.line && EqualNoCase(a.file, b.file);
}

/// Whether the file is in the folder or below it.
bool IsBelow(const std::filesystem::path& file, const std::filesystem::path& folder)
{
    const std::wstring start = (folder / L"").native();
    return file.native().size() > start.size() && EqualNoCase(std::wstring_view(file.native()).substr(0, start.size()), start);
}

} // namespace

std::filesystem::path BreakpointFile(const std::filesystem::path& project)
{
    std::filesystem::path file = project;
    file += L".editor.local";
    return file;
}

DebugFile::DebugFile(std::filesystem::path folder) : folder_(std::move(folder))
{
    Read(loose_);
    Collect();
}

bool DebugFile::Store::Has(const std::filesystem::path& file) const
{
    return std::ranges::any_of(breakpoints, [&file](const debug::Breakpoint& other) { return EqualNoCase(other.file, file.native()); });
}

bool DebugFile::IsOpen(const std::vector<std::filesystem::path>& projects) const
{
    return std::ranges::equal(projects, projects_, SamePath, {}, &Store::project);
}

void DebugFile::Open(const std::vector<Owner>& projects)
{
    const InstanceLock lock(kLockName);
    std::vector<Store> before = std::exchange(projects_, {});
    for (const Owner& owner : projects) {
        const auto present = std::ranges::find_if(before, [&owner](const Store& store) { return SamePath(store.project, owner.project); });
        Store& store = projects_.emplace_back();
        if (present != before.end()) {
            store = *present;
        }
        store.project = owner.project;
        Read(store);
    }

    Read(loose_);
    std::vector<debug::Breakpoint> left;
    std::vector<Store*> changed;
    for (const debug::Breakpoint& breakpoint : loose_.breakpoints) {
        const std::filesystem::path file(breakpoint.file);
        std::vector<Store*> stores;
        for (size_t i = 0; i < projects.size(); ++i) {
            if (std::ranges::any_of(projects[i].files, [&file](const std::filesystem::path& other) { return SamePath(other, file); })) {
                stores.push_back(&projects_[i]);
            }
        }
        if (stores.empty()) { // such as a header that no project names
            Store* nearest = nullptr;
            for (Store& store : projects_) {
                const std::filesystem::path folder = store.project.parent_path();
                if (IsBelow(file, folder) && (!nearest || folder.native().size() > nearest->project.parent_path().native().size())) {
                    nearest = &store;
                }
            }
            if (nearest) {
                stores.push_back(nearest);
            }
        }
        if (stores.empty()) {
            left.push_back(breakpoint);
        }
        for (Store* store : stores) {
            if (std::ranges::none_of(store->breakpoints, [&breakpoint](const auto& other) { return SamePlace(other, breakpoint); })) {
                store->breakpoints.push_back(breakpoint);
                changed.push_back(store);
            }
        }
    }
    for (Store& store : projects_) {
        if (std::ranges::find(changed, &store) != changed.end()) {
            Write(store);
        }
    }
    // They stay there as well if a project cannot be written.
    if (left.size() != loose_.breakpoints.size() && std::ranges::none_of(projects_, &Store::unsaved)) {
        loose_.breakpoints = std::move(left);
        Write(loose_);
    }
    Collect();
}

std::vector<size_t> DebugFile::Lines(const std::filesystem::path& file) const
{
    std::vector<size_t> lines;
    for (const debug::Breakpoint& breakpoint : breakpoints_) {
        if (EqualNoCase(breakpoint.file, file.native())) {
            lines.push_back(breakpoint.line);
        }
    }
    std::ranges::sort(lines);
    return lines;
}

void DebugFile::SetLines(const std::filesystem::path& file, const std::vector<size_t>& lines,
                         const std::vector<std::filesystem::path>& owners, const std::filesystem::path& fallback)
{
    const InstanceLock lock(kLockName);
    const std::vector<Store*> stores = Present();
    for (Store* store : stores) {
        Read(*store);
    }
    const auto among = [&stores](const auto& wanted) {
        std::vector<Store*> found;
        std::ranges::copy_if(stores, std::back_inserter(found), wanted);
        return found;
    };
    std::vector<Store*> targets = among([&owners](const Store* store) {
        return std::ranges::any_of(owners, [store](const std::filesystem::path& owner) { return SamePath(owner, store->project); });
    });
    if (targets.empty()) {
        targets = among([&file](const Store* store) { return store->Has(file); });
    }
    if (targets.empty()) {
        targets = among([&fallback](const Store* store) { return SamePath(store->project, fallback); });
    }
    if (targets.empty()) {
        targets.push_back(stores.front());
    }
    for (Store* store : stores) {
        const bool target = std::ranges::find(targets, store) != targets.end();
        if (!store->Has(file) && (!target || lines.empty())) {
            continue;
        }
        std::erase_if(store->breakpoints, [&file](const debug::Breakpoint& other) { return EqualNoCase(other.file, file.native()); });
        for (size_t i = 0; target && i < lines.size(); ++i) {
            store->breakpoints.push_back({file.native(), lines[i]});
        }
        Write(*store);
    }
    Collect();
}

void DebugFile::RemoveBreakpoints()
{
    const InstanceLock lock(kLockName);
    for (Store* store : Present()) {
        Read(*store);
        if (!store->breakpoints.empty()) {
            store->breakpoints.clear();
            Write(*store);
        }
    }
    Collect();
}

void DebugFile::SetWatches(std::vector<std::wstring> watches)
{
    const InstanceLock lock(kLockName);
    Read(loose_);
    watches_ = std::move(watches);
    Write(loose_);
    Collect();
}

/// Those whose breakpoints count, at least one.
std::vector<DebugFile::Store*> DebugFile::Present()
{
    std::vector<Store*> stores;
    std::ranges::transform(projects_, std::back_inserter(stores), [](Store& store) { return &store; });
    if (stores.empty()) {
        stores.push_back(&loose_);
    }
    return stores;
}

void DebugFile::Collect()
{
    breakpoints_.clear();
    for (const Store* store : Present()) {
        for (const debug::Breakpoint& breakpoint : store->breakpoints) { // a file can be in several projects
            if (std::ranges::none_of(breakpoints_, [&breakpoint](const auto& other) { return SamePlace(other, breakpoint); })) {
                breakpoints_.push_back(breakpoint);
            }
        }
    }
}

std::filesystem::path DebugFile::FileOf(const Store& store) const
{
    return store.project.empty() ? folder_ / L"Debug.txt" : BreakpointFile(store.project);
}

/// Without the lines that cannot be read.
void DebugFile::Read(Store& store)
{
    if (store.unsaved) {
        return;
    }
    const bool loose = store.project.empty();
    store.breakpoints.clear();
    if (loose) {
        watches_.clear();
    }
    std::string bytes;
    ReadFileBytes(FileOf(store), bytes); // without the file there are none
    std::string_view rest(bytes);
    while (!rest.empty()) {
        const size_t end = std::min(rest.find('\n'), rest.size());
        std::string_view line = rest.substr(0, end);
        rest.remove_prefix(std::min(end + 1, rest.size()));
        if (line.ends_with('\r')) { // edited by hand
            line.remove_suffix(1);
        }
        const size_t tab = line.find('\t');
        if (tab == line.npos) {
            continue;
        }
        const std::string_view kind = line.substr(0, tab);
        const std::string_view content = line.substr(tab + 1);
        if (kind == "watch" && loose && !content.empty()) {
            watches_.push_back(FromUtf8(content));
        } else if (const size_t second = content.find('\t'); kind == "breakpoint" && second != content.npos) {
            size_t number = 0;
            const auto [stop, error] = std::from_chars(content.data(), content.data() + second, number);
            if (error == std::errc() && stop == content.data() + second && number > 0 && second + 1 < content.size()) {
                const std::filesystem::path file = FromUtf8(content.substr(second + 1)); // an absolute one stays as it is
                store.breakpoints.push_back({(store.project.parent_path() / file).lexically_normal().native(), number});
            }
        }
    }
}

/// A failure is no reason to disturb the user. The breakpoints stay until the program ends then.
void DebugFile::Write(Store& store) const
{
    std::string bytes;
    for (const debug::Breakpoint& breakpoint : store.breakpoints) {
        std::filesystem::path file(breakpoint.file);
        if (!store.project.empty()) {
            const std::filesystem::path relative = file.lexically_relative(store.project.parent_path());
            file = relative.empty() ? file : relative; // on another drive
        }
        bytes += std::format("breakpoint\t{}\t{}\n", breakpoint.line, ToUtf8(file.native()));
    }
    std::error_code error;
    if (!store.project.empty()) {
        if (bytes.empty()) { // no project gets such a file for nothing
            std::filesystem::remove(FileOf(store), error);
            store.unsaved = static_cast<bool>(error);
            return;
        }
    } else {
        for (const std::wstring& watch : watches_) {
            bytes += "watch\t" + ToUtf8(watch) + "\n";
        }
        std::filesystem::create_directories(folder_, error);
    }
    store.unsaved = !WriteFileBytes(FileOf(store), bytes).empty();
}
