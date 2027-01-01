#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "FileView.h"

/// A file that is open in the middle, with a tab of its own. Its text is not here: what is not saved yet is in
/// EditedFiles, everything else on the disk.
struct Document {
    std::filesystem::path path;    ///< With a problem only what the tab is for.
    std::filesystem::path project; ///< Where it was opened from; empty if that is no project.
    std::wstring title = {};       ///< The full name if that is not the path, as in an archive.
    std::wstring problem = {};     ///< Why there is nothing to show.
    bool filesystem = false;       ///< Opened from that page, not from the projects.
    bool editable = true;
    /// Opened by just selecting it; the next one takes its place. Changing the text or a double click keeps it.
    bool preview = false;

    bool floating = false; ///< In a window of its own, without a tab in the main window.

    std::optional<FileView::State> state = std::nullopt; ///< Where the user was, while another one is shown.
    std::optional<TextPosition> designed = std::nullopt; ///< What was selected in the designer then.
    uint64_t used = 0; ///< The higher, the later it was shown.
};

/// The open files in the order of their tabs, one of which is shown. The preview is always the last one.
class Documents {
public:
    static constexpr size_t kNone = static_cast<size_t>(-1);

    const std::vector<Document>& All() const { return documents_; }
    bool Empty() const { return documents_.empty(); }
    size_t Find(const std::filesystem::path& path) const;
    size_t ActiveIndex() const { return active_; }
    /// nullptr if none is shown.
    const Document* Active() const { return active_ == kNone ? nullptr : &documents_[active_]; }
    Document* At(size_t index) { return index < documents_.size() ? &documents_[index] : nullptr; }

    /// Shows a file. One that is open already stays where it is, with its state; otherwise a preview comes in place
    /// of the one before, and any other file next to the one that is shown.
    void Open(Document document);
    /// @param use  Whether that counts for the order of Ctrl+Tab.
    void Activate(size_t index, bool use = true);
    /// If it was the one that is shown, the one used before it is shown then.
    void Close(size_t index);
    void CloseOthers(size_t index);
    void Clear();
    /// In place of what is open. The one with the highest use is shown.
    void Restore(std::vector<Document> documents);
    /// Neither may be the preview.
    void Move(size_t from, size_t to);
    /// Their indexes, the one used last first.
    std::vector<size_t> ByUse() const;

private:
    std::vector<Document> documents_;
    size_t active_ = kNone;
    uint64_t clock_ = 0;
};
