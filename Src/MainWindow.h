#pragma once

#include <windows.h>
#include <commctrl.h>

#include <filesystem>

#include "Loader.h"
#include "ProjectTree.h"
#include "PropertyPanel.h"

/// The application window: menu, toolbar, project tree, splitter, properties and status bar.
class MainWindow {
public:
    MainWindow() = default;
    ~MainWindow();
    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    bool Create(HINSTANCE instance);
    HWND Handle() const { return hwnd_; }

    /// Reads a .cbproj or .groupproj in the background and then shows it. Until then, and on an
    /// error, the current content stays.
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
    void OnLoaded(WPARAM run);
    void CancelLoading();
    void ShowProgress();
    void HideProgress();
    void SetStatus(const std::wstring& text);
    void UpdateState();

    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }
    RECT SplitterRect() const;

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND toolbar_ = nullptr;
    ProjectTree tree_;
    PropertyPanel properties_;
    HWND status_ = nullptr;
    HWND progress_ = nullptr; ///< In the status bar, visible while loading.
    HIMAGELIST icons_ = nullptr;
    HFONT font_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    int treeWidth_ = 320; ///< At 96 DPI, so it survives a change of monitor.
    int dragOffset_ = 0;  ///< Cursor to splitter edge while dragging, in pixels.

    std::filesystem::path file_; ///< The open file; empty if there is none.
    std::wstring summary_;       ///< The status text while nothing is loading.
    Loader loader_;
};
