// The toolbars: what is on them, what of that the user wants to see, and where.

#include "MainWindow.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <utility>

#include "Icons.h"
#include "Updater.h"
#include "resource.h"

namespace {

constexpr int kNoCommand = 0; // of a separator, and if the menu was closed

/// A button, a list or, without a command, a separator.
struct Entry {
    int id;
    Icon icon;
    BYTE style;
    const wchar_t* text; ///< Next to the icon with BTNS_SHOWTEXT, otherwise the tooltip.
    const wchar_t* key;  ///< In the settings; nullptr for what the user cannot hide, as it is always there or a tool.
    const wchar_t* name; ///< In the menu for hiding.
    int width  = 0;      ///< Of a list, at 96 DPI.
    int wanted = 0;      ///< Likewise. Before the lists get narrower than that, the toolbar goes to the next line.
    int least  = 0;      ///< Likewise, in a window that is too narrow for the toolbar alone.
};

constexpr Entry kSeparator{kNoCommand, Icon::Count, BTNS_SEP, nullptr, nullptr, nullptr};

constexpr Entry List(int id, const wchar_t* key, const wchar_t* name, int width, int wanted, int least)
{
    return {id, Icon::Count, BTNS_WHOLEDROPDOWN | BTNS_SHOWTEXT | BTNS_NOPREFIX, L"", key, name, width, wanted, least};
}

// The buttons of each toolbar from left to right

constexpr Entry kFile[]{
    {IDM_FILE_OPEN, Icon::Open, BTNS_AUTOSIZE | BTNS_SHOWTEXT | BTNS_DROPDOWN, L"Open", L"Open", L"Open"},
    {IDM_FILE_ADD, Icon::Add, BTNS_AUTOSIZE | BTNS_SHOWTEXT, L"Add", L"Add", L"Add Projects"},
    {IDM_FILE_SAVE, Icon::Save, BTNS_AUTOSIZE, L"Save (Ctrl+S)", L"Save", L"Save"},
    {IDM_FILE_RELOAD, Icon::Reload, BTNS_AUTOSIZE, L"Reload (F5)", L"Reload", L"Reload"},
};

constexpr Entry kNavigation[]{
    {IDM_VIEW_BACK, Icon::Back, BTNS_AUTOSIZE, L"Back (Alt+Left)", L"Back", L"Back"},
    {IDM_VIEW_FORWARD, Icon::Forward, BTNS_AUTOSIZE, L"Forward (Alt+Right)", L"Forward", L"Forward"},
    {IDM_VIEW_HISTORY, Icon::History, BTNS_AUTOSIZE, L"History (Ctrl+Shift+H)", L"History", L"History"},
};

constexpr Entry kRun[]{
    List(IDM_LIST_PROJECT, L"ProjectList", L"Project", 180, 130, 80),
    List(IDM_LIST_CONFIGURATION, L"ConfigurationList", L"Configuration", 100, 80, 60),
    List(IDM_LIST_PLATFORM, L"PlatformList", L"Platform", 170, 120, 60),
    List(IDM_LIST_START, L"StartList", L"Start Parameters", 400, 200, 100),
    // The tooltips of these name the file, see ButtonTip().
    {IDM_PROJECT_RUN, Icon::Run, BTNS_AUTOSIZE, L"Run (F9)", L"Run", L"Run"},
    {IDM_PROGRAMS_END, Icon::Stop, BTNS_AUTOSIZE, L"Close Started Programs (Ctrl+F2)", L"EndPrograms", L"Close Started Programs"},
    {IDM_DEBUG_START, Icon::Debug, BTNS_AUTOSIZE, L"Run with Debugger (Alt+F9)", L"Debug", L"Run with Debugger"},
    kSeparator, // the others are only there while a program is being debugged
    {IDM_DEBUG_CONTINUE, Icon::Run, BTNS_AUTOSIZE, L"Continue (F9)", L"DebugContinue", L"Debugger: Continue"},
    {IDM_DEBUG_PAUSE, Icon::Pause, BTNS_AUTOSIZE, L"Pause", L"DebugPause", L"Debugger: Pause"},
    {IDM_DEBUG_STOP, Icon::Stop, BTNS_AUTOSIZE, L"End the debugged program (Ctrl+F2)", L"DebugStop", L"Debugger: End Program"},
    {IDM_DEBUG_OVER, Icon::StepOver, BTNS_AUTOSIZE, L"Step over (F8)", L"DebugOver", L"Debugger: Step Over"},
    {IDM_DEBUG_INTO, Icon::StepInto, BTNS_AUTOSIZE, L"Step into (F7)", L"DebugInto", L"Debugger: Step Into"},
    {IDM_DEBUG_OUT, Icon::StepOut, BTNS_AUTOSIZE, L"Step out (Shift+F8)", L"DebugOut", L"Debugger: Step Out"},
};

constexpr Entry kBuild[]{
    // The tooltips of these name the file, see ButtonTip().
    {IDM_BUILD_PROJECT, Icon::Build, BTNS_AUTOSIZE, L"Build Project (Ctrl+F9)", L"Build", L"Build Project"},
    {IDM_REBUILD_PROJECT, Icon::Rebuild, BTNS_AUTOSIZE, L"Rebuild Project (Shift+F9)", L"Rebuild", L"Rebuild Project"},
    {IDM_CLEAN_PROJECT, Icon::Clean, BTNS_AUTOSIZE, L"Clean Project", L"Clean", L"Clean Project"},
    kSeparator,
    {IDM_BUILD_GROUP, Icon::BuildAll, BTNS_AUTOSIZE, L"Build all Projects (Ctrl+Shift+F9)", L"BuildAll", L"Build all Projects"},
    {IDM_REBUILD_GROUP, Icon::RebuildAll, BTNS_AUTOSIZE, L"Rebuild all Projects", L"RebuildAll", L"Rebuild all Projects"},
    {IDM_CLEAN_GROUP, Icon::CleanAll, BTNS_AUTOSIZE, L"Clean all Projects", L"CleanAll", L"Clean all Projects"},
};

constexpr Entry kSearch[]{
    {IDM_SEARCH_UNITS, Icon::Units, BTNS_AUTOSIZE, L"Search for units (Ctrl+F12)", L"SearchUnits", L"Search for Units"},
    {IDM_FIND_SYMBOL, Icon::Symbols, BTNS_AUTOSIZE, L"Find symbol (Shift+Alt+S)", L"FindSymbol", L"Find Symbol"},
    {IDM_FIND_REFERENCES, Icon::References, BTNS_AUTOSIZE, L"Find references (Shift+Alt+F)", L"FindReferences", L"Find References"},
    {IDM_EDIT_FIND, Icon::Find, BTNS_AUTOSIZE | BTNS_CHECK, L"Find in the file (Ctrl+F)", L"Find", L"Find"},
};

constexpr Entry kView[]{
    {IDM_VIEW_EXPAND_ALL, Icon::ExpandAll, BTNS_AUTOSIZE, L"Expand all", L"ExpandAll", L"Expand All"},
    {IDM_VIEW_COLLAPSE_ALL, Icon::CollapseAll, BTNS_AUTOSIZE, L"Collapse all", L"CollapseAll", L"Collapse All"},
    kSeparator,
    {IDM_VIEW_PROPERTIES, Icon::Properties, BTNS_AUTOSIZE | BTNS_CHECK, L"Show properties (F4)", L"Properties", L"Properties"},
    {IDM_EDIT_COPY_JSON, Icon::CopyJson, BTNS_AUTOSIZE, L"Copy all properties as JSON (Ctrl+Shift+C)", L"CopyJson", L"Copy All as JSON"},
    kSeparator,
    {IDM_VIEW_LEFT, Icon::PanelLeft, BTNS_AUTOSIZE | BTNS_CHECK, L"Left side (Ctrl+B)", L"LeftSide", L"Left Side"},
    {IDM_VIEW_BOTTOM, Icon::PanelBottom, BTNS_AUTOSIZE | BTNS_CHECK, L"Bottom (Ctrl+J)", L"Bottom", L"Bottom"},
    {IDM_VIEW_RIGHT, Icon::PanelRight, BTNS_AUTOSIZE | BTNS_CHECK, L"Right side (Ctrl+Alt+B)", L"RightSide", L"Right Side"},
    kSeparator,
    {IDM_FILE_SETTINGS, Icon::Configuration, BTNS_AUTOSIZE, L"Settings (Ctrl+,)", L"Settings", L"Settings"},
};

constexpr Entry kLast[]{
    {IDM_HELP_UPDATES, Icon::Update, BTNS_AUTOSIZE | BTNS_SHOWTEXT, L"Update", nullptr, nullptr}, // only for a newer version
    {IDM_TOOLBAR_BUTTONS, Icon::More, BTNS_AUTOSIZE, L"Show or hide toolbars and buttons", nullptr, nullptr},
};

struct Bar {
    const wchar_t* key;  ///< In the settings; nullptr for the last one, which is always there.
    const wchar_t* name; ///< In the menu for hiding.
    std::span<const Entry> entries;
};

/// As they are arranged at first, in the order of the commands from IDM_TOOLBAR_FIRST on.
constexpr Bar kBars[]{
    {L"File", L"File", kFile},       {L"Navigation", L"Navigation", kNavigation}, {L"Run", L"Project and Run", kRun},
    {L"Build", L"Build", kBuild},    {L"Search", L"Search", kSearch},             {L"View", L"View", kView},
    {L"Tools", L"Tools", {}}, // see EntriesOf()
    {nullptr, nullptr, kLast},
};

constexpr size_t kLastBar  = std::size(kBars) - 1;
constexpr size_t kToolsBar = kLastBar - 1;
static_assert(IDM_TOOLBAR_FIRST + kLastBar - 1 == IDM_TOOLBAR_LAST);

/// The toolbar with the tools has a button for each one, those of the project after a separator as in the menu.
///
/// @param tools  Have the texts, so they have to stay.
std::vector<Entry> EntriesOf(size_t bar, const std::vector<Tool>& tools)
{
    std::vector<Entry> entries(kBars[bar].entries.begin(), kBars[bar].entries.end());
    if (bar == kToolsBar) {
        for (size_t i = 0; i < tools.size(); ++i) {
            if (i > 0 && tools[i].ofProject && !tools[i - 1].ofProject) {
                entries.push_back(kSeparator);
            }
            entries.push_back({static_cast<int>(IDM_TOOL_FIRST + i), static_cast<Icon>(i), BTNS_AUTOSIZE | BTNS_NOPREFIX,
                               tools[i].name.c_str(), nullptr, nullptr}); // the icon is one of a list of its own
        }
    }
    return entries;
}

bool AddButtons(HWND toolbar, const std::vector<Entry>& entries)
{
    std::vector<TBBUTTON> buttons;
    for (const Entry& entry : entries) {
        TBBUTTON button{};
        button.iBitmap   = entry.id == kNoCommand ? 0 : entry.width > 0 ? I_IMAGENONE : static_cast<int>(entry.icon);
        button.idCommand = entry.id;
        button.fsState   = entry.id == kNoCommand || entry.width > 0 ? 0 : TBSTATE_ENABLED;
        button.fsStyle   = entry.style;
        button.iString   = reinterpret_cast<INT_PTR>(entry.text);
        buttons.push_back(button);
    }
    return buttons.empty() || SendMessageW(toolbar, TB_ADDBUTTONSW, buttons.size(), reinterpret_cast<LPARAM>(buttons.data()));
}

struct Position {
    size_t bar;
    size_t index;
};

/// Of a button that is on one of the toolbars.
std::optional<Position> Find(int id)
{
    for (size_t bar = 0; bar < std::size(kBars); ++bar) {
        const auto& entries = kBars[bar].entries;
        if (const auto entry = std::ranges::find(entries, id, &Entry::id); id != kNoCommand && entry != entries.end()) {
            return Position{bar, static_cast<size_t>(entry - entries.begin())};
        }
    }
    return std::nullopt;
}

bool Contains(const std::vector<std::wstring>& names, const std::wstring& name)
{
    return std::ranges::find(names, name) != names.end();
}

/// Hides what is shown, and the other way round.
void Toggle(std::vector<std::wstring>& hidden, const std::wstring& name)
{
    if (std::erase(hidden, name) == 0) {
        hidden.push_back(name);
    }
}

BarRows RowsOf(const Settings::Toolbars& toolbars)
{
    BarRows rows;
    for (const std::vector<std::wstring>& names : toolbars.rows) {
        rows.emplace_back();
        for (const std::wstring& name : names) {
            rows.back().push_back(static_cast<size_t>(std::ranges::find(kBars, kBars + kLastBar, name, &Bar::key) - kBars));
        }
    }
    return rows;
}

std::vector<std::vector<std::wstring>> NamesOf(const BarRows& rows)
{
    std::vector<std::vector<std::wstring>> names;
    for (const std::vector<size_t>& row : rows) {
        names.emplace_back();
        for (const size_t bar : row) {
            names.back().push_back(kBars[bar].key);
        }
    }
    return names;
}

/// Every toolbar once: without unknown names, and with those that the settings do not have at the end.
void Complete(std::vector<std::vector<std::wstring>>& rows)
{
    std::vector<std::wstring> missing;
    for (const Bar& bar : kBars) {
        if (bar.key) {
            missing.push_back(bar.key);
        }
    }
    for (std::vector<std::wstring>& row : rows) {
        std::erase_if(row, [&missing](const std::wstring& name) { return std::erase(missing, name) == 0; });
    }
    std::erase_if(rows, [](const std::vector<std::wstring>& row) { return row.empty(); });
    if (rows.empty()) {
        rows.emplace_back();
    }
    rows.back().insert(rows.back().end(), missing.begin(), missing.end());
}

/// The resolution of the monitor with the window, and the name of the computer.
std::wstring ScreenOf(HWND hwnd)
{
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info);
    const RECT& all = info.rcMonitor;
    wchar_t computer[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD length = ARRAYSIZE(computer);
    GetComputerNameW(computer, &length);
    return std::format(L"{}x{} {}", all.right - all.left, all.bottom - all.top, computer);
}

/// What the buttons of a toolbar need, in pixels.
struct Need {
    int buttons = 0; ///< Without the lists.
    int least   = 0; ///< Of the lists; the same for the others.
    int wanted  = 0;
    int full    = 0;
};

/// A separator stays only if something is on both sides of it.
///
/// @param shown  The buttons; the separators are added.
Need MeasureShown(std::span<const Entry> entries, const std::vector<int>& widths, std::vector<bool>& shown, UINT dpi)
{
    const auto scale = [dpi](int value) { return MulDiv(value, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI); };
    Need need;
    std::optional<size_t> between; // the last separator
    bool before = false;
    for (size_t i = 0; i < entries.size(); ++i) {
        const Entry& entry = entries[i];
        if (entry.id == kNoCommand) {
            shown[i] = false;
            between  = before ? std::optional(i) : std::nullopt;
        } else if (shown[i]) {
            if (between) {
                shown[*between] = true;
                need.buttons += widths[*between];
                between.reset();
            }
            before = true;
            need.least += scale(entry.least);
            need.wanted += scale(entry.wanted);
            need.full += scale(entry.width);
            need.buttons += entry.width > 0 ? 0 : widths[i];
        }
    }
    return need;
}

/// The text of a menu without the signs for the keys, and with the shortcut in parentheses.
std::wstring TipText(const std::wstring& text)
{
    std::wstring result;
    bool keys = false;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\t') {
            result += L" (";
            keys = true;
            continue;
        }
        if (text[i] == L'&' && i + 1 < text.size()) {
            ++i; // the character after it, also if that is another one
        }
        result += text[i];
    }
    return keys ? result + L")" : result;
}

} // namespace

bool MainWindow::CreateToolbars(int id)
{
    if (!toolbars_.Create(hwnd_, id, std::size(kBars))) {
        return false;
    }
    for (size_t bar = 0; bar < std::size(kBars); ++bar) {
        const HWND toolbar = toolbars_.Bar(bar);
        if (!AddButtons(toolbar, EntriesOf(bar, tools_))) {
            return false;
        }
        if (const auto tips = reinterpret_cast<HWND>(SendMessageW(toolbar, TB_GETTOOLTIPS, 0, 0))) {
            SetWindowLongPtrW(tips, GWL_STYLE, GetWindowLongPtrW(tips, GWL_STYLE) | TTS_NOPREFIX); // parameters can have a "&"
            SendMessageW(tips, TTM_SETMAXTIPWIDTH, 0, Scale(600)); // for several lines
        }
    }
    return true;
}

/// For the toolbar with the tools.
void MainWindow::SetToolbarIcons(HIMAGELIST icons)
{
    SendMessageW(toolbars_.Bar(kToolsBar), TB_SETIMAGELIST, 0, reinterpret_cast<LPARAM>(icons));
}

/// After a change of the tools.
void MainWindow::FillToolButtons()
{
    const HWND toolbar = toolbars_.Bar(kToolsBar);
    SendMessageW(toolbar, WM_SETREDRAW, FALSE, 0);
    while (SendMessageW(toolbar, TB_DELETEBUTTON, 0, 0)) {
    }
    AddButtons(toolbar, EntriesOf(kToolsBar, tools_));
    SendMessageW(toolbar, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(toolbar, nullptr, TRUE);
    if (!buttonWidths_.empty()) { // otherwise all of them are still to be measured
        const int before = toolbars_.Height();
        MeasureButtons();
        if (toolbars_.Height() != before) {
            Layout();
        }
    }
}

/// nullptr if the command has no button, and for a tool.
HWND MainWindow::ToolbarWith(int id) const
{
    const std::optional<Position> position = Find(id);
    return position ? toolbars_.Bar(position->bar) : nullptr;
}

/// Does nothing for a command without a button, like the next one.
void MainWindow::EnableButton(int id, bool enable) const
{
    SendMessageW(ToolbarWith(id), TB_ENABLEBUTTON, static_cast<WPARAM>(id), MAKELPARAM(enable, 0));
}

void MainWindow::CheckButton(int id, bool check) const
{
    SendMessageW(ToolbarWith(id), TB_CHECKBUTTON, static_cast<WPARAM>(id), MAKELPARAM(check, 0));
}

/// On the screen.
RECT MainWindow::ButtonRect(int id) const
{
    RECT button{};
    const HWND toolbar = ToolbarWith(id);
    SendMessageW(toolbar, TB_GETRECT, static_cast<WPARAM>(id), reinterpret_cast<LPARAM>(&button));
    MapWindowPoints(toolbar, nullptr, reinterpret_cast<POINT*>(&button), 2);
    return button;
}

void MainWindow::ShowButton(size_t bar, size_t index, bool show)
{
    const HWND toolbar = toolbars_.Bar(bar);
    TBBUTTON button{};
    SendMessageW(toolbar, TB_GETBUTTON, index, reinterpret_cast<LPARAM>(&button));
    if (show == !(button.fsState & TBSTATE_HIDDEN)) {
        return;
    }
    TBBUTTONINFOW info{};
    info.cbSize  = sizeof(info);
    info.dwMask  = TBIF_BYINDEX | TBIF_STATE; // the separators have no command
    info.fsState = static_cast<BYTE>(button.fsState ^ TBSTATE_HIDDEN);
    SendMessageW(toolbar, TB_SETBUTTONINFOW, index, reinterpret_cast<LPARAM>(&info));
}

/// After a change of the font, of the icons or of the tools. A hidden button has no width, so all of them are there meanwhile.
void MainWindow::MeasureButtons()
{
    buttonWidths_.assign(std::size(kBars), {});
    buttonHeight_ = 0;
    for (size_t bar = 0; bar < std::size(kBars); ++bar) {
        const size_t count = EntriesOf(bar, tools_).size();
        for (size_t i = 0; i < count; ++i) {
            ShowButton(bar, i, true);
        }
        for (size_t i = 0; i < count; ++i) {
            RECT area{};
            SendMessageW(toolbars_.Bar(bar), TB_GETITEMRECT, i, reinterpret_cast<LPARAM>(&area));
            buttonWidths_[bar].push_back(area.right - area.left);
        }
        buttonHeight_ = std::max<int>(buttonHeight_, HIWORD(SendMessageW(toolbars_.Bar(bar), TB_GETBUTTONSIZE, 0, 0)));
    }
    PlaceToolbars();
}

/// Those that the user has not hidden, still without the separators.
std::vector<bool> MainWindow::WantedButtons(size_t bar) const
{
    std::vector<bool> shown;
    for (const Entry& entry : EntriesOf(bar, tools_)) {
        const bool debugging = entry.id >= IDM_DEBUG_CONTINUE && entry.id <= IDM_DEBUG_OUT; // makes no sense without a program
        shown.push_back(entry.id == IDM_HELP_UPDATES         ? Updater::Available()
                        : debugging && !debugger_.Active() ? false
                        : entry.key                          ? !Contains(toolbarView_.hiddenButtons, entry.key)
                                                             : entry.id != kNoCommand);
    }
    return shown;
}

/// Shows the buttons that the user wants. The lists get what the others leave, up to their full width. If that is too
/// little even for the least width, buttons at the end are left out.
void MainWindow::FitButtons(size_t bar, int width)
{
    const std::vector<Entry> entries = EntriesOf(bar, tools_);
    std::vector<bool> shown = WantedButtons(bar);
    Need need = MeasureShown(entries, buttonWidths_[bar], shown, dpi_);
    for (size_t i = entries.size(); width < need.buttons + need.least && i-- > 0;) {
        if (entries[i].id != kNoCommand && shown[i]) {
            shown[i] = false;
            need     = MeasureShown(entries, buttonWidths_[bar], shown, dpi_);
        }
    }
    for (size_t i = 0; i < entries.size(); ++i) {
        ShowButton(bar, i, shown[i]);
    }
    // Only a toolbar with a text next to an icon is that high by itself, and a change of a state measures it again.
    if (const LRESULT size = SendMessageW(toolbars_.Bar(bar), TB_GETBUTTONSIZE, 0, 0); HIWORD(size) != buttonHeight_) {
        SendMessageW(toolbars_.Bar(bar), TB_SETBUTTONSIZE, 0, MAKELPARAM(LOWORD(size), buttonHeight_));
    }
    // From the least to the wanted width, or from that to the full one
    const int space  = std::clamp(width - need.buttons, need.least, need.full);
    const bool ample = space >= need.wanted;
    const int from   = ample ? need.wanted : need.least;
    const int range  = (ample ? need.full : need.wanted) - from;
    for (size_t i = 0; i < entries.size(); ++i) { // only now, as a change of a state gives the lists the width of their texts
        const Entry& entry = entries[i];
        if (entry.width == 0 || !shown[i]) {
            continue;
        }
        RECT area{};
        SendMessageW(toolbars_.Bar(bar), TB_GETITEMRECT, i, reinterpret_cast<LPARAM>(&area));
        const int low  = Scale(ample ? entry.wanted : entry.least);
        const int high = Scale(ample ? entry.width : entry.wanted);
        const int size = low + (range > 0 ? (space - from) * (high - low) / range : 0);
        if (area.right - area.left != size) {
            TBBUTTONINFOW info{};
            info.cbSize = sizeof(info);
            info.dwMask = TBIF_SIZE;
            info.cx     = static_cast<WORD>(size);
            SendMessageW(toolbars_.Bar(bar), TB_SETBUTTONINFOW, static_cast<WPARAM>(entry.id), reinterpret_cast<LPARAM>(&info));
        }
    }
}

/// Without moving what is below them, see Layout().
void MainWindow::PlaceToolbars()
{
    if (buttonWidths_.empty()) {
        return;
    }
    std::vector<BarSize> sizes(kLastBar);
    for (size_t bar = 0; bar < kLastBar; ++bar) {
        std::vector<bool> shown = WantedButtons(bar);
        const Need need  = MeasureShown(EntriesOf(bar, tools_), buttonWidths_[bar], shown, dpi_);
        sizes[bar].shown = !Contains(toolbarView_.hidden, kBars[bar].key) && std::ranges::find(shown, true) != shown.end();
        sizes[bar].wanted = toolbars_.GripWidth() + need.buttons + need.wanted;
        sizes[bar].full   = toolbars_.GripWidth() + need.buttons + need.full;
    }
    std::vector<bool> shown = WantedButtons(kLastBar);
    const int last = MeasureShown(kBars[kLastBar].entries, buttonWidths_[kLastBar], shown, dpi_).buttons;
    RECT client{};
    GetClientRect(hwnd_, &client);
    const std::vector<BarPlace> places = ArrangeBars(RowsOf(toolbarView_), sizes, client.right, last);
    for (size_t bar = 0; bar < kLastBar; ++bar) {
        if (places[bar].shown) {
            FitButtons(bar, places[bar].width - toolbars_.GripWidth());
        }
    }
    FitButtons(kLastBar, last);
    toolbars_.Place(places, last);
}

/// After a change of what they show.
void MainWindow::UpdateToolbars()
{
    const int before = toolbars_.Height();
    PlaceToolbars();
    if (toolbars_.Height() != before) {
        Layout();
    }
}

/// Those for the monitor with the window. They are saved at once, so that a later change on another monitor does not count
/// for this one.
void MainWindow::LoadToolbars()
{
    toolbarScreen_ = ScreenOf(hwnd_);
    toolbarView_   = Settings::LoadToolbars(toolbarScreen_);
    Complete(toolbarView_.rows);
    Settings::SaveToolbars(toolbarScreen_, toolbarView_);
    ShowToolbarState();
}

void MainWindow::ShowToolbarState()
{
    for (size_t bar = 0; bar < kLastBar; ++bar) {
        CheckMenuItem(GetMenu(hwnd_), static_cast<UINT>(IDM_TOOLBAR_FIRST + bar),
                      MF_BYCOMMAND | (Contains(toolbarView_.hidden, kBars[bar].key) ? MF_UNCHECKED : MF_CHECKED));
    }
}

/// After a move of the window or a change of the resolution.
void MainWindow::FollowScreen()
{
    if (toolbarScreen_.empty() || IsIconic(hwnd_) || ScreenOf(hwnd_) == toolbarScreen_) {
        return;
    }
    LoadToolbars();
    UpdateToolbars();
    settingsPage_.Refresh();
}

void MainWindow::MoveToolbar(const BarDrop& drop)
{
    toolbarView_.rows = NamesOf(MoveBar(RowsOf(toolbarView_), drop));
    UpdateToolbars();
    Settings::SaveToolbars(toolbarScreen_, toolbarView_);
}

/// @param id  A toolbar to show or hide, or one of the commands for all of them.
void MainWindow::ChangeToolbars(int id)
{
    if (id == IDM_TOOLBAR_ALL) {
        toolbarView_.hidden.clear();
        toolbarView_.hiddenButtons.clear();
    } else if (id == IDM_TOOLBAR_RESET) {
        toolbarView_.rows.clear();
        Complete(toolbarView_.rows);
    } else {
        Toggle(toolbarView_.hidden, kBars[id - IDM_TOOLBAR_FIRST].key);
    }
    ShowToolbarState();
    UpdateToolbars();
    Settings::SaveToolbars(toolbarScreen_, toolbarView_);
}

/// What the menu says, as it names the file; empty for a button whose own text is enough.
std::wstring MainWindow::ButtonTip(int id) const
{
    switch (id) {
    case IDM_PROJECT_RUN:
    case IDM_PROGRAMS_END:
    case IDM_BUILD_PROJECT:
    case IDM_REBUILD_PROJECT:
    case IDM_CLEAN_PROJECT:
    case IDM_BUILD_GROUP:
    case IDM_REBUILD_GROUP:
    case IDM_CLEAN_GROUP: {
        wchar_t text[600]{};
        GetMenuStringW(GetMenu(hwnd_), static_cast<UINT>(id), text, ARRAYSIZE(text), MF_BYCOMMAND);
        return TipText(text);
    }
    default:
        return ListTip(id);
    }
}

/// Below its button. It opens again after each choice, so that several toolbars and buttons can be shown or hidden at once.
void MainWindow::ShowButtonMenu()
{
    FinishEditing();
    const RECT button = ButtonRect(IDM_TOOLBAR_BUTTONS); // the menu stays there if the button moves
    TPMPARAMS around{sizeof(around), button};
    const auto tips = reinterpret_cast<HWND>(SendMessageW(ToolbarWith(IDM_TOOLBAR_BUTTONS), TB_GETTOOLTIPS, 0, 0));
    SendMessageW(tips, TTM_ACTIVATE, FALSE, 0); // it would lie on the menu
    UINT animation = 0;
    for (;;) {
        // The toolbars, and below them the buttons of those that are shown. With several columns, Windows would draw the menu
        // in its old style.
        const HMENU menu = CreatePopupMenu();
        std::vector<HBITMAP> bitmaps;
        for (size_t bar = 0; bar < kLastBar; ++bar) {
            const bool shown = !Contains(toolbarView_.hidden, kBars[bar].key);
            AppendMenuW(menu, MF_STRING | (shown ? MF_CHECKED : MF_UNCHECKED), IDM_TOOLBAR_FIRST + bar, kBars[bar].name);
        }
        const bool all = toolbarView_.hidden.empty() && toolbarView_.hiddenButtons.empty();
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (all ? MF_GRAYED : MF_ENABLED), IDM_TOOLBAR_ALL, L"Show &All");
        AppendMenuW(menu, MF_STRING, IDM_TOOLBAR_RESET, L"Reset Arran&gement");
        for (size_t bar = 0; bar < kLastBar; ++bar) {
            if (Contains(toolbarView_.hidden, kBars[bar].key) || kBars[bar].entries.empty()) { // the tools are configured elsewhere
                continue;
            }
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            for (const Entry& entry : kBars[bar].entries) {
                if (!entry.key) {
                    continue;
                }
                const bool shown = !Contains(toolbarView_.hiddenButtons, entry.key);
                AppendMenuW(menu, MF_STRING | (shown ? MF_CHECKED : MF_UNCHECKED), static_cast<UINT_PTR>(entry.id), entry.name);
                // Windows draws no check mark next to a picture, so it is part of that.
                bitmaps.push_back(CreateIconBitmap(icons_, {shown ? Icon::Check : Icon::Count, entry.icon}));
                SetMenuPicture(menu, static_cast<UINT>(entry.id), bitmaps.back());
            }
        }
        const auto chosen = static_cast<int>(TrackPopupMenuEx(
            menu, TPM_LEFTBUTTON | TPM_VERTICAL | TPM_RIGHTALIGN | TPM_RETURNCMD | TPM_NONOTIFY | animation, button.right,
            button.bottom, hwnd_, &around));
        DestroyMenu(menu);
        std::ranges::for_each(bitmaps, DeleteObject);
        if (chosen == kNoCommand) {
            break;
        }
        if (const std::optional<Position> position = Find(chosen)) {
            Toggle(toolbarView_.hiddenButtons, kBars[position->bar].entries[position->index].key);
            UpdateToolbars();
            Settings::SaveToolbars(toolbarScreen_, toolbarView_);
        } else {
            ChangeToolbars(chosen);
        }
        UpdateWindow(hwnd_); // before the menu waits again
        animation = TPM_NOANIMATION;
    }
    SendMessageW(tips, TTM_ACTIVATE, TRUE, 0);
}
