#pragma once

#include <windows.h>

#include <filesystem>
#include <vector>

#include "CodeStyles.h"
#include "Theme.h"

/// What the application remembers, in %LOCALAPPDATA%\CbprojEditor\CbprojEditor.ini:
///
///     [Window]
///     X=100
///     Y=100
///     Width=1400
///     Height=900
///     Maximized=0
///     [View]
///     Theme=system
///     Properties=1
///     TreeWidth=320
///     PropertiesWidth=400
///     Zoom=0
///     MiniMap=1
///     MiniMapWidth=60
///     WordWrap=0
///     TabWidth=4
///     ShowSpaceTab=0
///     ShowLineEnds=0
///     ShowIndentGuides=0
///     [Recent]
///     File1=C:\Projects\Sample.groupproj
///     [Environment]
///     BDSLIB=C:\Program Files (x86)\Embarcadero\Studio\37.0\lib
///
/// Theme is system, light or dark. The widths are at 96 DPI, and Zoom is in points, added to the
/// font size of the file view. BDSLIB is only read, never written; without it the folder is looked up,
/// see BdsLibFolder().
///
/// Each function reads or writes only its own keys, so the rest of the file stays as it is, also
/// with several instances. Missing or unusable values are replaced by the defaults.
namespace Settings {

struct Window {
    RECT bounds{}; ///< Of the restored window; empty if there is nothing usable.
    bool maximized = false;
};

struct View {
    ThemeMode theme = ThemeMode::System;
    bool properties = true;
    int treeWidth = 320;
    int propertiesWidth = 400;
    int zoom = 0;
    bool miniMap = true;
    int miniMapWidth = 60;
    TextOptions text;
};

constexpr size_t kMaxRecent = 10;

std::filesystem::path File();

/// Moves a window onto a monitor that is there.
Window LoadWindow();
void SaveWindow(HWND hwnd);

View LoadView();
void SaveView(const View& view);

/// The latest first.
std::vector<std::filesystem::path> LoadRecent();
/// Puts the files at the top, in their order.
void AddRecent(const std::vector<std::filesystem::path>& files);
void RemoveRecent(const std::filesystem::path& file);
void ClearRecent();

/// The folder with the libraries of C++Builder, if it is set.
std::filesystem::path LoadBdsLib();

} // namespace Settings
