#include "EditedFiles.h"

#include <algorithm>
#include <utility>

#include "Project.h"
#include "TextFile.h"
#include "Xml.h"

namespace {

constexpr size_t kMaxSteps = 5000;

bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return EqualNoCase(a.native(), b.native());
}

} // namespace

std::string EditedFiles::Open(const std::filesystem::path& path, size_t hash) const
{
    const File* file = Find(path);
    if (file && file->Modified()) {
        if (TextHash(*file->current) != hash) { // typed, and not understood
            throw xml::Error(L"Its text has errors at the moment. Correct them in the editor, or undo the change.");
        }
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

const std::string* EditedFiles::Saved(const std::filesystem::path& path) const
{
    const File* file = Find(path);
    return file && file->saved ? &*file->saved : nullptr;
}

void EditedFiles::Change(std::vector<Edit> edits)
{
    Step step;
    for (Edit& edit : edits) {
        File* file = Find(edit.path);
        if (!file) {
            file = &files_.emplace_back(File{edit.path, edit.before, {}});
        } else if (!file->Modified()) {
            if (file->current && file->current != edit.before) {
                steps_.clear(); // another program has written it, so they do not fit any more
            }
            file->saved = edit.before;
        }
        Part part{edit.path, 0, {}, {}, !edit.before, edit.codePages};
        const std::string_view before = edit.before ? std::string_view(*edit.before) : std::string_view();
        const std::string_view after  = edit.after;
        part.at = static_cast<size_t>(std::ranges::mismatch(before, after).in1 - before.begin());
        const size_t most = std::min(before.size(), after.size()) - part.at;
        size_t end = 0;
        while (end < most && before[before.size() - 1 - end] == after[after.size() - 1 - end]) {
            ++end;
        }
        part.before = before.substr(part.at, before.size() - end - part.at);
        part.after  = after.substr(part.at, after.size() - end - part.at);
        if (part.codePages) {
            ChooseCodePage(edit.path, part.codePages->after);
        }
        step.parts.push_back(std::move(part));
        file->current = std::move(edit.after);
    }
    std::erase_if(steps_, [](const Step& other) { return other.undone; });
    steps_.push_back(std::move(step));
    if (steps_.size() > kMaxSteps) {
        steps_.pop_front();
    }
}

/// The last step that is done, or the first one that is undone: the next to go back or forth.
const EditedFiles::Step* EditedFiles::FindStep(const std::filesystem::path& file, bool undo) const
{
    const auto fits = [&](const Step& step) {
        return step.undone != undo && (file.empty() || std::ranges::any_of(step.parts, [&file](const Part& part) {
                                           return SamePath(part.path, file);
                                       }));
    };
    if (undo) {
        const auto it = std::find_if(steps_.rbegin(), steps_.rend(), fits);
        return it != steps_.rend() ? &*it : nullptr;
    }
    const auto it = std::ranges::find_if(steps_, fits);
    return it != steps_.end() ? &*it : nullptr;
}

std::vector<std::filesystem::path> EditedFiles::Go(const std::filesystem::path& path, bool undo)
{
    Step* step = const_cast<Step*>(FindStep(path, undo));
    if (!step) {
        return {};
    }
    for (const Part& part : step->parts) {
        if (FindStep(part.path, undo) != step) {
            throw xml::Error(L"This step has changed " + part.path.filename().wstring() +
                             L" as well, which has a later change. Undo that one first.");
        }
    }
    std::vector<std::filesystem::path> files;
    for (const Part& part : step->parts) {
        std::optional<std::string>& current = Find(part.path)->current;
        if (undo && part.created) {
            current.reset();
        } else {
            const std::string& from = undo ? part.after : part.before;
            std::string text        = current.value_or(std::string());
            current = text.replace(part.at, from.size(), undo ? part.before : part.after);
        }
        if (part.codePages) {
            ChooseCodePage(part.path, undo ? part.codePages->before : part.codePages->after);
        }
        files.push_back(part.path);
    }
    step->undone = undo;
    return files;
}

std::vector<std::filesystem::path> EditedFiles::Undo(const std::filesystem::path& file)
{
    return Go(file, true);
}

std::vector<std::filesystem::path> EditedFiles::Redo(const std::filesystem::path& file)
{
    return Go(file, false);
}

void EditedFiles::Refresh(const std::filesystem::path& path)
{
    File* file = Find(path);
    std::string text;
    if (!file || !file->current || file->Modified() || !ReadFileBytes(path, text).empty() || text == *file->current) {
        return;
    }
    file->saved   = text;
    file->current = std::move(text);
    steps_.clear();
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
}

const EditedFiles::File* EditedFiles::Find(const std::filesystem::path& path) const
{
    const auto it = std::ranges::find_if(
        files_, [&path](const File& file) { return SamePath(file.path, path); });
    return it != files_.end() ? &*it : nullptr;
}

EditedFiles::File* EditedFiles::Find(const std::filesystem::path& path)
{
    return const_cast<File*>(std::as_const(*this).Find(path));
}
