#pragma once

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
    struct Edit {
        std::filesystem::path path;
        std::optional<std::string> before; ///< What Open() has returned; nothing for a new file.
        std::string after;
    };
    /// Sets new texts, which are undone together.
    void Change(std::vector<Edit> edits);

    bool CanUndo() const { return done_ > 0; }
    bool CanRedo() const { return done_ < steps_.size(); }
    /// Both return the files that have another text now.
    std::vector<std::filesystem::path> Undo();
    std::vector<std::filesystem::path> Redo();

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
    const File* Find(const std::filesystem::path& path) const;
    File* Find(const std::filesystem::path& path);

    std::vector<File> files_;
    std::vector<std::vector<Edit>> steps_;
    size_t done_ = 0; ///< The steps from here on can be redone.
};
