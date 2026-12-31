#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ClaudeClient.h"
#include "ReferenceSearch.h"
#include "Refactoring.h"

/// What Claude is asked for by the commands that change code, and what its answers mean for the files. Nothing here waits
/// for an answer or writes a file. What cannot be done is told by throwing a std::wstring.
namespace claude {

/// One command. It can be asked again with another input.
class Task {
public:
    virtual ~Task() = default;

    /// @param input  What the user has written, in UTF-8.
    virtual Request Ask(const std::string& input) const = 0;
    /// The changes that an answer means.
    ///
    /// @param remark  What Claude has to say about them, if there is something.
    virtual std::vector<refactoring::FileChange> Read(const std::string& answer, std::wstring& remark) const = 0;
};

/// Other parameters or another return type for a function, in its declarations, definitions and calls.
class SignatureTask : public Task {
public:
    /// The function at the caret: the one that is named there, otherwise the one around it.
    SignatureTask(const symbols::Snapshot& snapshot, symbols::Unsaved unsaved, const std::filesystem::path& path,
                  std::string_view text, size_t position, refactoring::ReadText read);

    const symbols::Subject& Subject() const { return subject_; }
    /// As it is written, without what follows the head.
    const std::string& Declaration() const { return declaration_; }
    /// Takes where it is declared, defined and used.
    void SetReferences(const std::vector<ReferenceSearch::File>& files);
    /// What was found, for the user.
    std::wstring Summary() const;

    Request Ask(const std::string& input) const override;
    std::vector<refactoring::FileChange> Read(const std::string& answer, std::wstring& remark) const override;

private:
    /// Whole lines that Claude can change.
    struct Place {
        std::filesystem::path path;
        size_t begin = 0;
        size_t end = 0;
        std::string note;
    };

    refactoring::ReadText read_;
    symbols::Subject subject_;
    std::string declaration_;
    bool constructor_ = false;
    std::vector<Place> places_;
    size_t uses_ = 0;
    std::vector<std::filesystem::path> forms_; ///< Those that name it.
};

/// A function of its own for the selected code.
class ExtractTask : public Task {
public:
    ExtractTask(const symbols::Snapshot& snapshot, const std::filesystem::path& path, std::string text, size_t begin, size_t end,
                refactoring::ReadText read);

    Request Ask(const std::string& input) const override;
    std::vector<refactoring::FileChange> Read(const std::string& answer, std::wstring& remark) const override;

private:
    /// A stretch of a file.
    struct Range {
        size_t begin = 0;
        size_t end = 0;
    };

    std::filesystem::path path_;
    std::string text_;
    Range selection_;
    Range function_;  ///< Around the selection.
    bool inClass_ = false; ///< It is defined in its class.
    std::string class_;    ///< Its name; empty if it is a function of its own.
    std::filesystem::path header_; ///< Where the class is declared, if that is not around the function.
    std::string headerText_;
    Range declaration_;            ///< Of the class in the header.
};

/// Comments for code that has none. Whatever Claude answers, only comments are added or replaced.
class CommentTask : public Task {
public:
    enum class Kind {
        Symbol, ///< A Doxygen comment for the symbol at the caret, in place of the one that it has.
        File,   ///< Likewise for all symbols of the file without one.
        Code,   ///< Inside of a function or of the selection.
    };
    /// @param selection  The caret, if nothing is selected.
    CommentTask(Kind kind, const symbols::Snapshot& snapshot, const std::filesystem::path& path, std::string text,
                std::pair<size_t, size_t> selection, refactoring::ReadText read);

    /// What gets comments, for the user.
    const std::wstring& Label() const { return label_; }

    Request Ask(const std::string& input) const override;
    std::vector<refactoring::FileChange> Read(const std::string& answer, std::wstring& remark) const override;

private:
    /// A line that can get a comment.
    struct Target {
        size_t line = 0;
        std::string label;
        size_t replaced = 0; ///< Lines with a Doxygen comment before it.
    };

    Kind kind_;
    std::filesystem::path path_;
    std::string text_;
    refactoring::ReadText read_;
    std::vector<Target> targets_;
    size_t first_ = 0; ///< The lines that Claude gets to see.
    size_t last_ = 0;
    std::vector<std::pair<std::filesystem::path, std::string>> context_; ///< Other code that tells what it does.
    std::wstring label_;
};

/// Asks which of the uncertain places mean the subject. ReadChoice() returns their numbers.
Request AskForChoice(const symbols::Subject& subject, const std::string& name, const std::vector<ReferenceSearch::File>& files,
                     const refactoring::ReadText& read);
std::vector<size_t> ReadChoice(const std::string& answer);

} // namespace claude
