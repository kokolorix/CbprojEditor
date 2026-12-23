#include "EditedFiles.h"

#include <algorithm>
#include <utility>

#include "Project.h"
#include "TextFile.h"
#include "Xml.h"

namespace {

constexpr size_t kMaxSteps = 200; // each one holds the text of the file twice

} // namespace

std::string EditedFiles::Open(const std::filesystem::path& path, size_t hash) const
{
    const File* file = Find(path);
    if (file && file->current != file->saved) {
        return file->current;
    }
    std::string text;
    if (const std::wstring error = ReadFileBytes(path, text); !error.empty()) {
        throw xml::Error(error);
    }
    if (TextHash(text) != hash) {
        throw xml::Error(L"Another program has changed the file. Reload it first (F5).");
    }
    return text;
}

const std::string* EditedFiles::Text(const std::filesystem::path& path) const
{
    const File* file = Find(path);
    return file ? &file->current : nullptr;
}

void EditedFiles::Change(const std::filesystem::path& path, std::string before, std::string after)
{
    File* file = Find(path);
    if (!file) {
        file = &files_.emplace_back(File{path, before, {}});
    } else if (file->current == file->saved) {
        file->saved = before;
    }
    file->current = after;
    steps_.resize(done_);
    steps_.push_back({path, std::move(before), std::move(after)});
    if (steps_.size() > kMaxSteps) {
        steps_.erase(steps_.begin());
    }
    done_ = steps_.size();
}

std::filesystem::path EditedFiles::Undo()
{
    const Step& step = steps_[--done_];
    Find(step.path)->current = step.before;
    return step.path;
}

std::filesystem::path EditedFiles::Redo()
{
    const Step& step = steps_[done_++];
    Find(step.path)->current = step.after;
    return step.path;
}

bool EditedFiles::Modified(const std::filesystem::path& path) const
{
    const File* file = Find(path);
    return file && file->current != file->saved;
}

std::vector<std::filesystem::path> EditedFiles::Modified() const
{
    std::vector<std::filesystem::path> result;
    for (const File& file : files_) {
        if (file.current != file.saved) {
            result.push_back(file.path);
        }
    }
    return result;
}

bool EditedFiles::ChangedOutside(const std::filesystem::path& path) const
{
    const File* file = Find(path);
    std::string text;
    return file && (!ReadFileBytes(path, text).empty() || text != file->saved);
}

std::wstring EditedFiles::Save(const std::filesystem::path& path)
{
    File* file = Find(path);
    if (!file) {
        return {};
    }
    std::wstring error = WriteFileBytes(path, file->current);
    if (error.empty()) {
        file->saved = file->current;
    }
    return error;
}

void EditedFiles::Clear()
{
    files_.clear();
    steps_.clear();
    done_ = 0;
}

const EditedFiles::File* EditedFiles::Find(const std::filesystem::path& path) const
{
    const auto it = std::ranges::find_if(
        files_, [&path](const File& file) { return EqualNoCase(file.path.native(), path.native()); });
    return it != files_.end() ? &*it : nullptr;
}

EditedFiles::File* EditedFiles::Find(const std::filesystem::path& path)
{
    return const_cast<File*>(std::as_const(*this).Find(path));
}
