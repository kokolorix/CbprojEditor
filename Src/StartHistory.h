#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "Project.h"
#include "StudioVariables.h"

/// What the variables of C++Builder, with which a project is started, had as their values: the host application, the
/// parameters and the working directory, see StartOptions.
///
/// It is kept for each project in CbprojEditor.starts next to the settings, and not next to the project, since the
/// variables belong to the user as well.
struct StartValues {
    /// By name and as in the registry, those with the same name only once. Only what the project refers to.
    std::vector<std::pair<std::wstring, std::wstring>> variables;

    bool operator==(const StartValues&) const = default;
    /// Whether no variable has a value.
    bool Empty() const;
    /// nullptr if it has no value for the variable.
    const std::wstring* Find(const std::wstring& name) const;
};

constexpr size_t kMaxStarts = 30; ///< For each project.

/// The values that the variables of a project have among these.
StartValues ReadStartValues(const StartOptions& start, const studio::Variables& variables);

/// The latest first, for the variables that the project refers to now.
///
/// @param present  Its values now.
std::vector<StartValues> LoadStarts(const std::filesystem::path& file, const std::filesystem::path& project,
                                    const StartValues& present);

struct StartChange {
    std::filesystem::path project;
    StartValues before;
    StartValues now;
};

/// Puts the present values of projects at the top, and those before below them if they are not there yet.
///
/// @return The reason if that fails, otherwise an empty string.
std::wstring AddStarts(const std::filesystem::path& file, const std::vector<StartChange>& changes);
/// Forgets values that LoadStarts() has returned.
std::wstring RemoveStarts(const std::filesystem::path& file, const std::filesystem::path& project,
                          const StartValues& present, const std::vector<StartValues>& starts);
