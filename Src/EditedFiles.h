#pragma once

#include <windows.h>

#include <deque>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

/// The texts of the files that were changed or are new, until they are saved, with the steps to undo.
/// Nothing is written before Save(), and no file is ever deleted.
class EditedFiles {
public:
    /// The text to change. The hash is that of the text that the window shows, see TextHash(). Throws
    /// xml::Error if the file cannot be read or is not the one shown any more.
    std::string Open(const std::filesystem::path& file, size_t hash) const;
    /// Likewise for a file that the window does not have read before, such as the main source.
    std::string Open(const std::filesystem::path& file) const;
    /// The current text, or nullptr if the file was not changed since it was opened.
    const std::string* Text(const std::filesystem::path& file) const;
    /// Likewise the text on the disk as far as it is known.
    const std::string* Saved(const std::filesystem::path& file) const;
    struct Edit {
        std::filesystem::path path;
        std::optional<std::string> before; ///< What Open() has returned; nothing for a new file.
        std::string after;
        /// What the user has chosen for the file, see ChooseCodePage(), if the change is another encoding.
        struct CodePages {
            std::optional<UINT> before;
            std::optional<UINT> after;
        };
        std::optional<CodePages> codePages = std::nullopt;
    };
    /// Sets new texts, which are undone together.
    void Change(std::vector<Edit> edits);

    /// With a file only the steps that have changed it count, otherwise all of them.
    bool CanUndo(const std::filesystem::path& file = {}) const { return FindStep(file, true) != nullptr; }
    bool CanRedo(const std::filesystem::path& file = {}) const { return FindStep(file, false) != nullptr; }
    /// Both return the files that have another text now. They throw xml::Error if the step has changed
    /// more files and one of those has a later change, which has to be undone first.
    std::vector<std::filesystem::path> Undo(const std::filesystem::path& file = {});
    std::vector<std::filesystem::path> Redo(const std::filesystem::path& file = {});

    /// Takes over what another program has written, if the file is not changed here. The steps end there.
    void Refresh(const std::filesystem::path& file);

    bool Modified(const std::filesystem::path& file) const;
    std::vector<std::filesystem::path> Modified() const;

    /// Whether the file on the disk is another one than the one that was opened.
    bool ChangedOutside(const std::filesystem::path& file) const;
    /// Returns the reason if that fails, otherwise an empty string.
    std::wstring Save(const std::filesystem::path& file);
    /// Drops everything that is not saved.
    void Clear();

private:
    struct File {
        std::filesystem::path path;
        std::optional<std::string> saved;   ///< As on the disk; nothing if it is not there yet.
        std::optional<std::string> current; ///< Nothing if creating it was undone.
        bool Modified() const { return current && current != saved; }
    };
    /// What a step has replaced in a file.
    struct Part {
        std::filesystem::path path;
        size_t at = 0;
        std::string before;
        std::string after;
        bool created = false; ///< The file did not exist before.
        std::optional<Edit::CodePages> codePages = std::nullopt;
    };
    struct Step {
        std::vector<Part> parts;
        bool undone = false;
    };
    const Step* FindStep(const std::filesystem::path& file, bool undo) const;
    std::vector<std::filesystem::path> Go(const std::filesystem::path& file, bool undo);
    const File* Find(const std::filesystem::path& path) const;
    File* Find(const std::filesystem::path& path);

    std::vector<File> files_;
    std::deque<Step> steps_; ///< In the order in which they were made.
};
