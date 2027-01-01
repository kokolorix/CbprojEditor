#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "UnitCode.h"

/// Finds what else in the projects uses a component of a form.
namespace code {

struct FileUses {
    std::filesystem::path path;
    std::vector<Use> uses;
};

/// Has to be safe for several threads. Returns false if there is no such file.
using ReadSource = std::function<bool(const std::filesystem::path& file, std::string& bytes)>;

/// Looks in sources and headers for members of the class, by the variable of the form, by other variables of the
/// class and in classes that derive from it, and in the forms that are derived from it or refer to it.
///
/// @param files  All files of the projects, but not those of the unit itself.
std::vector<FileUses> FindInFiles(const std::vector<std::filesystem::path>& files, const ReadSource& read,
                                  const std::string& className, const std::string& variable,
                                  const std::vector<std::string>& members);

/// Where sources, headers and forms name the class of a form or its variable.
///
/// @param files      All files of the projects, but not those of the unit itself.
/// @param inProject  Which of them belong to a project with the form. In another project a form can have the same name by
///                   chance, so there a file only counts if it includes the header, or if the header beside it does.
/// @param header     The name of that file.
std::vector<FileUses> FindForm(const std::vector<std::filesystem::path>& files,
                               const std::function<bool(const std::filesystem::path& file)>& inProject, const ReadSource& read,
                               const std::wstring& header, const std::string& className, const std::string& variable);

/// Which published methods of the class something else in the projects may use: by an object, in a class that derives
/// from it, or in a form that derives from it or contains it. In doubt a method counts as used.
///
/// @param files  Likewise.
std::vector<std::string> FindUsedMethods(const std::vector<std::filesystem::path>& files, const ReadSource& read,
                                         const std::string& className, const std::string& variable,
                                         const std::vector<std::string>& methods);

} // namespace code
