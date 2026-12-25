#pragma once

#include <filesystem>
#include <optional>

#include "TextFile.h"

/// Where the user is, was or wants to go, see MainWindow::GoTo().
struct Place {
    std::filesystem::path group;   ///< The project or group that is open there; empty if there is none.
    std::filesystem::path project; ///< That of the node; empty if there is none or it does not matter.
    std::filesystem::path file;    ///< Also a project, a group or an option set; empty for the node of the project.
    std::optional<TextPosition> position; ///< Without it a file that is shown already stays where it is.
    std::optional<bool> designer;  ///< Of a form file: whether the designer shows it or the text; otherwise as it was.
    bool filesystem = false;       ///< In that tab, not among the projects.
};
