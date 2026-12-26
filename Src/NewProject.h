#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "Unit.h"

/// New projects, as C++Builder makes them: for Windows, with Debug and Release.
namespace newproject {

enum class Kind { Vcl, Package, Library, Console, WinApi, StaticLibrary };

/// The files of a project, the .cbproj last. Nothing is written.
///
/// @param project  The path of the .cbproj. The other files are next to it.
/// @param guid     In braces.
std::vector<unit::File> Create(Kind kind, const std::filesystem::path& project, const std::wstring& guid);

} // namespace newproject
