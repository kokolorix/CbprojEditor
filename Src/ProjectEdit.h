#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

/// Changes to the text of a .cbproj, .groupproj or .optset. Each function returns the new text, in which only
/// the lines concerned differ, so that the versions of a file can be compared. All of them throw
/// xml::Error if the change is not possible.
///
/// Positions are those of Property and SourceFile, read from the same text.
namespace ProjectEdit {

/// Sets the text of the element at the position.
std::string SetValue(std::string_view text, size_t position, std::wstring_view value);

/// Sets a property on a level, see PropertySection::level: changes it if it is there already,
/// otherwise adds it at the end. If the project has no settings for the level yet, their groups are
/// made as C++Builder makes them. In an option set the level is the condition of the group.
std::string SetProperty(std::string_view text, const std::wstring& level, const std::wstring& name,
                        std::wstring_view value);

/// Removes the elements at the positions: properties or files.
std::string RemoveElements(std::string_view text, const std::vector<size_t>& positions);

/// Adds files, except those that are there already. A source file comes with its header and its form,
/// so that these are not added a second time. The other files keep their BuildOrder.
std::string AddFiles(std::string_view text, const std::filesystem::path& project,
                     const std::vector<std::filesystem::path>& files);

/// Adds a copy of the elements of a unit, at the positions, for a unit of another name: with all their
/// settings, but with a BuildOrder of its own. The files are in the same folder.
std::string CloneUnit(std::string_view text, const std::vector<size_t>& positions, const std::wstring& unit,
                      const std::wstring& newUnit, const std::wstring& newForm);

/// Adds projects at the end of a group, except those that are there already.
std::string AddProjects(std::string_view text, const std::filesystem::path& group,
                        const std::vector<std::filesystem::path>& projects);

/// Removes a project from a group, with its targets and the dependencies on it.
std::string RemoveProject(std::string_view text, const std::filesystem::path& group,
                          const std::filesystem::path& project);

} // namespace ProjectEdit
