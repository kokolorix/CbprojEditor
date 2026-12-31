#include "DebugFile.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <string_view>
#include <system_error>
#include <utility>

#include "InstanceLock.h"
#include "Project.h"
#include "TextFile.h"

namespace {

constexpr wchar_t kLockName[] = L"Local\\CbprojEditor.Debug";

std::filesystem::path FileIn(const std::filesystem::path& folder)
{
    return folder / L"Debug.txt";
}

} // namespace

DebugFile::DebugFile(std::filesystem::path folder) : folder_(std::move(folder))
{
    Read();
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

bool DebugFile::SetLines(const std::filesystem::path& file, const std::vector<size_t>& lines)
{
    if (lines == Lines(file)) {
        return false;
    }
    const InstanceLock lock(kLockName);
    Read();
    std::erase_if(breakpoints_, [&file](const debug::Breakpoint& other) { return EqualNoCase(other.file, file.native()); });
    for (const size_t line : lines) {
        breakpoints_.push_back({file.native(), line});
    }
    Write();
    return true;
}

void DebugFile::RemoveBreakpoints()
{
    const InstanceLock lock(kLockName);
    Read();
    breakpoints_.clear();
    Write();
}

void DebugFile::SetWatches(std::vector<std::wstring> watches)
{
    const InstanceLock lock(kLockName);
    Read();
    watches_ = std::move(watches);
    Write();
}

/// Without the lines that cannot be read.
void DebugFile::Read()
{
    breakpoints_.clear();
    watches_.clear();
    std::string bytes;
    ReadFileBytes(FileIn(folder_), bytes); // without the file there are none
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
        if (kind == "watch" && !content.empty()) {
            watches_.push_back(FromUtf8(content));
        } else if (const size_t second = content.find('\t'); kind == "breakpoint" && second != content.npos) {
            size_t number = 0;
            const auto [stop, error] = std::from_chars(content.data(), content.data() + second, number);
            if (error == std::errc() && stop == content.data() + second && number > 0 && second + 1 < content.size()) {
                breakpoints_.push_back({FromUtf8(content.substr(second + 1)), number});
            }
        }
    }
}

/// A failure is no reason to disturb the user.
void DebugFile::Write() const
{
    std::string bytes;
    for (const debug::Breakpoint& breakpoint : breakpoints_) {
        bytes += std::format("breakpoint\t{}\t{}\n", breakpoint.line, ToUtf8(breakpoint.file));
    }
    for (const std::wstring& watch : watches_) {
        bytes += "watch\t" + ToUtf8(watch) + "\n";
    }
    std::error_code error;
    std::filesystem::create_directories(folder_, error);
    WriteFileBytes(FileIn(folder_), bytes);
}
