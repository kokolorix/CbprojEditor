#pragma once

#include <windows.h>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

/// Notices a newer release on GitHub and installs it on request, taken over from ClipWatch. The
/// releases of kokolorix/CbprojEditor are the only source here; ClipWatch knows folders as well.
///
/// A check asks GitHub for the latest release that is neither a draft nor a pre-release. It is newer
/// if the version in its tag is larger than that of the running program. The first check runs 20
/// seconds after the start, the next ones every six hours, each on a thread of its own. One that
/// fails, for example offline or because there is no release yet, only shows in the dialog.
///
/// Installing downloads the ZIP for the platform, checks it against the SHA-256 that GitHub
/// publishes and the program in it against its CbprojEditor.version.json and the processor. The new
/// files are written next to the running program as <name>.new. Windows allows renaming a running
/// program, so the present files then become <name>.old, and the new ones take their places. The next
/// start removes the old ones.
namespace Updater {

/// Removes what an update has left behind, in the background.
void RemoveOldFiles();

/// Starts the checks.
///
/// @param changed  Called when the result of Available() or MenuText() may be another one.
void Start(bool automatic, std::function<void()> changed);
void Stop();

/// Whether it checks by itself; the dialog does it in any case.
bool Automatic();
void SetAutomatic(bool automatic);

/// True if there is a newer release, also if it is installed and waits for the next start.
bool Available();
/// For the command that opens the dialog, such as "Check for &Updates...".
std::wstring MenuText();

/// Shows the update dialog. Returns true if the program is to end and start again, because the new
/// version is installed.
bool ShowDialog(HWND owner);
/// Starts the program in the file of this one with the files to open. Returns the reason if that
/// fails, otherwise an empty string.
std::wstring StartAgain(const std::vector<std::filesystem::path>& files);

/// The version of the running program, such as "0.1.0.52".
std::wstring RunningVersion();
/// When the running program was built, in local time and in the format of the user.
std::wstring BuildTime();

} // namespace Updater
