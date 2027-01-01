#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

#include "Debugger.h"

/// The file next to a project that has its breakpoints: "Sample.cbproj.editor.local". Unlike EditorFile(), it is for one
/// user, and ".local" is what a version control mostly ignores because of the files of C++Builder.
std::filesystem::path BreakpointFile(const std::filesystem::path& project);

/// The breakpoints and the watches, which stay for the next session of the debugger and the next start of this program.
///
/// The breakpoints are kept with the projects, see BreakpointFile(), and only those of the open projects are there, so
/// that files with the same name in other projects have nothing to do with them. Without a project they are in `Debug.txt`
/// next to the settings, where the watches are as well.
///
/// The files are shared by all instances of the program, so a change is made in the present file, not in what was read
/// once. Each line has fields separated by tabs, in UTF-8. The path is relative to the folder of the project if possible:
///
///     "breakpoint", line from 1, path
///     "watch", expression
class DebugFile {
public:
    /// @param folder  Of the settings.
    explicit DebugFile(std::filesystem::path folder);

    /// An open project.
    struct Owner {
        std::filesystem::path project;
        std::vector<std::filesystem::path> files;
    };
    /// Whether these are the projects that are open.
    bool IsOpen(const std::vector<std::filesystem::path>& projects) const;
    /// Takes the breakpoints of these projects in place of those that are there. What was set without a project goes to
    /// the one with the file, otherwise to the one whose folder it is in.
    void Open(const std::vector<Owner>& projects);

    const std::vector<debug::Breakpoint>& Breakpoints() const { return breakpoints_; }
    /// Of a file, in their order and from 1.
    std::vector<size_t> Lines(const std::filesystem::path& file) const;
    /// Replaces those of a file.
    ///
    /// @param owners    The projects with the file. If there is none, they stay where the file has some already.
    /// @param fallback  The project for a file that has none yet.
    void SetLines(const std::filesystem::path& file, const std::vector<size_t>& lines,
                  const std::vector<std::filesystem::path>& owners, const std::filesystem::path& fallback);
    /// Of the open projects.
    void RemoveBreakpoints();

    const std::vector<std::wstring>& Watches() const { return watches_; }
    void SetWatches(std::vector<std::wstring> watches);

private:
    struct Store {
        std::filesystem::path project; ///< Empty for the breakpoints without one.
        std::vector<debug::Breakpoint> breakpoints;
        bool unsaved = false; ///< The file could not be written, so what is here counts.

        bool Has(const std::filesystem::path& file) const;
    };

    std::filesystem::path FileOf(const Store& store) const;
    void Read(Store& store);
    void Write(Store& store) const;
    std::vector<Store*> Present();
    void Collect();

    std::filesystem::path folder_;
    Store loose_;
    std::vector<Store> projects_;
    std::vector<debug::Breakpoint> breakpoints_; ///< Of the open projects, each one once.
    std::vector<std::wstring> watches_;
};
