#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

#include "Debugger.h"

/// The breakpoints and the watches, which stay for the next session of the debugger and the next start of this program.
///
/// `Debug.txt` next to the settings has them for all projects. It is shared by all instances of the program, so a change is
/// made in the present file, not in what was read once. Each line has fields separated by tabs, in UTF-8:
///
///     "breakpoint", line from 1, path
///     "watch", expression
class DebugFile {
public:
    /// @param folder  Of the settings.
    explicit DebugFile(std::filesystem::path folder);

    const std::vector<debug::Breakpoint>& Breakpoints() const { return breakpoints_; }
    /// Of a file, in their order and from 1.
    std::vector<size_t> Lines(const std::filesystem::path& file) const;
    /// Replaces those of a file. Returns false if there was nothing to do.
    bool SetLines(const std::filesystem::path& file, const std::vector<size_t>& lines);
    void RemoveBreakpoints();

    const std::vector<std::wstring>& Watches() const { return watches_; }
    void SetWatches(std::vector<std::wstring> watches);

private:
    void Read();
    void Write() const;

    std::filesystem::path folder_;
    std::vector<debug::Breakpoint> breakpoints_;
    std::vector<std::wstring> watches_;
};
