// The buttons of the toolbar: what is on it, and what of that the user wants to see.

#include "MainWindow.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "Icons.h"
#include "Updater.h"
#include "resource.h"

namespace {

constexpr int kNoCommand = 0; // of a separator, and if the menu was closed
constexpr int kShowAll   = 1; // in the menu, below the commands

/// A button, a list or, without a command, a separator.
struct Entry {
    int id;
    Icon icon;
    BYTE style;
    const wchar_t* text; ///< Next to the icon with BTNS_SHOWTEXT, otherwise the tooltip.
    const wchar_t* key;  ///< In the settings; nullptr for what the user cannot hide.
    const wchar_t* name; ///< In the menu for hiding.
    int width = 0;       ///< Of a list, at 96 DPI.
    int least = 0;       ///< Likewise, in a narrow window.
};

constexpr Entry kSeparator{kNoCommand, Icon::Count, BTNS_SEP, nullptr, nullptr, nullptr};

constexpr Entry List(int id, const wchar_t* key, const wchar_t* name, int width, int least)
{
    return {id, Icon::Count, BTNS_WHOLEDROPDOWN | BTNS_SHOWTEXT | BTNS_NOPREFIX, L"", key, name, width, least};
}

/// From left to right.
constexpr Entry kEntries[]{
    {IDM_FILE_OPEN, Icon::Open, BTNS_AUTOSIZE | BTNS_SHOWTEXT | BTNS_DROPDOWN, L"Open", L"Open", L"Open"},
    {IDM_FILE_ADD, Icon::Add, BTNS_AUTOSIZE | BTNS_SHOWTEXT, L"Add", L"Add", L"Add Projects"},
    {IDM_FILE_SAVE, Icon::Save, BTNS_AUTOSIZE, L"Save (Ctrl+S)", L"Save", L"Save"},
    {IDM_FILE_RELOAD, Icon::Reload, BTNS_AUTOSIZE, L"Reload (F5)", L"Reload", L"Reload"},
    kSeparator,
    {IDM_VIEW_BACK, Icon::Back, BTNS_AUTOSIZE, L"Back (Alt+Left)", L"Back", L"Back"},
    {IDM_VIEW_FORWARD, Icon::Forward, BTNS_AUTOSIZE, L"Forward (Alt+Right)", L"Forward", L"Forward"},
    {IDM_VIEW_HISTORY, Icon::History, BTNS_AUTOSIZE, L"History (Ctrl+Shift+H)", L"History", L"History"},
    kSeparator,
    List(IDM_LIST_PROJECT, L"ProjectList", L"Project", 180, 80),
    List(IDM_LIST_CONFIGURATION, L"ConfigurationList", L"Configuration", 100, 60),
    List(IDM_LIST_PLATFORM, L"PlatformList", L"Platform", 170, 60),
    List(IDM_LIST_START, L"StartList", L"Start Parameters", 400, 100),
    // The tooltips of these name the file, see ButtonTip().
    {IDM_PROJECT_RUN, Icon::Run, BTNS_AUTOSIZE, L"Run (F9)", L"Run", L"Run"},
    {IDM_PROGRAMS_END, Icon::Stop, BTNS_AUTOSIZE, L"Close Started Programs (Ctrl+F2)", L"EndPrograms", L"Close Started Programs"},
    {IDM_BUILD_PROJECT, Icon::Build, BTNS_AUTOSIZE, L"Build Project (Ctrl+F9)", L"Build", L"Build Project"},
    {IDM_REBUILD_PROJECT, Icon::Rebuild, BTNS_AUTOSIZE, L"Rebuild Project (Shift+F9)", L"Rebuild", L"Rebuild Project"},
    {IDM_CLEAN_PROJECT, Icon::Clean, BTNS_AUTOSIZE, L"Clean Project", L"Clean", L"Clean Project"},
    kSeparator,
    {IDM_BUILD_GROUP, Icon::BuildAll, BTNS_AUTOSIZE, L"Build all Projects (Ctrl+Shift+F9)", L"BuildAll", L"Build all Projects"},
    {IDM_REBUILD_GROUP, Icon::RebuildAll, BTNS_AUTOSIZE, L"Rebuild all Projects", L"RebuildAll", L"Rebuild all Projects"},
    {IDM_CLEAN_GROUP, Icon::CleanAll, BTNS_AUTOSIZE, L"Clean all Projects", L"CleanAll", L"Clean all Projects"},
    kSeparator,
    {IDM_VIEW_EXPAND_ALL, Icon::ExpandAll, BTNS_AUTOSIZE, L"Expand all", L"ExpandAll", L"Expand All"},
    {IDM_VIEW_COLLAPSE_ALL, Icon::CollapseAll, BTNS_AUTOSIZE, L"Collapse all", L"CollapseAll", L"Collapse All"},
    kSeparator,
    {IDM_SEARCH_UNITS, Icon::Units, BTNS_AUTOSIZE, L"Search for units (Ctrl+F12)", L"SearchUnits", L"Search for Units"},
    {IDM_FIND_SYMBOL, Icon::Symbols, BTNS_AUTOSIZE, L"Find symbol (Shift+Alt+S)", L"FindSymbol", L"Find Symbol"},
    {IDM_FIND_REFERENCES, Icon::References, BTNS_AUTOSIZE, L"Find references (Shift+Alt+F)", L"FindReferences", L"Find References"},
    {IDM_EDIT_FIND, Icon::Find, BTNS_AUTOSIZE | BTNS_CHECK, L"Find in the file (Ctrl+F)", L"Find", L"Find"},
    kSeparator,
    {IDM_VIEW_PROPERTIES, Icon::Properties, BTNS_AUTOSIZE | BTNS_CHECK, L"Show properties (F4)", L"Properties", L"Properties"},
    {IDM_EDIT_COPY_JSON, Icon::CopyJson, BTNS_AUTOSIZE, L"Copy all properties as JSON (Ctrl+Shift+C)", L"CopyJson", L"Copy All as JSON"},
    kSeparator,
    {IDM_VIEW_LEFT, Icon::PanelLeft, BTNS_AUTOSIZE | BTNS_CHECK, L"Left side (Ctrl+B)", L"LeftSide", L"Left Side"},
    {IDM_VIEW_BOTTOM, Icon::PanelBottom, BTNS_AUTOSIZE | BTNS_CHECK, L"Bottom (Ctrl+J)", L"Bottom", L"Bottom"},
    {IDM_VIEW_RIGHT, Icon::PanelRight, BTNS_AUTOSIZE | BTNS_CHECK, L"Right side (Ctrl+Alt+B)", L"RightSide", L"Right Side"},
    kSeparator,
    {IDM_FILE_SETTINGS, Icon::Configuration, BTNS_AUTOSIZE, L"Settings (Ctrl+,)", L"Settings", L"Settings"},
    {IDM_HELP_UPDATES, Icon::Update, BTNS_AUTOSIZE | BTNS_SHOWTEXT, L"Update", nullptr, nullptr}, // only for a newer version
    {IDM_TOOLBAR_BUTTONS, Icon::More, BTNS_AUTOSIZE, L"Show or hide buttons", nullptr, nullptr},
};

constexpr size_t kCount = std::size(kEntries);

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

bool MainWindow::AddButtons()
{
    TBBUTTON buttons[kCount]{};
    for (size_t i = 0; i < kCount; ++i) {
        const Entry& entry   = kEntries[i];
        buttons[i].iBitmap   = entry.id == kNoCommand ? 0 : entry.width > 0 ? I_IMAGENONE : static_cast<int>(entry.icon);
        buttons[i].idCommand = entry.id;
        buttons[i].fsState   = entry.id == kNoCommand || entry.width > 0 ? 0 : TBSTATE_ENABLED;
        buttons[i].fsStyle   = entry.style;
        buttons[i].iString   = reinterpret_cast<INT_PTR>(entry.text);
    }
    if (!SendMessageW(toolbar_, TB_ADDBUTTONSW, kCount, reinterpret_cast<LPARAM>(buttons))) {
        return false;
    }
    if (const auto tips = reinterpret_cast<HWND>(SendMessageW(toolbar_, TB_GETTOOLTIPS, 0, 0))) {
        SetWindowLongPtrW(tips, GWL_STYLE, GetWindowLongPtrW(tips, GWL_STYLE) | TTS_NOPREFIX); // parameters can have a "&"
        SendMessageW(tips, TTM_SETMAXTIPWIDTH, 0, Scale(600)); // for several lines
    }
    return true;
}

void MainWindow::ShowButton(size_t index, bool show)
{
    TBBUTTON button{};
    SendMessageW(toolbar_, TB_GETBUTTON, index, reinterpret_cast<LPARAM>(&button));
    if (show == !(button.fsState & TBSTATE_HIDDEN)) {
        return;
    }
    TBBUTTONINFOW info{};
    info.cbSize  = sizeof(info);
    info.dwMask  = TBIF_BYINDEX | TBIF_STATE; // the separators have no command
    info.fsState = static_cast<BYTE>(button.fsState ^ TBSTATE_HIDDEN);
    SendMessageW(toolbar_, TB_SETBUTTONINFOW, index, reinterpret_cast<LPARAM>(&info));
}

/// After a change of the font or of the icons. A hidden button has no width, so all of them are there meanwhile.
void MainWindow::MeasureButtons()
{
    buttonWidths_.assign(kCount, 0);
    for (size_t i = 0; i < kCount; ++i) {
        ShowButton(i, true);
    }
    for (size_t i = 0; i < kCount; ++i) {
        RECT area{};
        SendMessageW(toolbar_, TB_GETITEMRECT, i, reinterpret_cast<LPARAM>(&area));
        buttonWidths_[i] = area.right - area.left;
    }
    LayoutToolbar();
}

/// Shows the buttons that the user wants. The lists get what the others leave, up to their full width. If the window is
/// too narrow, buttons at the end are left out, so that the last one is always there.
void MainWindow::LayoutToolbar()
{
    if (buttonWidths_.empty()) {
        return;
    }
    bool shown[kCount]{};
    for (size_t i = 0; i < kCount; ++i) {
        shown[i] = kEntries[i].id == IDM_HELP_UPDATES ? Updater::Available()
                   : kEntries[i].key                  ? std::ranges::find(view_.hiddenButtons, kEntries[i].key) == view_.hiddenButtons.end()
                                                      : true;
    }
    int full  = 0; // of the lists
    int least = 0;
    const auto measure = [&] { // returns what is left for the lists
        full  = 0;
        least = 0;
        int buttons    = 0;
        size_t between = kCount; // the last separator, which stays only if something is on both sides of it
        bool before    = false;
        for (size_t i = 0; i < kCount; ++i) {
            const Entry& entry = kEntries[i];
            if (entry.id == kNoCommand) {
                shown[i] = false;
                between  = before ? i : kCount;
            } else if (shown[i]) {
                if (between != kCount) {
                    shown[between] = true;
                    buttons += buttonWidths_[between];
                    between = kCount;
                }
                before = true;
                full += Scale(entry.width);
                least += Scale(entry.least);
                buttons += entry.width > 0 ? 0 : buttonWidths_[i];
            }
        }
        RECT client{};
        GetClientRect(hwnd_, &client);
        return static_cast<int>(client.right) - buttons - Scale(8);
    };
    int space = measure();
    for (size_t i = kCount; space < least && i-- > 0;) {
        if (kEntries[i].key && shown[i]) {
            shown[i] = false;
            space    = measure();
        }
    }
    const int more = std::clamp(space - least, 0, full - least);
    for (size_t i = 0; i < kCount; ++i) {
        ShowButton(i, shown[i]);
    }
    for (size_t i = 0; i < kCount; ++i) { // only now, as a change of a state gives the lists the width of their texts
        const Entry& entry = kEntries[i];
        if (entry.width == 0 || !shown[i]) {
            continue;
        }
        RECT area{};
        SendMessageW(toolbar_, TB_GETITEMRECT, i, reinterpret_cast<LPARAM>(&area));
        const int width = Scale(entry.least) + MulDiv(more, Scale(entry.width) - Scale(entry.least), full - least);
        if (area.right - area.left != width) {
            TBBUTTONINFOW info{};
            info.cbSize = sizeof(info);
            info.dwMask = TBIF_SIZE;
            info.cx     = static_cast<WORD>(width);
            SendMessageW(toolbar_, TB_SETBUTTONINFOW, static_cast<WPARAM>(entry.id), reinterpret_cast<LPARAM>(&info));
        }
    }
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

/// Below its button. It opens again after each choice, so that several buttons can be shown or hidden at once.
void MainWindow::ShowButtonMenu()
{
    FinishEditing();
    RECT button{};
    SendMessageW(toolbar_, TB_GETRECT, IDM_TOOLBAR_BUTTONS, reinterpret_cast<LPARAM>(&button));
    MapWindowPoints(toolbar_, nullptr, reinterpret_cast<POINT*>(&button), 2); // the menu stays there if the button moves
    TPMPARAMS around{sizeof(around), button};
    const auto tips = reinterpret_cast<HWND>(SendMessageW(toolbar_, TB_GETTOOLTIPS, 0, 0));
    SendMessageW(tips, TTM_ACTIVATE, FALSE, 0); // it would lie on the menu
    UINT animation = 0;
    for (;;) {
        std::vector<std::wstring>& hidden = view_.hiddenButtons;
        const HMENU menu = CreatePopupMenu();
        std::vector<HBITMAP> bitmaps;
        bool separator = false;
        for (const Entry& entry : kEntries) {
            separator = separator || entry.id == kNoCommand;
            if (!entry.key) {
                continue;
            }
            if (std::exchange(separator, false)) {
                AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            }
            const bool shown = std::ranges::find(hidden, entry.key) == hidden.end();
            AppendMenuW(menu, MF_STRING | (shown ? MF_CHECKED : MF_UNCHECKED), static_cast<UINT_PTR>(entry.id), entry.name);
            // Windows draws no check mark next to a picture, so it is part of that.
            bitmaps.push_back(CreateIconBitmap(icons_, {shown ? Icon::Check : Icon::Count, entry.icon}));
            SetMenuPicture(menu, static_cast<UINT>(entry.id), bitmaps.back());
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (hidden.empty() ? MF_GRAYED : MF_ENABLED), kShowAll, L"Show &All");
        const auto chosen = static_cast<int>(TrackPopupMenuEx(
            menu, TPM_LEFTBUTTON | TPM_VERTICAL | TPM_RIGHTALIGN | TPM_RETURNCMD | TPM_NONOTIFY | animation, button.right,
            button.bottom, hwnd_, &around));
        DestroyMenu(menu);
        std::ranges::for_each(bitmaps, DeleteObject);
        if (chosen == kNoCommand) {
            break;
        }
        if (chosen == kShowAll) {
            hidden.clear();
        } else {
            const std::wstring key = std::ranges::find(kEntries, chosen, &Entry::id)->key;
            if (std::erase(hidden, key) == 0) {
                hidden.push_back(key);
            }
        }
        LayoutToolbar();
        UpdateWindow(toolbar_); // before the menu waits again
        SaveView();
        animation = TPM_NOANIMATION;
    }
    SendMessageW(tips, TTM_ACTIVATE, TRUE, 0);
}
