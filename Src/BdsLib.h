#pragma once

#include <filesystem>
#include <string>

/// The folder with the libraries of C++Builder, which the IDE calls BDSLIB. Below it is a folder for
/// each platform, with one for each configuration: "win32\debug".
///
/// The first of these that is set wins:
/// 1. BDSLIB in the section [Environment] of the INI file
/// 2. the environment variable BDSLIB, which the IDE sets for the programs it starts
/// 3. "lib" below the environment variable BDS, which rsvars.bat sets
/// 4. "lib" below the root folder of the newest installation in the registry
///
/// Empty if there is none. It is looked up once and can be called from any thread.
const std::filesystem::path& BdsLibFolder();

/// The folder with what C++Builder shares among the users, such as its styles, which the IDE calls BDSCOMMONDIR.
/// Empty if it is unknown.
std::filesystem::path BdsCommonFolder();

/// Empty if it is not set.
std::wstring EnvironmentVariable(const wchar_t* name);
