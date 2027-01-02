#pragma once

#include <filesystem>
#include <string>

/// Copies of the settings in a folder that several computers can share, as in WinAlign. Each computer has a folder of
/// its own in there, with its name, in which the files have the same names as in the folder of the settings. So both can be
/// compared as folders.
///
/// It has the files that the user has made or chosen: CbprojEditor.ini, .tools, .colors, .searches and .starts, and the
/// folder Visualizers. What the application only remembers, such as the visited places, and the data of the chat are
/// not part of it, nor is the API key for Claude, which is not in a file, see ClaudeKey.h.
namespace SettingsBackup {

/// The one of this computer, in the folder of Settings::LoadBackupFolder().
std::filesystem::path Folder();

/// Replaces the files of the last backup. What is no longer there stays in the backup. Returns the reason if that
/// fails, otherwise an empty string.
std::wstring Save();

/// Opens the backup and the settings in Beyond Compare. Returns the reason if that fails, otherwise an empty string.
std::wstring Compare();

} // namespace SettingsBackup
