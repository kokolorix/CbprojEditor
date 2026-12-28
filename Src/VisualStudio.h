#pragma once

#include <windows.h>

#include <filesystem>
#include <memory>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

#include "Project.h"

/// Generates a solution (.slnx) and projects (.vcxproj, .vcxproj.filters, .vcxproj.user) for Visual Studio
/// from a group of C++Builder. The .cbproj files stay the ones to change.
///
/// A file next to the group or in a folder above it, CbprojEditor.VisualStudio.json, tells what is special
/// about the source tree. The README describes it.
namespace vs {

struct Request {
    std::filesystem::path group;    ///< Empty if the projects are in none.
    std::vector<std::filesystem::path> projects; ///< Those of the group, or what is open without one.
    std::filesystem::path only;     ///< Only this project is generated, and no solution; empty for all.
    std::filesystem::path solution; ///< The .slnx.
    bool replace = false;           ///< Also files that something else has made, see Report::foreign.
    /// Only a project that is missing or older than its .cbproj, and the solution only if it is missing, older than the
    /// group, or if one of its projects is generated. A file that turns out to be right gets the current time, so that it is
    /// not looked at again.
    bool outdatedOnly = false;
};

/// What Visual Studio can build, and the platform of C++Builder that this is.
struct Target {
    std::wstring configuration;
    std::wstring platform; ///< Win32 or x64.
    std::wstring bdsPlatform;
};

struct Report {
    std::vector<std::filesystem::path> written; ///< New ones and those with another content.
    size_t unchanged = 0; ///< Files that were right already.
    /// Projects and the solution that would change, but do not come from this program, so they were left alone.
    std::vector<std::filesystem::path> foreign;
    size_t projects = 0;
    std::vector<std::wstring> makefiles; ///< Those that the toolset in the settings cannot build, with the reason.
    std::vector<std::wstring> notes;
    std::vector<std::wstring> errors;    ///< What could not be generated.
    std::vector<Target> targets;         ///< Of the projects that were generated, each one once.
    bool canceled = false;
};

/// The devenv.com of the installed Visual Studio, the newest one that has the platform toolset CppBuilder, otherwise the
/// newest one. Empty if there is none.
std::filesystem::path FindDevenv();

/// Writes the solution that devenv.com gets, next to the one of the group: the same without the settings of the extension
/// VisualSVN, which end devenv.com with an error. Throws xml::Error.
void WriteBuildSolution(const std::filesystem::path& solution, const std::filesystem::path& file);
/// Likewise one with a single project. Without a solution, devenv.com takes one that it finds above the project, or names
/// the platforms in another way.
///
/// @param project  The .vcxproj.
void WriteBuildSolution(const std::filesystem::path& project, const std::vector<Target>& targets,
                        const std::filesystem::path& file);

/// Never throws. The projects are read and written on several threads. A file whose content is the same is
/// not touched, so that it keeps its time and Visual Studio does not load it again, see also Request::outdatedOnly.
Report Generate(const Request& request, LoadProgress& progress, const std::stop_token& stop);

/// Generates on a thread of its own, so that the window stays responsive.
class Generator {
public:
    ~Generator() { Cancel(); }

    /// When done, the window gets the message; Take() then returns the report.
    void Start(Request request, HWND window, UINT message);
    /// Asks to stop after the projects in work. The message arrives nevertheless.
    void Stop() { thread_.request_stop(); }
    /// Stops and waits. The message may still arrive, but Take() returns nullptr.
    void Cancel();
    bool Running() const { return thread_.joinable(); }

    /// The report, or nullptr if the message belongs to a canceled run.
    std::unique_ptr<Report> Take(WPARAM run);
    const LoadProgress& Progress() const { return progress_; }

private:
    LoadProgress progress_;
    std::unique_ptr<Report> report_; ///< Written by the thread, read after joining it.
    WPARAM run_ = 0;                 ///< Tells the messages of successive runs apart.
    std::jthread thread_;
};

} // namespace vs
