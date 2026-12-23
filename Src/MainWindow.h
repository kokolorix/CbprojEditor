#pragma once

#include <windows.h>
#include <commctrl.h>

#include <filesystem>

#include "ProjectTree.h"
#include "PropertyPanel.h"

/// The application window: menu, toolbar, project tree, splitter and properties.
class MainWindow {
public:
    MainWindow() = default;
    ~MainWindow();
    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    bool Create(HINSTANCE instance);
    HWND Handle() const { return hwnd_; }

    /// Reads a .cbproj or .groupproj and shows it. On an error the current content stays.
    void Open(const std::filesystem::path& file);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool CreateControls();
    void ApplyDpi();
    void Layout();
    void OnCommand(int id);
    void OpenWithDialog();
    void ShowPropertyMenu(POINT point);
    void CloseFile();
    void UpdateState();

    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }
    RECT SplitterRect() const;

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND toolbar_ = nullptr;
    ProjectTree tree_;
    PropertyPanel properties_;
    HIMAGELIST icons_ = nullptr;
    HFONT font_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    int treeWidth_ = 320; ///< At 96 DPI, so it survives a change of monitor.
    int dragOffset_ = 0;  ///< Cursor to splitter edge while dragging, in pixels.

    std::filesystem::path file_; ///< The open file; empty if there is none.
};
