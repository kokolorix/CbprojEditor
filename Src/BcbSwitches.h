#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "MsBuild.h"
#include "Xml.h"

/// The switches that C++Builder passes to its compiler and linkers. Nothing about them is known here:
/// CodeGear.Cpp.Targets of the installation tells which property is which parameter of a tool, and the
/// descriptions in Borland.Build.Tasks.Cpp.dll how a parameter becomes a switch.
namespace bcb {

/// For a configuration, or for a single file only the first one.
struct Switches {
    std::wstring compiler;
    std::wstring linker;
    std::wstring startupObjects; ///< This and the following ones are for ilink32 only.
    std::wstring objects;
    std::wstring librariesBefore;
    std::wstring libraries;
};

/// Can be used from any thread.
class SwitchReader {
public:
    /// @param root  The folder of the installation, with "bin" in it.
    SwitchReader(msbuild::Files& files, std::filesystem::path root) : files_(files), root_(std::move(root)) {}

    /// Throws xml::Error if the installation does not have what it takes.
    ///
    /// @param platform  Win32 or Win64x.
    /// @param file      A source with settings of its own, as the project names it, or empty.
    Switches Read(const std::filesystem::path& project, const std::wstring& configuration,
                  const std::wstring& platform, const std::wstring& file = {});

private:
    enum Tool { Compiler, Linker32, Linker64, Tools };
    struct Description {
        std::vector<std::pair<std::wstring, std::wstring>> parameters; ///< With the expression for each.
        xml::Node options;
    };
    const Description& Describe(Tool tool);

    msbuild::Files& files_;
    std::filesystem::path root_;
    std::mutex mutex_;
    std::unique_ptr<Description> tools_[Tools];
};

} // namespace bcb
