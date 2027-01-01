#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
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

/// What C++Builder sets in "Base" for one of the platforms of Windows, by name.
///
/// @param pch  The header that is precompiled; empty for none.
std::vector<std::pair<std::wstring, std::wstring>> PlatformDefaults(Kind kind, std::wstring_view platform,
                                                                    const std::wstring& pch);

} // namespace newproject
