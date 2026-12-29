#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

#include "BuildTimeline.h"
#include "LoadMeter.h"

/// The pane that shows when each project of a build ran, as the extension Parallel Builds Monitor for Visual Studio does:
/// a bar for each project, those that have ended first, and below them the load of the computer and a summary.
///
/// The parent gets the commands below in HIWORD(wParam) of WM_COMMAND, with the ID of the control. Escape is for the parent.
class BuildMonitor {
public:
    static constexpr int kGo       = 1; ///< A double click or Enter on the selected project.
    static constexpr int kSelected = 2; ///< Another project is selected or none, or the state of the selected one has changed.

    static bool Register(HINSTANCE instance);
    bool Create(HWND parent, int id);
    HWND Handle() const { return hwnd_; }
    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();
    void Move(const RECT& area);

    /// @param target  See BuildTimeline::Start().
    void Start(const std::wstring& target);
    /// @param text  Complete lines that the build has just written.
    /// @return  Those that are for the user.
    std::wstring Add(const std::wstring& text);
    void End(BuildTimeline::Result result);

    /// nullptr if there is none.
    const BuildTimeline::Project* Selected() const;
    void ClearSelection() { Select(-1); }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    /// Where everything is, in pixels.
    struct Geometry {
        RECT client{};
        int row    = 1; ///< The height of a line.
        int rows   = 0; ///< How many projects fit, at least 1.
        int list   = 0; ///< The end of the projects and the top of the load.
        int number = 0; ///< The right edge of the numbers.
        int name   = 0; ///< The left edge of the names.
        int bars   = 0; ///< The left edge of the bars.
    };
    Geometry Measure(HDC dc) const;
    Geometry Measure() const;
    void Paint(HDC dc) const;
    void PaintProject(HDC dc, const Geometry& at, const BuildTimeline::Project& project, int top, double scale) const;
    void PaintLoad(HDC dc, const Geometry& at, int top, bool disk, double scale) const;
    double Now() const;
    void Notify(int code) const;

    void Update();
    void ScrollTo(int row);
    void Select(int row);
    void MoveSelection(UINT key);
    int SelectedRow() const;
    int RowAt(int y) const;
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    BuildTimeline timeline_;
    ULONGLONG start_ = 0;
    std::vector<LoadMeter::Sample> samples_;
    int scroll_ = 0;        ///< The first project shown.
    bool follow_ = true;    ///< Shows the end, unless the user has gone up.
    int wheel_ = 0;         ///< What is left of the last turns of the wheel.
    std::wstring selected_; ///< Its number, as the rows change their order.
    LoadMeter load_;
};
