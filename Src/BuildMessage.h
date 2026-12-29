#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

/// A line that a compiler or a linker writes about a place in a file.
struct BuildMessage {
    std::wstring file; ///< As it is in the line, so it can be relative to the folder of the project.
    size_t line = 0;   ///< From 1 on.
    size_t column = 1; ///< Likewise; 1 if the line has none.
    std::wstring project; ///< The path of the project, which MSBuild puts at the end; empty if it is not there.
};

/// Understands "File.cpp(12,5): ..." of MSBuild and "[bcc64x Error] File.cpp:12:5: ..." of C++Builder, both also after
/// the "3>" that Visual Studio puts before each line of a project. Nothing if the line names no place.
std::optional<BuildMessage> ParseBuildMessage(std::wstring_view line);

/// Which project of the solution the line is about, as in "3>..."; empty if it does not say so.
std::wstring_view BuildNumber(std::wstring_view line);

/// Such as "File.cpp(5,14): error C2065: ..." or "[bcc64x Error] ...". The word is the same in all languages.
bool IsBuildError(std::wstring_view line);
