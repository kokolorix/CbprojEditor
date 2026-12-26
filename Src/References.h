#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "Project.h"

/// The packages that a project requires: a package lists them as items, all others in the options for the linker.
namespace references {

struct Reference {
    std::wstring name;             ///< Of the package, without an extension.
    std::filesystem::path folder;  ///< Where its .bpi file is; empty if C++Builder looks there anyway.
    std::filesystem::path project; ///< The .cbproj that makes it; empty if a .bpi file was chosen.
    bool noLibrary = false;        ///< The project is known to make no static library.
};

/// Finds out what a .bpi file or the .cbproj of a package stands for. Throws xml::Error if it is no package.
///
/// @param text  Of the .cbproj; not used for a .bpi file.
/// @param user  The project that is to require it.
Reference Resolve(const std::filesystem::path& file, std::string_view text, const Project& user,
                  const UnsavedText& unsaved = {});

/// Adds the packages for all configurations and enabled platforms, and their folders to the library path. Where the
/// project is linked without runtime packages, it gets their static libraries. What is there already stays as it is.
/// Throws xml::Error.
///
/// @param text  Of the project, whose hash it must have.
std::string Add(std::string_view text, const Project& project, const std::vector<Reference>& references,
                const UnsavedText& unsaved = {});

/// Whether the project is linked with the static libraries of packages, for a configuration and an enabled platform
/// at least. Throws xml::Error.
bool UsesLibraries(std::string_view text, const std::filesystem::path& project, const UnsavedText& unsaved = {});

/// Removes a package from the options for the linker, on all levels. For an application or a DLL only, as those of
/// a package are items. The library path stays. Throws xml::Error.
std::string Remove(std::string_view text, const Project& project, const std::wstring& name,
                   const UnsavedText& unsaved = {});

} // namespace references
