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
    if (file && file->Modified()) {
        return *file->current;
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

std::string EditedFiles::Open(const std::filesystem::path& path) const
{
    const File* file = Find(path);
    if (file && file->Modified()) {
        return *file->current;
    }
    std::string text;
    if (const std::wstring error = ReadFileBytes(path, text); !error.empty()) {
        throw xml::Error(path.wstring() + L"\n" + error);
    }
    if (file && file->current && text != *file->current) { // the steps to undo would not fit
        throw xml::Error(L"Another program has changed " + path.wstring() + L". Reload the project first (F5).");
    }
    return text;
}

const std::string* EditedFiles::Text(const std::filesystem::path& path) const
{
    const File* file = Find(path);
    return file && file->current ? &*file->current : nullptr;
}

void EditedFiles::Change(std::vector<Edit> edits)
{
    for (const Edit& edit : edits) {
        File* file = Find(edit.path);
        if (!file) {
            file = &files_.emplace_back(File{edit.path, edit.before, {}});
        } else if (!file->Modified()) {
            file->saved = edit.before;
        }
        file->current = edit.after;
    }
    steps_.resize(done_);
    steps_.push_back(std::move(edits));
    if (steps_.size() > kMaxSteps) {
        steps_.erase(steps_.begin());
    }
    done_ = steps_.size();
}

std::vector<std::filesystem::path> EditedFiles::Undo()
{
    std::vector<std::filesystem::path> files;
    for (const Edit& edit : steps_[--done_]) {
        Find(edit.path)->current = edit.before;
        files.push_back(edit.path);
    }
    return files;
}

std::vector<std::filesystem::path> EditedFiles::Redo()
{
    std::vector<std::filesystem::path> files;
    for (const Edit& edit : steps_[done_++]) {
        Find(edit.path)->current = edit.after;
        files.push_back(edit.path);
    }
    return files;
}

bool EditedFiles::Modified(const std::filesystem::path& path) const
{
    const File* file = Find(path);
    return file && file->Modified();
}

std::vector<std::filesystem::path> EditedFiles::Modified() const
{
    std::vector<std::filesystem::path> result;
    for (const File& file : files_) {
        if (file.Modified()) {
            result.push_back(file.path);
        }
    }
    return result;
}

bool EditedFiles::ChangedOutside(const std::filesystem::path& path) const
{
    const File* file = Find(path);
    if (!file) {
        return false;
    }
    if (!file->saved) {
        std::error_code error;
        return std::filesystem::exists(path, error);
    }
    std::string text;
    return !ReadFileBytes(path, text).empty() || text != *file->saved;
}

std::wstring EditedFiles::Save(const std::filesystem::path& path)
{
    File* file = Find(path);
    if (!file || !file->current) {
        return {};
    }
    std::wstring error = WriteFileBytes(path, *file->current);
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
