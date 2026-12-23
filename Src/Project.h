#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

/// What a .cbproj or .groupproj contains, as far as the tree shows it.

struct SourceFile {
    std::wstring name;               ///< File name without directory.
    std::wstring path;               ///< Full path, or the raw text if it contains MSBuild macros.
    std::vector<SourceFile> members; ///< A unit's files: source, form and header.
};

struct BuildConfiguration {
    std::wstring name; ///< Such as "Release".
    std::vector<BuildConfiguration> children;
};

struct Project {
    std::filesystem::path path;
    std::wstring name;                   ///< The target, such as "BcbWindow.exe".
    std::wstring error;                  ///< Why the project could not be read; empty if it was.
    std::wstring activeConfiguration;
    std::wstring activePlatform;         ///< MSBuild name, such as "Win64x".
    std::vector<BuildConfiguration> configurations; ///< Without "Base", which every one derives from.
    std::vector<std::wstring> platforms; ///< Enabled platforms, by MSBuild name.
    std::vector<SourceFile> files;       ///< In build order.
};

struct ProjectGroup {
    std::filesystem::path path;
    std::wstring name;
    std::vector<Project> projects;
    size_t active = 0; ///< Index into projects.
};

/// Reads a .cbproj. Throws xml::Error.
Project LoadProject(const std::filesystem::path& file);

/// Reads a .groupproj and its projects. A project that cannot be read stays in the group with its
/// error set. Throws xml::Error if the group itself cannot be read.
ProjectGroup LoadProjectGroup(const std::filesystem::path& file);

/// The name C++Builder shows for a platform: "Win64x" is "Windows 64-bit (Modern)".
std::wstring PlatformDisplayName(const std::wstring& platform);

/// Compares file names and MSBuild names, neither of which is case-sensitive.
bool EqualNoCase(std::wstring_view a, std::wstring_view b);
