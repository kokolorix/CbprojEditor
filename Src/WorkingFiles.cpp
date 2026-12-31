#include "WorkingFiles.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "InstanceLock.h"
#include "Project.h"
#include "TextFile.h"

namespace {

constexpr size_t kMaxGroups = 200;

struct Group {
    std::filesystem::path path;
    std::vector<WorkingFiles::File> files;
};

std::filesystem::path FileIn(const std::filesystem::path& folder)
{
    return folder / L"WorkingFiles.txt";
}

std::vector<std::string_view> Split(std::string_view text, char separator)
{
    std::vector<std::string_view> parts;
    for (;;) {
        const size_t end = text.find(separator);
        parts.push_back(text.substr(0, end));
        if (end == std::string_view::npos) {
            return parts;
        }
        text.remove_prefix(end + 1);
    }
}

bool ReadNumber(std::string_view text, size_t& number)
{
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    return error == std::errc() && end == text.data() + text.size();
}

/// Without the lines that cannot be read.
std::vector<Group> Read(const std::filesystem::path& file)
{
    std::vector<Group> groups;
    std::string bytes;
    ReadFileBytes(file, bytes); // without the file there are none
    for (std::string_view line : Split(bytes, '\n')) {
        if (line.ends_with('\r')) { // edited by hand
            line.remove_suffix(1);
        }
        const std::vector<std::string_view> fields = Split(line, '\t');
        if (fields.size() == 2 && fields[0] == "group") {
            groups.push_back({FromUtf8(fields[1]), {}});
        } else if (fields.size() == 8 && fields[0] == "file" && !groups.empty() && !fields[7].empty()) {
            WorkingFiles::File open;
            if (ReadNumber(fields[3], open.use) && ReadNumber(fields[4], open.caret) && ReadNumber(fields[5], open.line)) {
                open.preview    = fields[1] == "preview";
                open.filesystem = fields[2] == "filesystem";
                open.project    = FromUtf8(fields[6]);
                open.path       = FromUtf8(fields[7]);
                groups.back().files.push_back(std::move(open));
            }
        }
    }
    return groups;
}

bool Same(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return EqualNoCase(a.native(), b.native());
}

} // namespace

std::optional<std::vector<WorkingFiles::File>> WorkingFiles::Load(const std::filesystem::path& folder,
                                                                  const std::filesystem::path& group)
{
    std::vector<Group> groups = Read(FileIn(folder));
    const auto found = std::ranges::find_if(groups, [&group](const Group& known) { return Same(known.path, group); });
    if (found == groups.end()) {
        return std::nullopt;
    }
    return std::move(found->files);
}

bool WorkingFiles::Save(const std::filesystem::path& folder, const std::filesystem::path& group,
                        const std::vector<File>& files)
{
    const InstanceLock lock(L"Local\\CbprojEditor.WorkingFiles");
    std::vector<Group> groups = Read(FileIn(folder));
    std::erase_if(groups, [&group](const Group& known) { return Same(known.path, group); });
    groups.insert(groups.begin(), {group, files});
    groups.resize(std::min(groups.size(), kMaxGroups));

    std::string bytes;
    for (const Group& known : groups) {
        bytes += std::format("group\t{}\n", ToUtf8(known.path.native()));
        for (const File& file : known.files) {
            bytes += std::format("file\t{}\t{}\t{}\t{}\t{}\t{}\t{}\n", file.preview ? "preview" : "kept",
                                 file.filesystem ? "filesystem" : "projects", file.use, file.caret, file.line,
                                 ToUtf8(file.project.native()), ToUtf8(file.path.native()));
        }
    }
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    return WriteFileBytes(FileIn(folder), bytes).empty();
}
