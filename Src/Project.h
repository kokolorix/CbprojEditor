#pragma once

#include <atomic>
#include <chrono>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

/// What a .cbproj or .groupproj contains, as far as the tree shows it.

struct Property {
    std::wstring name; ///< As in the file, such as "BCC_OptimizeForSpeed".
    std::wstring value;
    size_t position = kReadOnly; ///< Of its element in the file, for ProjectEdit.h.

    static constexpr size_t kReadOnly = static_cast<size_t>(-1);
};

struct PropertySection {
    std::wstring title;
    std::vector<Property> properties;
    /// The level of the project that the section shows: "Cfg_1_Win64x", or an empty key for the
    /// project itself. In an option set it is the condition of the group. Properties can be added to it.
    /// It may be empty as long as there are none.
    std::optional<std::wstring> level = {};
};

struct SourceFile {
    std::wstring name;               ///< File name without directory.
    std::wstring path;               ///< Full path, or the raw text if it contains MSBuild macros.
    std::vector<SourceFile> members; ///< A unit's files: source, form and header.
    std::vector<PropertySection> sections;
    std::vector<size_t> items;       ///< Positions of its elements in the project file; none if it has no own.
    std::wstring folder;             ///< The ID of its virtual folder; empty if it is in none.
    std::wstring directory;          ///< As the project names it, such as "..\Common"; empty for that of the project.
    bool mainSource = false;         ///< The project cannot do without it.
    bool modified = false;           ///< Differs from the file on the disk.
};

/// A folder that exists only in the project, to group its files.
struct VirtualFolder {
    std::wstring id; ///< A GUID in braces, by which the files name it.
    std::wstring name;
    std::vector<VirtualFolder> children;
    std::vector<PropertySection> sections;
};

/// An .optset file, whose options a configuration imports before it sets its own.
struct OptionSet {
    std::filesystem::path path;
    std::wstring name;                     ///< File name without directory.
    std::wstring error;                    ///< Why the file could not be read; empty if it was.
    bool modified = false;                 ///< Differs from the file on the disk.
    size_t hash = 0;                       ///< Of the text it was read from, see TextHash().
    std::vector<PropertySection> options;  ///< As a section with an empty title, or the condition as title.
    std::vector<PropertySection> sections; ///< What the tree node shows; only here they can be changed.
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

/// One of the options with which the debugger starts a program.
struct StartOption {
    std::wstring text;     ///< As the project has it, such as "$(Sample_Parameter)".
    std::wstring value;    ///< Without macros.
    std::wstring variable; ///< The one of C++Builder that it consists of, see StudioVariables.h; empty if it does not.

    bool operator==(const StartOption&) const = default;
};

struct StartOptions {
    StartOption host;
    StartOption parameters;
    StartOption folder; ///< The working directory.

    bool operator==(const StartOptions&) const = default;
};

struct Project {
    std::filesystem::path path;
    std::wstring name;                   ///< The target, such as "BcbWindow.exe".
    std::wstring error;                  ///< Why the project could not be read; empty if it was.
    std::wstring activeConfiguration;    ///< Chosen here, see EditorFile(), otherwise the one the project names.
    std::wstring activePlatform;         ///< Likewise. MSBuild name, such as "Win64x".
    std::wstring ownConfiguration;       ///< The one that the project names.
    std::wstring ownPlatform;            ///< Likewise.
    std::vector<BuildConfiguration> configurations; ///< Without "Base", which every one derives from.
    std::vector<TargetPlatform> platforms; ///< The enabled ones.
    std::vector<std::wstring> otherPlatforms; ///< Those that the project names as not enabled.
    std::vector<SourceFile> files;       ///< By name, as in C++Builder.
    std::vector<VirtualFolder> folders;  ///< Those of the files, in the order of the project file.
    std::vector<SourceFile> references;  ///< The .bpi and .lib files it is linked with, by name.
    std::vector<std::wstring> includeFolders; ///< Where the compiler looks for headers, of the active configuration.
    std::vector<PropertySection> sections;
    std::vector<PropertySection> baseSections;     ///< What "Base" sets, by platform.
    std::vector<OptionSet> baseOptionSets;
    std::vector<PropertySection> platformSections; ///< Which platforms are enabled.
    std::filesystem::path program;       ///< See ProgramPath(), for what is active.
    StartOptions start;                  ///< Likewise for what is active.
    std::vector<std::wstring> variables; ///< The macros in its options that it does not set itself, each one once.
    std::vector<PropertySection> packageSections; ///< How it is linked with packages; none for a package or a static library.
    bool runtimePackages = false;        ///< They are linked as such, for what is active, not as static libraries.
    bool package = false;                ///< Only a package lists what it requires.
    size_t hash = 0;                     ///< Of the text it was read from, see TextHash().
    bool modified = false;               ///< Differs from the file on the disk.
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
    size_t hash = 0;      ///< Of the text it was read from, see TextHash().
    bool modified = false; ///< Differs from the file on the disk.
};

/// How far loading a group is, readable from another thread.
struct LoadProgress {
    std::atomic<size_t> done = 0;
    std::atomic<size_t> total = 0; ///< 0 until the number of projects is known.
};

/// Tells whether a position still belongs to a text.
size_t TextHash(std::string_view text);

/// Reads a .cbproj. Throws xml::Error.
Project LoadProject(const std::filesystem::path& file);
/// The text of a file that is not saved yet, or nullptr if there is none.
using UnsavedText = std::function<const std::string*(const std::filesystem::path& file)>;
/// Likewise from a text that is not saved yet, and with such option sets.
Project LoadProject(const std::filesystem::path& file, std::string_view text, const UnsavedText& unsaved = {});
/// What the project sets for its active configuration and platform, with its option sets and without macros.
/// The text is that of the .cbproj. Throws xml::Error.
std::vector<Property> EvaluateProject(const Project& project, std::string_view text, const UnsavedText& unsaved = {});
/// What a project and its option sets set on each level, see PropertySection::level.
struct ProjectLevels {
    struct Configuration {
        std::wstring name;
        std::wstring key;
        std::wstring parent; ///< The key of the one it derives from; empty for "Base".
    };
    struct Platform {
        std::wstring name; ///< MSBuild name, such as "Win64x".
        bool enabled = false;
    };
    std::vector<Configuration> configurations;
    std::vector<Platform> platforms;                          ///< Win32 if the project names none.
    std::vector<Property> general;                            ///< For the project itself.
    std::map<std::wstring, std::vector<Property>> own;        ///< By level. The last one of a name wins.
    std::map<std::wstring, std::vector<Property>> optionSets; ///< Likewise, set before the project's own ones.
};
/// Throws xml::Error.
ProjectLevels ReadLevels(const std::filesystem::path& project, std::string_view text, const UnsavedText& unsaved = {});
/// The file that the project builds, by the rules of CodeGear.Cpp.Targets; empty if its folder is unknown.
std::filesystem::path TargetPath(const Project& project, const std::vector<Property>& evaluated);
/// What the debugger of C++Builder starts: the host application of the options, otherwise the program that the project
/// builds. Empty if there is neither, as for a library, or if it is for another system than Windows.
std::filesystem::path ProgramPath(const Project& project, const std::vector<Property>& evaluated);
/// The text of an option of the debugger. C++Builder escapes some characters in it, such as the quotation marks as "&quot;".
std::wstring DebuggerText(std::wstring_view value);
/// Never throws; the error is in the project.
Project LoadProjectOrError(const std::filesystem::path& file);

/// The paths of the projects in the text of a .groupproj. Throws xml::Error.
std::vector<std::filesystem::path> ProjectPaths(const std::filesystem::path& group, std::string_view text);

/// Reads a .groupproj and its projects. A project that cannot be read stays in the group with its
/// error set. Throws xml::Error if the group itself cannot be read. After a stop request the
/// remaining projects are missing.
ProjectGroup LoadProjectGroup(const std::filesystem::path& file, LoadProgress* progress = nullptr,
                              std::stop_token stop = {});

/// The file next to a .groupproj in which C++Builder keeps the active project, for each user.
std::filesystem::path ActiveProjectFile(const std::filesystem::path& group);
/// The index of the project that the text of that file names, otherwise of the first one.
size_t FindActiveProject(const ProjectGroup& group, std::string_view text);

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

/// Whether one of its configurations imports the file.
bool UsesOptionSet(const Project& project, const std::filesystem::path& file);

/// The folder with the ID, also below others, or nullptr.
const VirtualFolder* FindFolder(const std::vector<VirtualFolder>& folders, std::wstring_view id);

/// The configurations of a project, those that derive from others included, and its enabled platforms. They point into
/// the project; there are none if it could not be read.
std::vector<const std::wstring*> ConfigurationNames(const Project& project);
std::vector<const std::wstring*> PlatformNames(const Project& project);
/// The one of these names as the project writes it, or nullptr.
const std::wstring* FindName(const std::vector<const std::wstring*>& names, std::wstring_view name);

/// The name C++Builder shows for a platform: "Win64x" is "Windows 64-bit (Modern)".
std::wstring PlatformDisplayName(const std::wstring& platform);

/// Compares file names and MSBuild names, neither of which is case-sensitive.
bool EqualNoCase(std::wstring_view a, std::wstring_view b);
