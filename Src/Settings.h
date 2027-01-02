#pragma once

#include <windows.h>

#include <array>
#include <filesystem>
#include <vector>

#include "CodeStyles.h"
#include "NavigationHistory.h"
#include "OutputColors.h"
#include "SidePages.h"
#include "Theme.h"
#include "ToolCommand.h"

/// What Find Symbol lists.
struct SymbolOptions {
    bool projects = true;  ///< Only from the files of the projects, not from other headers.
    bool fuzzy    = false; ///< The letters of the name may have others between them.
    bool classes  = false; ///< Only classes, enumerations and other types.

    bool operator==(const SymbolOptions&) const = default;
};

/// What Find References shows.
struct ReferenceOptions {
    bool uncertain = true; ///< Also what may be something else with the same name.
    bool texts = false;    ///< Also the name in comments and strings.
};

/// What the application remembers, in %LOCALAPPDATA%\CbprojEditor\CbprojEditor.ini:
///
///     [Window]
///     X=100
///     Y=100
///     Width=1400
///     Height=900
///     Maximized=0
///     ScriptWidth=700
///     ScriptHeight=600
///     [View]
///     Theme=system
///     TreeWidth=320
///     RightWidth=400
///     Output=0
///     OutputHeight=200
///     OutputFind=1
///     Monitor=1
///     MonitorShare=45
///     TextZoom=0
///     MiniMap=1
///     MiniMapWidth=60
///     Designer=1
///     StructureHeight=35
///     FormGrid=1
///     FormGuidelines=1
///     LockControls=0
///     Suggestions=1
///     QuickInfo=1
///     CloseBrackets=1
///     ClaudeContinues=0
///     ClaudeSuggestsEdits=0
///     OutlineComments=1
///     WordWrap=0
///     TabWidth=4
///     ShowSpaceTab=0
///     ShowLineEnds=0
///     ShowIndentGuides=0
///     Filesystem=0
///     LeftPage=Projects
///     RightPage=Properties
///     LeftSide=1
///     RightSide=1
///     PagesOnRight=WorkingFiles,Changes,Properties,Chat,Outline
///     PagesOnLeft=Projects,Filesystem,Searches
///     Floating=Filesystem,Output
///     FloatingOpen=Filesystem
///     FloatFilesystem=200,150,500,700
///     ProjectsByName=0
///     SearchContents=0
///     SearchRequires=1
///     UnitsOfGroup=0
///     SymbolsOfProjects=1
///     SymbolsFuzzy=0
///     SymbolsClasses=0
///     ReferencesUncertain=1
///     ReferencesTexts=0
///     CheckForUpdates=1
///     HistoryLength=200
///     Toolbars=File,Navigation,Run;Build,Search,View
///     HiddenToolbars=Navigation
///     HiddenButtons=Save,CleanAll
///     [Toolbars 1920x1080 MY-PC]
///     Toolbars=File,Navigation,Run;Build,Search,View
///     HiddenToolbars=Navigation
///     HiddenButtons=Save,CleanAll
///     [Explorer]
///     Root1=C:\Projects
///     FilterMatchCase=0
///     FilterRegex=0
///     Flat=0
///     MatchCase=0
///     WholeWord=0
///     SearchRegex=0
///     [Recent]
///     File1=C:\Projects\Sample.groupproj
///     [FloatingFiles]
///     File1=1,200,150,900,700,C:\Projects\Unit1.cpp
///     [Chat]
///     Url=https://claude.ai/new
///     [Environment]
///     BDSLIB=C:\Program Files (x86)\Embarcadero\Studio\37.0\lib
///     [Backup]
///     Folder=P:\Sachen\Settings\CbprojEditor
///     [Claude]
///     Model=claude-opus-5-6
///     Url=https://api.anthropic.com
///
/// Theme is system, light or dark. The widths and OutputHeight are at 96 DPI, and TextZoom is in points, added to the
/// font size of the file view. Zoom is from versions with a smaller font. Designer is 1 if form files are shown in the designer and not as text;
/// StructureHeight is in percent, like MonitorShare, the part of the output that the build monitor takes. FormGrid is for the dots, FormGuidelines for the lines where controls line up.
/// HistoryLength is the number of places that NavigationHistory keeps, in files of its own in the same folder.
/// Toolbars has the rows with the toolbars, also the hidden ones, and HiddenButtons are those that the user has removed from
/// them, see MainWindowToolbar.cpp for the names. Each computer has a section of its own for each resolution of a monitor
/// that the window was on. Those in the section View are the last ones that were used, with which another resolution
/// starts.
/// LockControls is 1 if the designer neither moves nor resizes them. Suggestions is 1 if they open while C++ is typed, and
/// QuickInfo if a name under the mouse shows its declaration. CloseBrackets is 1 if typing an opening bracket or quote adds
/// the closing one. ClaudeContinues is 1 if Claude is asked for the code that follows whenever the user pauses, and
/// ClaudeSuggestsEdits if it is asked for the next change after each one.
/// OutlineComments is 1 if the outline shows comments. LeftPage and RightPage are those on top,
/// LeftSide and RightSide are 1 if the side is shown, and PagesOnRight has its pages, see SidePages. PagesOnLeft tells
/// a page that was moved there from one that the version before did not have: until then the properties had a pane of
/// their own, with Properties and PropertiesWidth. Filesystem is 1 if the commands are for that
/// page and not for the projects. Before there was a right side, Filesystem and Searches told the page on the left. The
/// saved searches are in CbprojEditor.searches, see SavedSearches. Floating has the panels with a window of their own,
/// FloatingOpen those pages of them whose window is open. FloatFilesystem and the like are the place and the size of these
/// windows in pixels, which also stay when the panel is docked again.
/// FloatingFiles has the same for the files that had a window of their own, the latest first, with a 1 before it if the
/// file gets that window again when it is opened, and not if it was docked in the meantime.
/// ProjectsByName is 1 if a group shows its projects by name and not in the order in which they are built. The roots
/// of the explorer are there only if the user has chosen some. ScriptWidth and
/// ScriptHeight are those of the dialog for a script, at 96 DPI. The tools are in a file of their own next to this
/// one, CbprojEditor.tools, see ToolFile, and the colors of the build output in CbprojEditor.colors, see OutputColors.
/// CbprojEditor.starts has the start parameters that the projects had, see StartHistory.h.
/// The API key for Claude is not in the file, see ClaudeKey.h. Url is only read; it is for a gateway that is in front of the API.
/// That in the section Chat is the page of the chat, see ChatView, and only read as well.
/// Folder in the section Backup is there only if it is not the default, see SettingsBackup.h.
/// BDSLIB is only read, never written; without it the folder is looked up, see BdsLibFolder().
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
    int treeWidth = 320;
    int rightWidth = 400;        ///< Of the pages on the right.
    bool output = false;         ///< The pane with the output of the last build.
    int outputHeight = 200;
    bool outputFind = true;      ///< The search bar above the output.
    bool monitor = true;         ///< The build monitor beside the output; hidden with it.
    int monitorShare = 45;       ///< Of the width of both, in percent.
    int zoom = 0;
    bool miniMap = true;
    int miniMapWidth = 60;
    bool designer = true;        ///< For form files; otherwise their text.
    int structureHeight = 35;    ///< Of the panel beside the designer, in percent.
    bool formGrid = true;        ///< The dots; the grid is always there.
    bool formGuidelines = true;
    bool lockControls = false;   ///< In the designer, for all forms.
    bool suggestions = true;     ///< In C++, while the user types.
    bool quickInfo = true;       ///< The declaration of a name under the mouse.
    bool closeBrackets = true;   ///< Typing an opening bracket or quote adds the closing one.
    bool claudeContinues = false; ///< Claude is asked when the user pauses, which sends code without a command.
    bool claudeSuggestsEdits = false; ///< Likewise for the next change.
    bool outlineComments = true; ///< The outline shows them, too.
    TextOptions text;
    SidePages pages;
    bool outputFloats = false;     ///< It is in a window of its own, with the build monitor.
    bool referencesFloat = false;  ///< Likewise the list of references.
    bool debugFloats = false;      ///< Likewise the pane of the debugger.
    bool stacksFloat = false;      ///< Likewise the picture of the calls of all threads.
    bool parallelStacks = true;    ///< That one comes with the debugger.
    bool stopAtExceptions = true;  ///< The debugger, also at those that the program handles.
    bool externalCode = true;      ///< It shows the calls without source.
    std::array<RECT, kPanels> floatBounds{}; ///< Of these windows, on the screen; empty if there was none yet.
    bool filesystem = false;     ///< What is selected on that page counts; otherwise in the project tree.
    bool projectsByName = false; ///< In a group; otherwise in the order in which they are built.
    bool searchContents = false; ///< The filter of the project tree searches the files as well.
    bool searchRequires = true;  ///< It searches the nodes "Requires" as well.
    bool unitsOfGroup = false;   ///< Search for Units lists those of all projects.
    SymbolOptions symbols;       ///< Of Find Symbol.
    ReferenceOptions references; ///< Of Find References.
    bool checkForUpdates = true; ///< By itself, see Updater.
    int historyLength = NavigationHistory::kDefaultLength;
    bool unversioned = false;    ///< The page with the pending changes shows files that are not versioned.
    bool ignored = false;        ///< Likewise those that are ignored.
};

/// The page of the chat, and where its cookies and its cache are.
std::wstring ChatUrl();
std::filesystem::path ChatFolder();

/// The names are in MainWindowToolbar.cpp.
struct Toolbars {
    std::vector<std::vector<std::wstring>> rows; ///< From the top, each from left to right; also those that are hidden.
    std::vector<std::wstring> hidden;
    std::vector<std::wstring> hiddenButtons;
};

/// The tab with the folders, see ExplorerView.
struct Explorer {
    std::vector<std::filesystem::path> roots; ///< Empty for the folders of the open projects.
    bool filterMatchCase = false;
    bool filterRegex = false;
    bool flat = false;
    bool matchCase = false;
    bool wholeWord = false;
    bool searchRegex = false;
};

constexpr size_t kMaxRecent = 10;

std::filesystem::path File();

/// Moves a window onto a monitor that is there.
Window LoadWindow();
void SaveWindow(HWND hwnd);
/// Of a window when it is neither maximized nor minimized, on the screen.
RECT NormalBounds(HWND hwnd);
/// Moves the bounds of a window onto a monitor that is there, and makes them small enough for it.
RECT OntoMonitor(const RECT& bounds);

View LoadView();
void SaveView(const View& view);

/// @param screen  The resolution and the computer. A new one gets the last toolbars that were used.
Toolbars LoadToolbars(const std::wstring& screen);
void SaveToolbars(const std::wstring& screen, const Toolbars& toolbars);

Explorer LoadExplorer();
void SaveExplorer(const Explorer& explorer);

/// The latest first.
std::vector<std::filesystem::path> LoadRecent();
/// Puts the files at the top, in their order.
void AddRecent(const std::vector<std::filesystem::path>& files);
void RemoveRecent(const std::filesystem::path& file);
void ClearRecent();

constexpr size_t kMaxWorkingFolders = 200;

/// The folder in which the state of version control matters, as the user has chosen it for a group or a project; empty if it
/// is to be found by itself.
std::filesystem::path LoadWorkingFolder(const std::filesystem::path& group);
void SaveWorkingFolder(const std::filesystem::path& group, const std::filesystem::path& folder);

constexpr size_t kMaxFloatingFiles = 100;

/// A file that has or had a window of its own.
struct FloatingFile {
    std::filesystem::path path;
    RECT bounds{};         ///< Of the window, on the screen in pixels.
    bool floating = false; ///< It gets that window again when it is opened.
};
/// The latest first.
std::vector<FloatingFile> LoadFloatingFiles();
/// Puts the file at the top, or in its place if it is there already.
void SaveFloatingFile(const FloatingFile& file);

/// The file of the saved searches, see SavedSearches.
std::filesystem::path SearchesFile();

/// The file with the values with which the projects were started, see StartHistory.h.
std::filesystem::path StartsFile();

constexpr size_t kMaxTools = 50;

/// For all projects, in the order of the menu.
std::vector<Tool> LoadTools();
/// Returns the reason if that fails, otherwise an empty string.
std::wstring SaveTools(const std::vector<Tool>& tools);

/// Of the output of a build. The defaults if the file cannot be read; saving will tell.
OutputColors LoadOutputColors();
/// Returns the reason if that fails, otherwise an empty string.
std::wstring SaveOutputColors(const OutputColors& colors);

/// Of the dialog for a script, at 96 DPI; 0 if it had none yet.
SIZE LoadScriptSize();
void SaveScriptSize(SIZE size);
/// Likewise that of the windows for the changes by Claude.
SIZE LoadClaudeSize();
void SaveClaudeSize(SIZE size);

/// Which one of claude::kModels answers.
size_t LoadClaudeModel();
void SaveClaudeModel(size_t model);
/// Of the API, without a slash at the end.
std::wstring LoadClaudeUrl();

/// Where the backups of the settings of all computers are, see SettingsBackup.h.
std::filesystem::path LoadBackupFolder();
void SaveBackupFolder(const std::filesystem::path& folder);

/// The folder with the libraries of C++Builder, if it is set.
std::filesystem::path LoadBdsLib();

} // namespace Settings
