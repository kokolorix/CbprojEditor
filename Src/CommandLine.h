#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

/// What the program is started with: the group and the projects to open, and the place to go to.
struct CommandLine {
    std::vector<std::filesystem::path> files; ///< The .groupproj and .cbproj files to open.
    std::filesystem::path project; ///< The one to go to; empty for the first one with the file.
    std::filesystem::path file;    ///< To show; empty for the project itself.
    std::optional<size_t> line;    ///< From 1, as in the status bar.
    std::optional<size_t> column;  ///< Likewise; only with a line.
    bool help = false;
    std::wstring error; ///< What is wrong with the arguments; empty if they are fine.

    bool Empty() const { return files.empty() && file.empty(); }

    /// Without the name of the program. Relative paths refer to the current directory.
    static CommandLine Parse(const std::vector<std::wstring>& arguments);
    /// From which Parse() makes the same in a process with another current directory.
    std::vector<std::wstring> Arguments() const;
    /// Explains the arguments.
    static const wchar_t* Usage();
};
