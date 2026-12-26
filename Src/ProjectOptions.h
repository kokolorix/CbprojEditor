#pragma once

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Project.h"

/// The options of a project for its configurations and platforms: what applies on a level, where it comes from,
/// and changes to it. A level is a configuration or "Base" with a platform or without one, see PropertySection::level.
namespace options {

/// The build events, in the order in which C++Builder writes them.
inline constexpr std::array kEvents{L"PreBuildEvent", L"PreLinkEvent", L"PostBuildEvent"};

/// Whether C++Builder knows it as one of these or as one that goes with them.
bool IsEventProperty(std::wstring_view name);

/// The keys of the level itself and of those it derives from, in the order in which their values apply.
///
/// @param platform  Empty for all platforms.
std::vector<std::wstring> LevelsOf(const ProjectLevels& levels, const std::wstring& configuration,
                                   const std::wstring& platform);

/// What a build event runs on a level. On each level the text can name the one before, as in "$(PreBuildEvent)".
struct Event {
    std::wstring commands; ///< One on each line.
    bool cancelOnError = true;

    bool operator==(const Event&) const = default;
};
Event EventOf(const ProjectLevels& levels, const std::wstring& configuration, const std::wstring& platform,
              const wchar_t* event);

/// The commands that a level sets itself.
struct Commands {
    std::wstring text;
    bool inherited = true; ///< Those of the levels before run after them.
};
Commands SplitCommands(const std::wstring& value, const wchar_t* event);
std::wstring JoinCommands(const Commands& commands, const wchar_t* event);

/// An entry of a list such as VerInfo_Keys: "CompanyName=Me".
struct Pair {
    std::wstring name;
    std::wstring value;
    bool plain = false; ///< There is no "=" in it, such as in a macro.
};
std::vector<Pair> SplitPairs(std::wstring_view text);
std::wstring JoinPairs(const std::vector<Pair>& keys);

/// An entry of Custom_Styles, such as "Sky|VCLSTYLE|$(BDSCOMMONDIR)\Styles\Sky.vsf".
struct Style {
    std::wstring name; ///< Empty for something else, such as a macro.
    std::wstring text;
};
std::vector<Style> SplitStyles(std::wstring_view text);
std::wstring JoinStyles(const std::vector<Style>& styles);
/// The entry for a style that is linked into the program.
Style MakeStyle(const std::wstring& name, const std::wstring& file);

/// Major version, minor version, release and build.
using Version = std::array<int, 4>;
inline constexpr std::array kVersionNames{L"VerInfo_MajorVer", L"VerInfo_MinorVer", L"VerInfo_Release",
                                          L"VerInfo_Build"};
std::optional<Version> ParseVersion(std::wstring_view text);
std::wstring VersionText(const Version& version);

/// The options with the changes that are not in the file yet.
class Editor {
public:
    /// Throws xml::Error.
    Editor(std::filesystem::path project, std::string_view text, const UnsavedText& unsaved);

    const ProjectLevels& Levels() const { return levels_; }

    struct Level {
        std::wstring configuration; ///< Its key.
        std::wstring platform;      ///< Empty for all.
        std::wstring Key() const { return platform.empty() ? configuration : configuration + L'_' + platform; }
    };

    /// The value that applies on the level, with the default of C++Builder if there is none.
    std::wstring Get(const Level& level, const std::wstring& name) const;
    /// Without what the level sets itself.
    std::wstring Inherited(const Level& level, const std::wstring& name) const;
    /// What the level sets itself.
    std::optional<std::wstring> Own(const Level& level, const std::wstring& name) const;
    /// The levels below this one that set the property themselves, so that a change here does not reach them.
    std::vector<Level> SetBelow(const Level& level, const std::wstring& name) const;
    /// Replaces the macros as far as the project or C++Builder defines them.
    std::wstring Expand(const Level& level, const std::wstring& text) const;

    /// Sets the value. One that applies anyway is not written if the file does not have it on the level.
    void Set(const Level& level, const std::wstring& name, const std::wstring& value);
    /// Lets the inherited value apply again.
    void Reset(const Level& level, const std::wstring& name);
    /// Sets the numbers and the FileVersion among the keys, which is the one that gets into the program.
    void SetVersion(const Level& level, const Version& version);
    /// Sets the keys, and the numbers as FileVersion has them.
    void SetKeys(const Level& level, const std::vector<Pair>& keys);

    bool Changed() const { return !changes_.empty(); }
    /// The text of the project with the changes. Throws xml::Error.
    std::string Apply(std::string_view text, const UnsavedText& unsaved) const;

private:
    const std::wstring* InFile(const std::wstring& level, const std::wstring& name) const;
    std::optional<std::wstring> Own(const std::wstring& level, const std::wstring& name) const;

    std::filesystem::path project_;
    ProjectLevels levels_;
    /// By level and name; no value removes the property.
    std::map<std::pair<std::wstring, std::wstring>, std::optional<std::wstring>> changes_;
};

/// The default of C++Builder for a property on the pages of the dialog; empty for others.
std::wstring DefaultOf(std::wstring_view name);

/// The icon and the logos that C++Builder sets for a new project; empty for other properties.
std::wstring StandardPicture(std::wstring_view name);

} // namespace options
