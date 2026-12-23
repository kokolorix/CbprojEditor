#pragma once

#include <windows.h>
#include <commctrl.h>

#include <filesystem>
#include <string>
#include <vector>

#include "FileView.h"
#include "Loader.h"
#include "ProjectTree.h"
#include "PropertyPanel.h"
#include "Settings.h"
#include "SettingsPage.h"

/// The application window: menu, toolbar, project tree, file, properties and status bar.
class MainWindow {
public:
    MainWindow() = default;
    ~MainWindow();
    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    /// Shows the window as well, where it was the last time.
    bool Create(HINSTANCE instance, const Settings::View& view, int showCommand);
    HWND Handle() const { return hwnd_; }

    /// Reads .cbproj or .groupproj files in the background and then shows them, several in a
    /// temporary group. Until then, and on an error, the current content stays.
    void Open(std::vector<std::filesystem::path> files);
    /// Likewise, but adds their projects to the current content, which becomes a temporary group.
    void Add(std::vector<std::filesystem::path> files);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool CreateControls();
    void ApplyDpi();
    void ApplyTheme();
    void UpdateIcons();
    void SaveView();
    void ApplyTextOptions();
    void FillRecentMenu();
    void Layout();
    void OnCommand(int id);
    std::vector<std::filesystem::path> AskForFiles(const wchar_t* title);
    void Load(LoadRequest request);
    void ShowPropertyMenu(POINT point);
    void CloseFile();
    void OnLoaded(WPARAM run);
    void CancelLoading();
    void ShowProgress();
    void HideProgress();
    void SetStatus(const std::wstring& text);
    void UpdateState();
    void ShowSelection();
    void ShowProperties(bool show);
    void ShowMiniMap(bool show);
    void UpdateFindCommands();

    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }
    RECT TreeSplitterRect() const;
    RECT PropertiesSplitterRect() const;
    void StartDragging(POINT point);
    void Drag(POINT point);

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND toolbar_ = nullptr;
    ProjectTree tree_;
    FileView file_; ///< In the middle; empty while the selected node has no file.
    PropertyPanel properties_;
    HWND status_ = nullptr;
    HWND progress_ = nullptr; ///< In the status bar, visible while loading.
    HIMAGELIST icons_ = nullptr;
    HFONT font_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    Settings::View view_; ///< The widths are at 96 DPI, so they survive a change of monitor.
    enum class Splitter { None, Tree, Properties };
    Splitter dragging_ = Splitter::None;
    int dragOffset_ = 0;  ///< Cursor to splitter edge while dragging, in pixels.

    LoadRequest open_;           ///< What is open, for reading it again; no files if there is nothing.
    std::wstring summary_;       ///< The status text while nothing is loading.
    Loader loader_;
    SettingsPage settingsPage_;
    HMENU recentMenu_ = nullptr; ///< File > Recent Files.
    std::vector<std::filesystem::path> recent_; ///< Its entries, read when it opens.
};
