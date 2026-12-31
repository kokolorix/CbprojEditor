#pragma once

#include <windows.h>

#include <string_view>

/// The appearance the user chose under View > Theme.
enum class ThemeMode {
    System, ///< Follows the app mode of Windows, also while running.
    Light,
    Dark,
};

/// All colors the application draws with.
struct Palette {
    COLORREF window; ///< Background of text, tree and lists.
    COLORREF text;
    COLORREF grayText;
    COLORREF shadow; ///< Separator lines.
    COLORREF selection;
    COLORREF accent; ///< Group headings in the list of properties.
    COLORREF error;  ///< Such as "No results" in the search bar.

    // Toolbar, menu bar, status bar and splitters
    COLORREF face;
    COLORREF faceText;
    COLORREF faceHot;     ///< Button or menu item under the mouse.
    COLORREF facePressed; ///< Pressed button, open menu.
    COLORREF faceChecked; ///< Toggle button that is on.
    COLORREF progress;

    // File view
    COLORREF marginBack;
    COLORREF lineNumber;
    COLORREF foldFore;
    COLORREF foldBack;
    COLORREF caretLine;
    COLORREF inactiveSelection;
    COLORREF braceLight;
    COLORREF braceBad;
    COLORREF wordMatch;
    COLORREF findMatch;
    COLORREF viewBack; ///< On the minimap, the lines that the editor shows.
    COLORREF lineAdded; ///< This and the next ones mark lines that differ from the repository.
    COLORREF lineModified;
    COLORREF lineRemoved;
    COLORREF symbol; ///< Visible spaces, tabs and line ends.
    COLORREF indentGuide;
};

/// Light and dark appearance, taken over from ClipWatch. With a high contrast theme of Windows the
/// system colors are used everywhere.
///
/// Windows has no complete public interface for dark Win32 applications. Besides the documented
/// attribute for the title bar, this uses the "DarkMode_..." visual styles, uxtheme functions by
/// ordinal for the popup menus and the WM_UAHDRAWMENU messages for the menu bar, as Notepad++ does.
/// If Windows lacks one of them, that part stays light.
namespace Theme {

/// Before the first window exists.
void Initialize(ThemeMode mode);
ThemeMode Mode();
/// Returns true if the colors changed; the windows must then be themed again.
bool SetMode(ThemeMode mode);
/// Reads the settings of Windows again, for WM_SETTINGCHANGE and WM_SYSCOLORCHANGE. Returns the
/// same as SetMode().
bool Update();
bool IsDark();
/// With a high contrast theme of Windows, where only the system colors may be used.
bool IsHighContrast();
const Palette& Colors();
/// Belongs to the theme; never delete it.
HBRUSH Brush(COLORREF color);

/// "system", "light" or "dark", as in the settings file.
const wchar_t* ModeName(ThemeMode mode);
/// ThemeMode::System for an unknown name.
ThemeMode ModeFromName(std::wstring_view name);

/// Title bar and menu bar.
void ApplyToWindow(HWND hwnd);
/// A control and its tooltips.
void ApplyToControl(HWND hwnd);
/// A dialog and all its controls.
void ApplyToDialog(HWND hwnd);
/// The check boxes of a list view, which Windows draws light in every style.
void ApplyToCheckBoxes(HWND list);

/// For NM_CUSTOMDRAW of a toolbar and of a list view. Both return false if the control draws
/// itself, as it does in light mode but for the lists in a toolbar, which are buttons with BTNS_WHOLEDROPDOWN.
bool DrawToolbar(LPARAM lParam, LRESULT& result);
bool DrawListView(LPARAM lParam, LRESULT& result);
/// Paints the menu bar in dark mode; returns true if the message is done.
bool HandleMenuBar(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& result);
/// Answers WM_CTLCOLORSTATIC for texts that lie on the window background.
LRESULT ColorText(WPARAM wParam);

} // namespace Theme
