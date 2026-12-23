#pragma once

#include <atomic>
#include <chrono>
#include <deque>
#include <filesystem>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

/// What a .cbproj or .groupproj contains, as far as the tree shows it.

struct Property {
    std::wstring name; ///< As in the file, such as "BCC_OptimizeForSpeed".
    std::wstring value;
};

struct PropertySection {
    std::wstring title;
    std::vector<Property> properties;
};

struct SourceFile {
    std::wstring name;               ///< File name without directory.
    std::wstring path;               ///< Full path, or the raw text if it contains MSBuild macros.
    std::vector<SourceFile> members; ///< A unit's files: source, form and header.
    std::vector<PropertySection> sections;
};

/// An .optset file, whose options a configuration imports before it sets its own.
struct OptionSet {
    std::filesystem::path path;
    std::wstring name;                     ///< File name without directory.
    std::wstring error;                    ///< Why the file could not be read; empty if it was.
    std::vector<PropertySection> options;  ///< As a section with an empty title, or the condition as title.
    std::vector<PropertySection> sections; ///< What the tree node shows.
};

struct BuildConfiguration {
    std::wstring name; ///< Such as "Release".
    std::vector<BuildConfiguration> children;
    std::vector<PropertySection> sections; ///< What this configuration sets itself, by platform.
    std::vector<OptionSet> optionSets;
};

struct TargetPlatform {
    std::wstring name;                     ///< MSBuild name, such as "Win64x".
    std::vector<PropertySection> sections; ///< What is set for this platform only, by configuration.
};

struct Project {
    std::filesystem::path path;
    std::wstring name;                   ///< The target, such as "BcbWindow.exe".
    std::wstring error;                  ///< Why the project could not be read; empty if it was.
    std::wstring activeConfiguration;
    std::wstring activePlatform;         ///< MSBuild name, such as "Win64x".
    std::vector<BuildConfiguration> configurations; ///< Without "Base", which every one derives from.
    std::vector<TargetPlatform> platforms; ///< The enabled ones.
    bool package = false;                ///< Its target is a .bpl.
    std::vector<SourceFile> files;       ///< In build order, those of a package by name as in C++Builder.
    std::vector<SourceFile> requiredPackages; ///< The .bpi files of a package, by name.
    std::vector<PropertySection> sections;
    std::vector<PropertySection> baseSections;     ///< What "Base" sets, by platform.
    std::vector<OptionSet> baseOptionSets;
    std::vector<PropertySection> platformSections; ///< Which platforms are enabled.
};

/// What the window shows: a group from a file, a temporary one or a project without a group.
struct ProjectGroup {
    enum class Kind {
        File,      ///< Read from a .groupproj.
        Temporary, ///< Holds projects opened together; it exists in memory only.
        Single     ///< Just one project, shown without a group around it.
    };
    static constexpr size_t kNoActive = static_cast<size_t>(-1);

    Kind kind = Kind::File;
    std::filesystem::path path; ///< Empty unless the kind is File.
    std::wstring name;
    std::deque<Project> projects; ///< A deque, as adding projects must not move those in the tree.
    size_t active = kNoActive;    ///< Index into projects.
    std::vector<Property> properties; ///< What the file sets.
    std::chrono::duration<double> loadTime{}; ///< For reading all projects, those added later included.
    std::vector<PropertySection> sections; ///< See DescribeGroup().
};

/// How far loading a group is, readable from another thread.
struct LoadProgress {
    std::atomic<size_t> done = 0;
    std::atomic<size_t> total = 0; ///< 0 until the number of projects is known.
};

/// Reads a .cbproj. Throws xml::Error.
Project LoadProject(const std::filesystem::path& file);

/// Reads a .groupproj and its projects. A project that cannot be read stays in the group with its
/// error set. Throws xml::Error if the group itself cannot be read. After a stop request the
/// remaining projects are missing.
ProjectGroup LoadProjectGroup(const std::filesystem::path& file, LoadProgress* progress = nullptr,
                              std::stop_token stop = {});

/// Reads projects into a temporary group, each one once. Those of a .groupproj are added one by
/// one. A file that cannot be read is in the group with its error set.
ProjectGroup LoadTemporaryGroup(const std::vector<std::filesystem::path>& files, LoadProgress* progress = nullptr,
                                std::stop_token stop = {});

/// A temporary group without projects.
ProjectGroup MakeTemporaryGroup();

/// Sets the group's sections from its other members. To be called after any change of those.
void DescribeGroup(ProjectGroup& group);

/// The number of projects that could not be read.
size_t FailedProjects(const ProjectGroup& group);

/// The name C++Builder shows for a platform: "Win64x" is "Windows 64-bit (Modern)".
std::wstring PlatformDisplayName(const std::wstring& platform);

/// Compares file names and MSBuild names, neither of which is case-sensitive.
bool EqualNoCase(std::wstring_view a, std::wstring_view b);
