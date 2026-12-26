#pragma once

#include <windows.h>

#include <filesystem>
#include <optional>

#include "NewProject.h"

struct NewProject {
    newproject::Kind kind = newproject::Kind::Vcl;
    std::filesystem::path path; ///< Of the .cbproj, in a folder of its own that may not be there yet.
};

/// Asks for the kind, the name and the place of a new project. None of its files is there already.
///
/// @param folder  Where the folder of the project goes to, unless the user chooses another.
/// @return Nothing if the dialog was canceled.
std::optional<NewProject> AskForNewProject(HWND owner, const std::filesystem::path& folder);
