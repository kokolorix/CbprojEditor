#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "Project.h"
#include "Unit.h"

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
///
/// @param cdata  A value that was not there or empty is written as a CDATA section.
std::string SetProperty(std::string_view text, const std::wstring& level, const std::wstring& name,
                        std::wstring_view value, bool cdata = false);

/// Removes a property from a level, wherever it is set there.
std::string RemoveProperty(std::string_view text, const std::wstring& level, const std::wstring& name);

/// Removes the elements at the positions: properties or files.
std::string RemoveElements(std::string_view text, const std::vector<size_t>& positions);

/// C++Builder keeps the build events twice: on their levels, and at the end of the file once more for each
/// configuration and platform, where MSBuild takes them from. Brings the second ones up to date after a change of
/// the first ones. Only what the change concerns is written, and nothing if there are no build events.
///
/// @param before  The text before the change.
/// @param after   The text with the change on the levels.
std::string UpdateBuildEvents(const std::filesystem::path& project, std::string_view before, std::string_view after,
                              const UnsavedText& unsaved = {});

/// Adds files, except those that are there already. A source file comes with its header and its form,
/// so that these are not added a second time. The other files keep their BuildOrder.
///
/// @param folder  The ID of the virtual folder they go to; empty for none.
/// @param read    For files that are not on the disk yet.
std::string AddFiles(std::string_view text, const std::filesystem::path& project,
                     const std::vector<std::filesystem::path>& files, const std::wstring& folder = {},
                     const unit::Reader& read = {});

/// Adds a virtual folder, by name among those next to it.
///
/// @param parent  The ID of the folder it goes to; empty for the top.
std::string AddFolder(std::string_view text, const std::wstring& parent, const std::wstring& id,
                      const std::wstring& name);

/// Gives a virtual folder another name. It stays where it is in the file.
std::string RenameFolder(std::string_view text, const std::wstring& id, const std::wstring& name);

/// Removes a virtual folder with those in it. Their files go to the folder above it.
std::string RemoveFolder(std::string_view text, const std::wstring& id);

/// Moves the files at the positions to a virtual folder, or out of theirs if the ID is empty.
std::string MoveToFolder(std::string_view text, const std::vector<size_t>& positions, const std::wstring& id);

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

/// Lets a project of a group depend on others, and puts them before it, as the target "Build" goes by the order only.
/// Projects that are not in the group are left out. Throws xml::Error if they would depend on each other in a circle.
std::string AddDependencies(std::string_view text, const std::filesystem::path& group,
                            const std::filesystem::path& project, const std::vector<std::filesystem::path>& others);

/// Puts the projects of a group into another order, which is the one in which they are built: in its list, their
/// targets, and in the targets that build all of them. What does not belong to one of the projects stays where it is.
std::string OrderProjects(std::string_view text, const std::filesystem::path& group,
                          const std::vector<std::filesystem::path>& order);

/// Sets the active project in the text of a .groupproj.local, see ActiveProjectFile(). Without a text it makes one.
std::string SetActiveProject(std::string_view text, const std::filesystem::path& project);

/// The path as a project or a group in the directory names it. It is the full path if it is on another drive.
std::wstring RelativePath(const std::filesystem::path& file, const std::filesystem::path& directory);

} // namespace ProjectEdit
