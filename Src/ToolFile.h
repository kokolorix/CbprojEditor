#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "ToolCommand.h"

/// What CbprojEditor keeps in an XML file: the tools, and for a project also what is active in it.
struct ToolFile {
    std::wstring configuration; ///< Such as "Release"; empty for the one that the project names itself.
    std::wstring platform;      ///< MSBuild name, such as "Win64x"; likewise.
    std::vector<Tool> tools;

    bool Empty() const { return configuration.empty() && platform.empty() && tools.empty(); }
};

/// The file next to a project, as C++Builder has its .cbproj.local there: "Sample.cbproj.editor".
std::filesystem::path EditorFile(const std::filesystem::path& project);

/// Empty if there is no such file. Throws xml::Error if it cannot be read.
ToolFile ReadToolFile(const std::filesystem::path& file);

/// Changes the file, which is made if it is missing and deleted if nothing is left in it. One that cannot be read
/// stays as it is. Returns the reason if that fails, otherwise an empty string.
std::wstring ChangeToolFile(const std::filesystem::path& file, const std::function<void(ToolFile&)>& change);
