#include "MainWindow.h"

#include <windowsx.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <set>
#include <string>
#include <utility>

#include "AboutDialog.h"
#include "ArrangeDialogs.h"
#include "Clipboard.h"
#include "ClaudeKeyDialog.h"
#include "CloneDialog.h"
#include "DocWiki.h"
#include "EmptyHandlers.h"
#include "EventScript.h"
#include "FolderDialog.h"
#include "HistoryDialog.h"
#include "NewFileDialog.h"
#include "NewProjectDialog.h"
#include "OptionsDialog.h"
#include "OutputColorsDialog.h"
#include "ProjectEdit.h"
#include "ProjectOptions.h"
#include "PropertyDialog.h"
#include "References.h"
#include "TextFile.h"
#include "Theme.h"
#include "ToolFile.h"
#include "ToolIcon.h"
#include "ToolsDialog.h"
#include "Unit.h"
#include "UnitSearchDialog.h"
#include "Updater.h"
#include "Xml.h"
#include "resource.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorMainWindow";
constexpr wchar_t kTitle[]     = L"CbprojEditor";
constexpr int kToolbarsId      = 100;
constexpr int kTreeId          = 101;
constexpr int kPropertiesId    = 102;
constexpr int kValueId         = 103;
constexpr int kStatusId        = 104;
constexpr int kFilterId        = 106;
constexpr int kExplorerId      = 107;
constexpr int kTabsId          = 108;
constexpr int kOutputId        = 112;
constexpr int kSearchesId      = 113;
constexpr int kMonitorId       = 114;
constexpr int kWorkingId       = 115;
constexpr int kRightTabsId     = 116;
constexpr int kDocumentTabsId  = 117;
constexpr int kReferencesId    = 118;
constexpr int kBottomTabsId    = 119;
constexpr int kTitleId         = 120;
constexpr int kChangesId       = 121;
constexpr int kChatId          = 122;
constexpr int kDebugId         = 123;
constexpr int kStacksId        = 124;
constexpr int kOutlineId       = 125;
constexpr UINT kLoadedMessage  = WM_APP + 1;
constexpr UINT kSearchedMessage = WM_APP + 2;
constexpr uint64_t kMaxUnpackedSize = 64ull * 1024 * 1024; // of a file in an archive; the file view shows no more
constexpr UINT_PTR kProgressTimer = 1;
constexpr UINT kProgressInterval  = 100; // ms; a file that loads faster shows no progress at all
constexpr int kSplitterWidth   = 5;   // at 96 DPI
constexpr int kMinTreeWidth    = 120; // at 96 DPI
constexpr int kMinFileWidth    = 320; // at 96 DPI
constexpr int kMinRightWidth   = 160; // at 96 DPI
constexpr int kMinFileHeight   = 100; // at 96 DPI
constexpr int kMinOutputHeight = 60;  // at 96 DPI
constexpr int kMinMonitorWidth = 100; // at 96 DPI, also for the output beside it
constexpr int kProgressWidth   = 240; // at 96 DPI
constexpr int kZoomWidth       = 80;  // at 96 DPI
constexpr int kSelectionWidth  = 150; // at 96 DPI; more only for a selection, so that it seldom moves
constexpr int kMinStatusWidth  = 100; // at 96 DPI, for the text on the left
constexpr UINT kTextMessage    = WM_APP + 3; // the text in the editor differs from the file now
constexpr UINT kLeftMessage    = WM_APP + 4; // the editor has lost the focus
constexpr UINT kHandOverMessage = WM_APP + 5; // see GoToHandedOver()
constexpr UINT kGeneratedMessage = WM_APP + 6;
constexpr UINT kBuildMessage   = WM_APP + 7; // see OnBuildNews()
constexpr UINT kVariablesMessage = WM_APP + 8; // see ReloadVariables()
constexpr UINT kFocusMessage   = WM_APP + 9; // the project tree or the explorer has got the focus
constexpr ULONG_PTR kHandOverData = 0x43504A31; // of WM_COPYDATA: the arguments, each one with a zero at its end
constexpr UINT kHandOverTimeout  = 5000; // ms, for a window that is busy
constexpr UINT_PTR kTreeTimer  = 3;
constexpr UINT kTreeDelay      = 700; // ms after the last key, until the tree follows the text
constexpr UINT_PTR kPlaceTimer = 4;
constexpr UINT kPlaceDelay     = 800; // ms that the user has to stay at a place, so that it counts as visited
constexpr UINT_PTR kDropTimer  = 5; // while a file of the tree is dragged
constexpr UINT kDropInterval   = 100;  // ms; the tree scrolls by one line each time
constexpr ULONGLONG kDropExpandDelay = 700; // ms that the mouse has to stay on a closed node, which then opens
constexpr UINT_PTR kSearchTimer = 6;
constexpr UINT kSearchDelay    = 5000; // ms that a search has to stay as it is, so that it is saved automatically
constexpr UINT_PTR kProgramsTimer = 7; // while a program runs that was started with Run
constexpr UINT kProgramsInterval = 500; // ms
constexpr UINT_PTR kCycleTimer = 8; // while Ctrl is held after Ctrl+Tab
constexpr UINT kCycleInterval  = 50; // ms
constexpr UINT_PTR kZoomMenuTimer = 2; // until it is clear that a click is not the first of two

/// For the commands from IDM_HISTORY_LENGTH_FIRST on.
constexpr int kHistoryLengths[]{50, 100, 200, 500, 1000};
static_assert(IDM_HISTORY_LENGTH_FIRST + std::size(kHistoryLengths) - 1 == IDM_HISTORY_LENGTH_LAST);

/// Works for a constant project as well.
template <typename P, typename F>
void ForEachOptionSet(P& project, const F& take)
{
    const auto below = [&take](const auto& self, auto& configurations) -> void {
        for (auto& configuration : configurations) {
            std::ranges::for_each(configuration.optionSets, take);
            self(self, configuration.children);
        }
    };
    std::ranges::for_each(project.baseOptionSets, take);
    below(below, project.configurations);
}

/// The positions of a file's elements in the project, with those of the unit's other files.
std::vector<size_t> ItemsOf(const SourceFile& source)
{
    std::vector<size_t> items = source.items;
    for (const SourceFile& member : source.members) {
        items.insert(items.end(), member.items.begin(), member.items.end());
    }
    return items;
}

/// The names that a new unit of the project cannot have.
struct TakenNames {
    std::set<std::wstring> units; ///< In lower case, as two of the same name share their object file.
    std::set<std::wstring> forms;
    std::set<std::wstring> files; ///< Their paths in lower case, also those that are not on the disk.
};

std::wstring Lower(std::wstring text)
{
    CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
    return text;
}

TakenNames NamesIn(const Project& project)
{
    TakenNames names;
    for (const SourceFile& file : project.files) {
        names.units.insert(Lower(std::filesystem::path(file.path).stem().wstring()));
        names.files.insert(Lower(file.path));
        for (const SourceFile& member : file.members) {
            names.files.insert(Lower(member.path));
        }
        for (const PropertySection& section : file.sections) {
            for (const Property& property : section.properties) {
                if (property.name == L"Form") {
                    names.forms.insert(property.value);
                }
            }
        }
    }
    return names;
}

/// Tells the dialog why a virtual folder cannot have a name, or that it can. It does not refer to the project.
///
/// @param above    The folder it is in; nullptr for the top.
/// @param present  Its ID if it is there already.
std::function<std::wstring(const std::wstring&)> FolderCheck(const Project& project, const VirtualFolder* above,
                                                             const std::wstring& present)
{
    std::vector<std::wstring> names;
    for (const VirtualFolder& other : above ? above->children : project.folders) {
        if (!EqualNoCase(other.id, present)) {
            names.push_back(other.name);
        }
    }
    return [names = std::move(names)](const std::wstring& wanted) -> std::wstring {
        const bool taken = std::ranges::any_of(names, [&](const std::wstring& name) { return EqualNoCase(name, wanted); });
        return taken ? L"There is a folder of this name already." : L"";
    };
}

/// The folder that holds the one with the ID; nullptr if it is at the top.
const VirtualFolder* FolderAbove(const std::vector<VirtualFolder>& folders, const std::wstring& id)
{
    for (const VirtualFolder& folder : folders) {
        for (const VirtualFolder& child : folder.children) {
            if (EqualNoCase(child.id, id)) {
                return &folder;
            }
        }
        if (const VirtualFolder* above = FolderAbove(folder.children, id)) {
            return above;
        }
    }
    return nullptr;
}

constexpr int kRecentPosition  = 3;   // of the submenu in the File menu
constexpr int kProjectMenu     = 2;   // in the menu bar
constexpr int kViewMenu        = 4;
constexpr int kToolsMenu       = 5;
constexpr int kNewPosition     = 1;   // of the submenus in the Project menu
constexpr int kMovePosition    = 4;
constexpr int kCopyPathPosition = 14;
constexpr UINT kRecentLength   = 80;  // characters; longer paths lose their middle

// Not LR_SHARED: its cache ignores the size, so the small icon could come back as the large one.
// The window class keeps both icons until the process ends.
HICON LoadAppIcon(HINSTANCE hInstance, int cxMetric, int cyMetric)
{
    return static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                         GetSystemMetrics(cxMetric), GetSystemMetrics(cyMetric),
                                         LR_DEFAULTCOLOR));
}

/// Returns the selected files, none if the dialog was canceled.
///
/// @param folder  Where the dialog starts; empty for where it was the last time.
std::vector<std::filesystem::path> AskForFiles(HWND owner, const wchar_t* title,
                                               const std::vector<COMDLG_FILTERSPEC>& filters,
                                               const std::filesystem::path& folder)
{
    std::vector<std::filesystem::path> files;
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        return files;
    }
    dialog->SetFileTypes(static_cast<UINT>(filters.size()), filters.data());
    dialog->SetTitle(title);
    ComPtr<IShellItem> start;
    if (!folder.empty() && SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&start)))) {
        dialog->SetFolder(start.Get());
    }
    FILEOPENDIALOGOPTIONS options{};
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM);
    ComPtr<IShellItemArray> items;
    DWORD count = 0;
    if (dialog->Show(owner) != S_OK || FAILED(dialog->GetResults(&items)) || FAILED(items->GetCount(&count))) {
        return files;
    }
    for (DWORD i = 0; i < count; ++i) {
        ComPtr<IShellItem> item;
        wchar_t* path = nullptr;
        if (SUCCEEDED(items->GetItemAt(i, &item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            files.emplace_back(path);
            CoTaskMemFree(path);
        }
    }
    // The dialog puts the file clicked last first, whatever the list shows.
    std::ranges::sort(files, [](const std::filesystem::path& a, const std::filesystem::path& b) {
        return _wcsicmp(a.c_str(), b.c_str()) < 0;
    });
    return files;
}

bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return EqualNoCase(a.native(), b.native());
}

/// Such as a source and its header.
bool SameUnit(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return SamePath(std::filesystem::path(a).replace_extension(), std::filesystem::path(b).replace_extension());
}

/// The submenu that begins with a command, wherever it is in the menu.
HMENU SubMenuWith(HMENU menu, UINT first)
{
    for (int i = 0; i < GetMenuItemCount(menu); ++i) {
        if (const HMENU below = GetSubMenu(menu, i); below && GetMenuItemID(below, 0) == first) {
            return below;
        }
    }
    return nullptr;
}

/// Those for all projects, then those of the project, if there is one.
std::vector<Tool> LoadTools(const Project* project)
{
    std::vector<Tool> tools = Settings::LoadTools();
    if (project) {
        try {
            for (Tool& tool : ReadToolFile(EditorFile(project->path)).tools) {
                tool.ofProject = true;
                tools.push_back(std::move(tool));
            }
        } catch (const xml::Error&) { // a change would tell
        }
    }
    return tools;
}

std::wstring JoinNames(const std::vector<std::wstring>& names)
{
    std::wstring text;
    for (const std::wstring& name : names) {
        text += (text.empty() ? L"" : L", ") + name;
    }
    return text;
}

/// For a text in a menu, where a single ampersand would underline the next character.
std::wstring MenuText(std::wstring_view text)
{
    std::wstring result;
    for (const wchar_t c : text) {
        result.append(c == L'&' ? 2 : 1, c);
    }
    return result;
}

/// Whether the selection has moved up only because the node that contains it was collapsed.
bool Collapsed(const NMTREEVIEWW& change)
{
    if (change.action != TVC_UNKNOWN || !change.itemOld.hItem) {
        return false;
    }
    HTREEITEM item = change.itemOld.hItem;
    while (item && item != change.itemNew.hItem) {
        item = TreeView_GetParent(change.hdr.hwndFrom, item);
    }
    return item && change.itemNew.hItem != change.itemOld.hItem;
}

} // namespace

MainWindow::~MainWindow()
{
    if (icons_) {
        ImageList_Destroy(icons_);
        ImageList_Destroy(stateDots_);
        ImageList_Destroy(stateSigns_);
    }
    if (toolIcons_) {
        ImageList_Destroy(toolIcons_);
    }
    std::ranges::for_each(menuBitmaps_, DeleteObject);
    std::ranges::for_each(toolBitmaps_, DeleteObject);
    if (font_) {
        DeleteObject(font_);
    }
}

bool MainWindow::Create(HINSTANCE instance, const Settings::View& view, int showCommand)
{
    instance_ = instance;
    view_     = view;

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hIcon         = LoadAppIcon(instance, SM_CXICON, SM_CYICON);
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszMenuName  = MAKEINTRESOURCEW(IDR_MAIN);
    wc.lpszClassName = kClassName;
    wc.hIconSm       = LoadAppIcon(instance, SM_CXSMICON, SM_CYSMICON);
    if (!RegisterClassExW(&wc)) {
        return false;
    }

    const Settings::Window last = Settings::LoadWindow();
    const RECT& bounds = last.bounds;
    const bool known = !IsRectEmpty(&bounds);
    if (!CreateWindowExW(0, kClassName, kTitle, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                         known ? bounds.left : CW_USEDEFAULT, known ? bounds.top : CW_USEDEFAULT,
                         known ? bounds.right - bounds.left : CW_USEDEFAULT,
                         known ? bounds.bottom - bounds.top : CW_USEDEFAULT, nullptr, nullptr, instance, this)) {
        return false;
    }
    // What a shortcut asks for, such as minimized, comes first.
    const bool normal = showCommand == SW_SHOWNORMAL || showCommand == SW_SHOWDEFAULT;
    ShowWindow(hwnd_, last.maximized && normal ? SW_SHOWMAXIMIZED : showCommand);
    started_ = true;
    ShowFloats();
    return true;
}

LRESULT CALLBACK MainWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        auto* self = static_cast<MainWindow*>(create->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        // Scales the title bar and the menu; the manifest declares only the first version of per-monitor DPI.
        EnableNonClientDpiScaling(hwnd);
    }
    auto* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT MainWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (LRESULT result = 0; Theme::HandleMenuBar(hwnd_, msg, wParam, lParam, result)) {
        return result;
    }
    switch (msg) {
    case WM_CREATE:
        if (!CreateControls()) {
            return -1;
        }
        dpi_ = GetDpiForWindow(hwnd_);
        recentMenu_ = GetSubMenu(GetSubMenu(GetMenu(hwnd_), 0), kRecentPosition);
        moveMenu_ = GetSubMenu(GetSubMenu(GetMenu(hwnd_), kProjectMenu), kMovePosition);
        toolsMenu_ = GetSubMenu(GetMenu(hwnd_), kToolsMenu);
        ShowClaudeModel();
        configurationMenu_ = SubMenuWith(GetSubMenu(GetMenu(hwnd_), kProjectMenu), IDM_CONFIGURATION_FIRST);
        platformMenu_ = SubMenuWith(GetSubMenu(GetMenu(hwnd_), kProjectMenu), IDM_PLATFORM_FIRST);
        toolbarMenu_ = SubMenuWith(GetSubMenu(GetMenu(hwnd_), kViewMenu), IDM_TOOLBAR_FIRST);
        LoadToolbars();
        ApplyDpi();
        ApplyTheme();
        mainEditor_.file.SetZoom(view_.zoom);
        mainEditor_.file.SetMiniMapWidth(view_.miniMapWidth);
        ShowMiniMap(view_.miniMap);
        ApplyTextOptions();
        ApplyProjectOrder();
        history_.SetLength(view_.historyLength);
        editor_->designer.SetStructureHeight(view_.structureHeight);
        floatingFiles_ = Settings::LoadFloatingFiles();
        SwitchDesigner(view_.designer);
        FillRecentMenu(); // the settings page reads the menu, too
        output_.SetFindVisible(view_.outputFind);
        ShowOutput(view_.output);
        filter_.SetOptions(view_.searchContents, view_.searchRequires);
        changes_.ShowOthers(view_.unversioned, view_.ignored);
        focusPage_ = view_.pages.Active(false);
        UpdatePages();
        UpdateState();
        UpdateHistoryCommands();
        Updater::Start(view_.checkForUpdates, [this] { ShowUpdateState(); });
        ShowUpdateState();
        return 0;
    case WM_DPICHANGED: {
        dpi_ = LOWORD(wParam);
        ApplyDpi();
        UpdateIcons();
        const auto* r = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left,
                     r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout();
        return 0;
    }
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) {
            Layout();
            settingsPage_.Place();
        }
        return 0;
    case WM_DISPLAYCHANGE:
        FollowScreen();
        break;
    case WM_MOVE:
        FollowScreen();
        settingsPage_.Place();
        chat_.OnParentMoved();
        mainEditor_.file.CloseSymbols();
        return 0;
    case kLoadedMessage:
        OnLoaded(wParam);
        return 0;
    case kReferencesMessage:
        OnReferencesFound(wParam);
        return 0;
    case kStatusMessage:
        OnStatusRead(wParam);
        return 0;
    case kOriginalMessage:
        OnOriginalsRead(wParam);
        return 0;
    case kTortoiseMessage:
        --tortoises_;
        OnTortoiseClosed();
        return 0;
    case kSearchedMessage:
        OnContentsSearched(wParam);
        return 0;
    case kGeneratedMessage:
        OnGenerated(wParam);
        return 0;
    case kBuildMessage:
        OnBuildNews();
        return 0;
    case kDebugMessage:
        OnDebugNews();
        return 0;
    case kTextMessage:
        MarkModified();
        UpdateTitle();
        return 0;
    case kLeftMessage:
        CommitText();
        UpdateTree();
        return 0;
    case kToFileMessage:
        FocusFile();
        return 0;
    case kClosedMessage:
        closedWindows_.clear();
        return 0;
    case kFocusMessage: {
        const HWND focus = GetFocus();
        if (IsChild(explorer_.Handle(), focus)) {
            focusPage_ = Page::Filesystem;
            FollowPage(true);
        } else if (focus == tree_.Handle() || IsChild(filter_.Handle(), focus)) {
            focusPage_ = Page::Projects;
            FollowPage(false);
        }
        return 0;
    }
    case WM_COPYDATA:
        return OnHandedOver(*reinterpret_cast<const COPYDATASTRUCT*>(lParam));
    case kHandOverMessage:
        GoToHandedOver();
        return 0;
    case kVariablesMessage:
        if (IsWindowEnabled(hwnd_)) { // no dialog has the present content
            ReloadVariables();
        }
        return 0;
    case WM_ACTIVATEAPP: // C++Builder may have changed them
        if (wParam) {
            PostMessageW(hwnd_, kVariablesMessage, 0, 0);
            symbols_.Refresh();
            RefreshChanges();
        }
        break;
    case WM_ENABLE:
        for (const FloatingPanel* window : Windows()) {
            EnableWindow(window->Handle(), wParam != 0);
        }
        if (wParam) {
            PostMessageW(hwnd_, kVariablesMessage, 0, 0);
        }
        if (wParam && tortoiseClosed_) {
            tortoiseClosed_ = false;
            ++tortoises_; // it counts again
            PostMessageW(hwnd_, kTortoiseMessage, 0, 0);
        }
        if (wParam && debugGo_) {
            PostMessageW(hwnd_, kDebugMessage, 0, 0);
        }
        if (wParam && handedOver_) { // a dialog was closed
            PostMessageW(hwnd_, kHandOverMessage, 0, 0);
        }
        break;
    case WM_TIMER:
        if (wParam == kTreeTimer) {
            CommitText();
            UpdateTree();
            return 0;
        }
        if (wParam == kReferencesTimer) {
            CompleteReferences();
            return 0;
        }
        if (wParam == kProgressTimer) {
            ShowProgress();
            return 0;
        }
        if (wParam == kDropTimer) {
            ScrollTree();
            return 0;
        }
        if (wParam == kPlaceTimer) {
            RecordPlace();
            SaveWorkingFiles(false);
            return 0;
        }
        if (wParam == kSearchTimer) {
            KeepSearch();
            return 0;
        }
        if (wParam == kCycleTimer) {
            if (GetAsyncKeyState(VK_CONTROL) >= 0) {
                EndCycle();
            }
            return 0;
        }
        if (wParam == kProgramsTimer) {
            CheckPrograms();
            return 0;
        }
        if (wParam == kZoomMenuTimer) {
            KillTimer(hwnd_, kZoomMenuTimer);
            RECT part{};
            SendMessageW(status_, SB_GETRECT, kZoomPart, reinterpret_cast<LPARAM>(&part));
            POINT corner{part.left, part.top};
            ClientToScreen(status_, &corner);
            if (Designing()) {
                editor_->designer.ShowZoomMenu(corner);
            } else if (editor_->file.HasText()) {
                editor_->file.ShowZoomMenu(corner);
            }
            return 0;
        }
        break;
    case WM_SETFOCUS:
        // To what can be seen in this window
        if (const SidePages& pages = view_.pages; maximized_ == Zone::Files) {
            FocusEditor(mainEditor_);
        } else if (maximized_) {
            FocusPanel(PanelOnTop(*maximized_));
        } else if (pages.Visible(focusPage_) && !pages.Floating(focusPage_)) {
            SetFocus(PageHandle(focusPage_));
        } else if (pages.LeftVisible() || pages.RightVisible()) {
            SetFocus(PageHandle(pages.Active(!pages.LeftVisible())));
        } else {
            FocusEditor(mainEditor_);
        }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE) {
            if (const HWND focus = GetFocus(); IsChild(hwnd_, focus)) {
                lastFocus_ = chat_.HasFocus() ? chat_.Handle() : focus;
            }
        } else if (IsFloat(reinterpret_cast<HWND>(lParam)) && IsChild(hwnd_, lastFocus_) && IsWindowVisible(lastFocus_) &&
                   IsWindowEnabled(lastFocus_)) { // coming from the window of a panel or a file
            SetFocus(lastFocus_);
            return 0;
        }
        break;
    case WM_INITMENU: // also for the keys of a command that is disabled now
        editor_->file.CancelChord();
        break;
    case WM_COMMAND:
        if (lParam == 0 || toolbars_.Has(reinterpret_cast<HWND>(lParam))) {
            editor_->file.CancelChord();
        }
        if (LOWORD(wParam) == kPropertiesId && HIWORD(wParam) == PropertyPanel::kEdited) {
            FinishEditing();
            return 0;
        }
        if (LOWORD(wParam) == kTabsId || LOWORD(wParam) == kRightTabsId) {
            OnPageTabs(LOWORD(wParam) == kRightTabsId, HIWORD(wParam));
            return 0;
        }
        if (LOWORD(wParam) == kToolbarsId && HIWORD(wParam) == ToolbarArea::kDropped) {
            MoveToolbar(toolbars_.Dropped());
            return 0;
        }
        if (LOWORD(wParam) == kValueId) { // a notification of the edit control, not a command
            return 0;
        }
        if (LOWORD(wParam) == kOutputId) {
            if (HIWORD(wParam) == BuildOutput::kGo) {
                GoToMessage();
            } else if (HIWORD(wParam) == BuildOutput::kShowAll) {
                monitor_.ClearSelection();
            } else if (HIWORD(wParam) == BuildOutput::kFindToggled) {
                view_.outputFind = output_.FindVisible();
                SaveView();
            }
            return 0;
        }
        if (LOWORD(wParam) == kReferencesId) {
            switch (HIWORD(wParam)) {
            case ReferencesView::kGo:
                GoToReference();
                break;
            case ReferencesView::kRefresh:
                SearchReferencesAgain();
                break;
            case ReferencesView::kClose:
                ShowReferences(false);
                break;
            case ReferencesView::kOptions:
                view_.references = referencesView_.Options();
                SaveView();
                break;
            default:
                break;
            }
            return 0;
        }
        if (LOWORD(wParam) == kDebugId) {
            OnDebugView(HIWORD(wParam));
            return 0;
        }
        if (LOWORD(wParam) == kStacksId) {
            OnParallelStacks(HIWORD(wParam));
            return 0;
        }
        if (LOWORD(wParam) == kBottomTabsId) {
            const int code = HIWORD(wParam);
            const std::vector<Panel> panels = BottomPanels();
            const auto index = static_cast<size_t>(code == TabStrip::kChanged ? bottomTabs_.Active() : bottomTabs_.Pressed());
            if (index >= panels.size()) {
                return 0;
            }
            if (code == TabStrip::kChanged) {
                bottomTop_ = panels[index];
                ShowBottom();
                FocusPanel(panels[index]);
            } else if (code == TabStrip::kMaximize) {
                ToggleMaximized(Zone::Bottom);
            } else if (code == TabStrip::kFloat) {
                FloatPanel(panels[index]);
            } else if (code == TabStrip::kMenu) {
                const DWORD position = GetMessagePos();
                ShowTabMenu(panels[index], {GET_X_LPARAM(position), GET_Y_LPARAM(position)});
            }
            return 0;
        }
        if (LOWORD(wParam) == kTitleId) {
            if (maximized_ == Zone::Files && HIWORD(wParam) == PanelTitle::kFloat) {
                FloatDocument(DockedDocument());
            } else if (maximized_ && HIWORD(wParam) == PanelTitle::kFloat) {
                FloatPanel(PanelOnTop(*maximized_));
            } else if (maximized_) {
                ToggleMaximized(*maximized_);
            }
            return 0;
        }
        if (LOWORD(wParam) == kMonitorId) {
            if (HIWORD(wParam) == BuildMonitor::kGo) {
                SetFocus(output_.Handle());
            } else if (const BuildTimeline::Project* project = monitor_.Selected()) {
                output_.ShowProject(*project);
            } else {
                output_.ShowAll();
            }
            return 0;
        }
        // The button is for the file.
        if ((LOWORD(wParam) == IDM_EDIT_FIND || LOWORD(wParam) == IDM_EDIT_FIND_NEXT ||
             LOWORD(wParam) == IDM_EDIT_FIND_PREVIOUS) &&
            !toolbars_.Has(reinterpret_cast<HWND>(lParam)) && OutputVisible() && (output_.HasFocus() || !editor_->file.HasText())) {
            if (LOWORD(wParam) == IDM_EDIT_FIND) {
                output_.ShowFind();
            } else {
                output_.FindNext(LOWORD(wParam) == IDM_EDIT_FIND_NEXT);
            }
            return 0;
        }
        if (LOWORD(wParam) == kFileId && HIWORD(wParam) > FileView::kFindToggled) {
            if (Editor* editor = EditorWith(reinterpret_cast<HWND>(lParam))) { // otherwise it is being closed
                OnFileCommand(HIWORD(wParam), *editor);
            }
            return 0;
        }
        if (LOWORD(wParam) == kFileTabsId) {
            const Editor* editor = EditorWith(reinterpret_cast<HWND>(lParam));
            if (!editor || HIWORD(wParam) != TabStrip::kChanged) {
                return 0;
            }
            if (editor != editor_) {
                ActivateDocument(documents_.Find(editor->document), false);
            }
        }
        // The button closes the search bar as well; Ctrl+F and the menu only open it.
        if (LOWORD(wParam) == IDM_EDIT_FIND && toolbars_.Has(reinterpret_cast<HWND>(lParam)) && editor_->file.FindVisible() &&
            !Designing()) {
            editor_->file.HideFind();
            return 0;
        }
        OnCommand(LOWORD(wParam));
        settingsPage_.Refresh();
        return 0;
    case WM_NOTIFY: {
        auto* header = reinterpret_cast<NMHDR*>(lParam);
        if (header->hwndFrom == tree_.Handle() && header->code == TVN_GETINFOTIPW) {
            if (dropping_) { // the tree still asks when it scrolls
                reinterpret_cast<NMTVGETINFOTIPW*>(lParam)->pszText[0] = L'\0';
                return 0;
            }
            tree_.OnGetInfoTip(*reinterpret_cast<NMTVGETINFOTIPW*>(lParam));
            return 0;
        }
        if (header->hwndFrom == tree_.Handle() && header->code == TVN_SELCHANGINGW && tree_.GettingFocus()) {
            return TRUE; // prevents it
        }
        if (header->hwndFrom == tree_.Handle() && header->code == TVN_SELCHANGEDW && !tree_.Updating()) {
            if (!selecting_) {
                loose_.clear();
                FollowPage(false);
                const bool collapsed = Collapsed(reinterpret_cast<const NMTREEVIEWW&>(*header));
                if (collapsed) { // the user did not mean to open another file
                    followedNode_ = tree_.SelectedFile();
                }
                ShowSelection(!collapsed);
            }
            return 0;
        }
        if (header->hwndFrom == tree_.Handle() && header->code == NM_SETFOCUS) {
            PostMessageW(hwnd_, kFocusMessage, 0, 0);
            return 0;
        }
        if (header->hwndFrom == tree_.Handle() && header->code == NM_CLICK) {
            // On the node that is selected already nothing else would tell, but another file may be shown by now.
            TVHITTESTINFO hit{{GET_X_LPARAM(GetMessagePos()), GET_Y_LPARAM(GetMessagePos())}};
            ScreenToClient(tree_.Handle(), &hit.pt);
            const Document* shown = documents_.Active();
            if (TreeView_HitTest(tree_.Handle(), &hit) && (hit.flags & TVHT_ONITEM) &&
                hit.hItem == TreeView_GetSelection(tree_.Handle()) && !tree_.SelectedFile().empty() &&
                (!shown || !SamePath(shown->path, tree_.SelectedFile()))) {
                loose_.clear();
                FollowPage(false);
                ShowSelection(true);
            }
            return 0;
        }
        if (header->hwndFrom == tree_.Handle() && header->code == TVN_ITEMEXPANDINGW) {
            tree_.OnItemExpanding(*reinterpret_cast<NMTREEVIEWW*>(lParam));
            return FALSE; // allows it
        }
        if (header->hwndFrom == tree_.Handle() && header->code == TVN_BEGINDRAGW) {
            StartDrop(*reinterpret_cast<const NMTREEVIEWW*>(lParam));
            return 0;
        }
        if (header->hwndFrom == tree_.Handle() && header->code == NM_CUSTOMDRAW) {
            return tree_.OnCustomDraw(*reinterpret_cast<const NMTVCUSTOMDRAW*>(lParam));
        }
        if (header->hwndFrom == tree_.Handle() && header->code == TVN_KEYDOWN) {
            if (reinterpret_cast<const NMTVKEYDOWN*>(lParam)->wVKey == VK_DELETE) {
                OnCommand(tree_.SelectedPlatform() ? IDM_PLATFORM_DELETE : IDM_PROJECT_REMOVE);
            } else if (reinterpret_cast<const NMTVKEYDOWN*>(lParam)->wVKey == VK_F2) {
                OnCommand(IDM_FOLDER_RENAME);
            }
            return 0;
        }
        if (header->hwndFrom == tree_.Handle() && header->code == NM_DBLCLK) { // as in C++Builder
            TVHITTESTINFO hit{{GET_X_LPARAM(GetMessagePos()), GET_Y_LPARAM(GetMessagePos())}};
            ScreenToClient(tree_.Handle(), &hit.pt);
            const bool onNode = TreeView_HitTest(tree_.Handle(), &hit) && (hit.flags & TVHT_ONITEM);
            if (onNode && tree_.SelectedSource() && documents_.Active() &&
                SamePath(documents_.Active()->path, tree_.SelectedFile())) {
                KeepDocument(documents_.ActiveIndex());
                PostMessageW(hwnd_, kToFileMessage, 0, 0);
                break;
            }
            if (!onNode || (!tree_.SelectedConfiguration() && !tree_.SelectedPlatform())) {
                break;
            }
            ActivateSelectedLevel();
            return TRUE; // it does not expand
        }
        if (header->hwndFrom == properties_.ListHandle() && header->code == LVN_KEYDOWN &&
            reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey == VK_DELETE) {
            OnCommand(IDM_PROPERTY_REMOVE);
            return 0;
        }
        if (header->hwndFrom == status_ && (header->code == NM_CLICK || header->code == NM_DBLCLK)) {
            OnStatusClick(*reinterpret_cast<const NMMOUSE*>(lParam));
            return TRUE;
        }
        if (toolbars_.Has(header->hwndFrom) && header->code == TBN_DROPDOWN) {
            if (const int id = reinterpret_cast<const NMTOOLBARW*>(lParam)->iItem; id == IDM_FILE_OPEN) {
                ShowRecentMenu();
            } else {
                ShowList(id);
            }
            return TBDDRET_DEFAULT;
        }
        if (toolbars_.Has(header->hwndFrom) && header->code == TBN_GETINFOTIPW) {
            const auto& tip = *reinterpret_cast<const NMTBGETINFOTIPW*>(lParam);
            if (const std::wstring text = ButtonTip(tip.iItem); !text.empty() && tip.cchTextMax > 0) {
                lstrcpynW(tip.pszText, text.c_str(), tip.cchTextMax);
            }
            return 0;
        }
        if (toolbars_.Has(header->hwndFrom) && header->code == NM_CUSTOMDRAW) {
            if (LRESULT result = 0; Theme::DrawToolbar(lParam, result)) {
                return result;
            }
            break;
        }
        if (header->hwndFrom == properties_.ListHandle() && header->code == NM_CUSTOMDRAW) {
            if (LRESULT result = 0; Theme::DrawListView(lParam, result)) {
                return result;
            }
            break;
        }
        if (header->hwndFrom == properties_.ListHandle()) {
            properties_.OnNotify(*header);
            return 0;
        }
        break;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: // the read-only value; gray would look disabled
        return Theme::ColorText(wParam);
    case WM_ERASEBKGND: {
        RECT client{};
        GetClientRect(hwnd_, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client, Theme::Brush(Theme::Colors().window));
        return TRUE;
    }
    case WM_SETTINGCHANGE: // among others the app mode of Windows and high contrast
    case WM_SYSCOLORCHANGE:
        if (Theme::Update()) {
            ApplyTheme();
        }
        break;
    case WM_INITMENUPOPUP:
        if (reinterpret_cast<HMENU>(wParam) == recentMenu_) {
            FillRecentMenu();
            return 0;
        }
        if (reinterpret_cast<HMENU>(wParam) == moveMenu_) {
            FillMoveMenu(moveMenu_);
            return 0;
        }
        if (reinterpret_cast<HMENU>(wParam) == toolsMenu_) {
            FillToolsMenu(toolsMenu_);
            return 0;
        }
        if (reinterpret_cast<HMENU>(wParam) == configurationMenu_ || reinterpret_cast<HMENU>(wParam) == platformMenu_) {
            FillActiveMenus();
            return 0;
        }
        UpdateEditCommands(); // for the shortcuts as well, which come through here
        break;
    case WM_APPCOMMAND: // the buttons on the side of the mouse, also above a control
        if (const int command = GET_APPCOMMAND_LPARAM(lParam);
            command == APPCOMMAND_BROWSER_BACKWARD || command == APPCOMMAND_BROWSER_FORWARD) {
            OnCommand(command == APPCOMMAND_BROWSER_BACKWARD ? IDM_VIEW_BACK : IDM_VIEW_FORWARD);
            return TRUE;
        }
        break;
    case WM_CONTEXTMENU:
        if (reinterpret_cast<HWND>(wParam) == tree_.Handle()) {
            ShowTreeMenu({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            return 0;
        }
        if (reinterpret_cast<HWND>(wParam) == properties_.ListHandle()) {
            ShowPropertyMenu({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            return 0;
        }
        if (toolbars_.Has(reinterpret_cast<HWND>(wParam))) {
            TrackPopupMenuEx(toolbarMenu_, TPM_RIGHTBUTTON, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), hwnd_, nullptr);
            return 0;
        }
        break;
    case WM_PAINT: {
        const RECT monitorSplitter = MonitorSplitterRect();
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd_, &ps);
        for (const RECT& splitter : {TreeSplitterRect(), RightSplitterRect(), OutputSplitterRect(), MonitorSplitterRect()}) {
            if (!maximized_ || EqualRect(&splitter, &monitorSplitter)) {
                FillRect(dc, &splitter, Theme::Brush(Theme::Colors().face));
            }
        }
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_SETCURSOR: {
        POINT point{};
        GetCursorPos(&point);
        ScreenToClient(hwnd_, &point);
        const RECT treeSplitter = maximized_ ? RECT{} : TreeSplitterRect();
        const RECT rightSplitter = maximized_ ? RECT{} : RightSplitterRect();
        const RECT monitorSplitter = MonitorSplitterRect();
        if (LOWORD(lParam) == HTCLIENT && (PtInRect(&treeSplitter, point) || PtInRect(&rightSplitter, point) ||
                                           PtInRect(&monitorSplitter, point))) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return TRUE;
        }
        const RECT outputSplitter = maximized_ ? RECT{} : OutputSplitterRect();
        if (LOWORD(lParam) == HTCLIENT && PtInRect(&outputSplitter, point)) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
            return TRUE;
        }
        break;
    }
    case WM_LBUTTONDOWN:
        StartDragging({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_MOUSEMOVE:
        if (dropping_) {
            DragFile({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            return 0;
        }
        Drag({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_LBUTTONUP:
        if (dropping_) {
            const auto place = DropPlaceAt({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            ReleaseCapture();
            if (place) {
                MoveToFolder(place->folder);
            }
            return 0;
        }
        if (dragging_ != Splitter::None) {
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        dragging_ = Splitter::None;
        FinishDrop();
        return 0;
    case WM_QUERYENDSESSION:
        FinishEditing();
        return edited_.Modified().empty() || ConfirmDiscard();
    case WM_ENDSESSION: // Windows shuts down and sends no WM_CLOSE
        if (wParam) {
            RecordPlace();
            history_.Save();
            SaveWorkingFiles(true);
            SaveView();
            Settings::SaveWindow(hwnd_);
        }
        return 0;
    case WM_CLOSE:
        FinishEditing();
        if (!building_.empty() &&
            MessageBoxW(hwnd_, (L"A build of " + building_ + L" is running. Stop it?").c_str(), kTitle,
                        MB_YESNO | MB_ICONQUESTION) != IDYES) {
            return 0;
        }
        if (!ConfirmEndDebugging() || !ConfirmDiscard()) {
            return 0;
        }
        debugger_.Close();
        RecordPlace();
        history_.Save();
        SaveWorkingFiles(true);
        SaveView();
        Settings::SaveWindow(hwnd_);
        // Windows takes seconds to delete the nodes of a large group that is fully expanded.
        started_ = false;
        for (const FloatingPanel* window : Windows()) {
            ShowWindow(window->Handle(), SW_HIDE);
        }
        ShowWindow(hwnd_, SW_HIDE);
        DestroyWindow(hwnd_);
        return 0;
    case WM_DESTROY:
        loader_.Cancel();
        generator_.Cancel();
        buildRun_.Stop();
        debugger_.Close();
        referenceSearch_.Cancel();
        statusReader_.Cancel();
        symbols_.Stop();
        headers_.Stop();
        RemoveBuildSolution();
        Updater::Stop();
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

bool MainWindow::CreateControls()
{
    if (!CreateToolbars(kToolbarsId) || !filter_.Create(hwnd_, kFilterId, *this) || !tree_.Create(hwnd_, kTreeId) ||
        !explorer_.Create(hwnd_, kExplorerId, Settings::LoadExplorer(), *this) ||
        !searches_.Create(hwnd_, kSearchesId, Settings::SearchesFile(), *this) ||
        !working_.Create(hwnd_, kWorkingId, *this) || !changes_.Create(hwnd_, kChangesId, *this) ||
        !chat_.Create(hwnd_, kChatId, Settings::ChatUrl(), Settings::ChatFolder(), *this) ||
        !outlineView_.Create(hwnd_, kOutlineId, *this) || !tabs_.Create(hwnd_, kTabsId, {}) ||
        !documentTabs_.Create(hwnd_, kDocumentTabsId, *this) || !CreateEditor(mainEditor_, hwnd_) ||
        !properties_.Create(hwnd_, kPropertiesId, kValueId) || !output_.Create(hwnd_, kOutputId) ||
        !monitor_.Create(hwnd_, kMonitorId) ||
        !referencesView_.Create(hwnd_, kReferencesId, view_.references) ||
        !debugView_.Create(hwnd_, kDebugId, debugFile_.Watches()) || !stacksView_.Create(hwnd_, kStacksId) ||
        !bottomTabs_.Create(hwnd_, kBottomTabsId, {}) || !rightTabs_.Create(hwnd_, kRightTabsId, {}) ||
        !title_.Create(hwnd_, kTitleId)) {
        return false;
    }
    tabs_.AllowDragging();
    rightTabs_.AllowDragging();
    for (TabStrip* tabs : {&tabs_, &rightTabs_, &bottomTabs_}) {
        tabs->AllowDoubleClicks();
    }
    outlineView_.ShowComments(view_.outlineComments);
    output_.SetColors(Settings::LoadOutputColors());
    debugView_.ShowExternalCode(view_.externalCode);
    stacksView_.ShowExternalCode(view_.externalCode);
    status_ = CreateWindowExW(0, STATUSCLASSNAMEW, nullptr,
                              WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | SBARS_SIZEGRIP, 0, 0, 0, 0, hwnd_,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(kStatusId)), instance_, nullptr);
    if (!status_) {
        return false;
    }
    progress_ = CreateWindowExW(0, PROGRESS_CLASSW, nullptr, WS_CHILD, 0, 0, 0, 0, status_, nullptr, instance_,
                                nullptr);
    return progress_ != nullptr;
}

/// Font and sizes for the current DPI. The controls get the new font before the old one goes.
void MainWindow::ApplyDpi()
{
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi_);
    HFONT font = CreateFontIndirectW(&metrics.lfMessageFont);

    toolbars_.SetDpi(dpi_);
    for (const HWND bar : toolbars_.Bars()) {
        SendMessageW(bar, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
        SendMessageW(bar, TB_SETPADDING, 0, MAKELPARAM(Scale(8), Scale(8)));
    }

    for (size_t i = 0; i < kPanels; ++i) {
        if (const Panel panel = static_cast<Panel>(i); !floats_[i].Handle()) { // otherwise it has the font of its window
            SetPanelFont(panel, font, dpi_);
        }
    }
    tabs_.SetFont(font, dpi_);
    rightTabs_.SetFont(font, dpi_);
    bottomTabs_.SetFont(font, dpi_);
    title_.SetFont(font, dpi_);
    documentTabs_.SetFont(font, dpi_);
    mainEditor_.file.SetFont(font, dpi_);
    mainEditor_.tabs.SetFont(font, dpi_);
    mainEditor_.designer.SetViewFont(font, dpi_);
    SendMessageW(status_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);

    if (font_) {
        DeleteObject(font_);
    }
    font_ = font;
}

/// For the current DPI and theme.
void MainWindow::UpdateIcons()
{
    HIMAGELIST icons = CreateIcons(Scale(16), Theme::IsDark());
    for (const HWND bar : toolbars_.Bars()) {
        SendMessageW(bar, TB_SETIMAGELIST, 0, reinterpret_cast<LPARAM>(icons));
        SendMessageW(bar, TB_SETBUTTONSIZE, 0, 0); // the present height could stay with a lower DPI
        // Only a font makes a toolbar measure its buttons again; larger icons alone would cut off the texts.
        SendMessageW(bar, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    }
    UpdateToolIcons();
    MeasureButtons();
    TreeView_SetImageList(tree_.Handle(), icons, TVSIL_NORMAL);
    searches_.SetIcons(icons);
    working_.SetIcons(icons);
    outlineView_.SetIcons(icons);
    HIMAGELIST dots  = CreateStateIcons(Scale(16), Theme::IsDark(), true);
    HIMAGELIST signs = CreateStateIcons(Scale(16), Theme::IsDark(), false);
    TreeView_SetImageList(tree_.Handle(), dots, TVSIL_STATE);
    changes_.SetIcons(icons, signs);
    referencesView_.SetIcons(icons);
    if (icons_) {
        ImageList_Destroy(icons_);
        ImageList_Destroy(stateDots_);
        ImageList_Destroy(stateSigns_);
    }
    icons_      = icons;
    stateDots_  = dots;
    stateSigns_ = signs;
    // The context menus take them over from the menu bar.
    std::vector<HBITMAP> bitmaps;
    for (const auto& [id, icon] : {std::pair{IDM_FORM_ALIGN_GRID, Icon::AlignGrid},
                                   {IDM_FORM_FRONT, Icon::BringToFront},
                                   {IDM_FORM_BACK, Icon::SendToBack},
                                   {IDM_FORM_ALIGN, Icon::Align},
                                   {IDM_FORM_SIZE, Icon::Size},
                                   {IDM_FORM_SCALE, Icon::Scale},
                                   {IDM_FORM_TAB_ORDER, Icon::TabOrder},
                                   {IDM_FORM_CREATION_ORDER, Icon::CreationOrder},
                                   {IDM_FORM_FLIP_ALL, Icon::Flip},
                                   {IDM_PROJECT_RUN, Icon::Run},
                                   {IDM_PROGRAMS_END, Icon::Stop},
                                   {IDM_DEBUG_START, Icon::Debug},
                                   {IDM_DEBUG_CONTINUE, Icon::Run},
                                   {IDM_DEBUG_PAUSE, Icon::Pause},
                                   {IDM_DEBUG_STOP, Icon::Stop},
                                   {IDM_DEBUG_OVER, Icon::StepOver},
                                   {IDM_DEBUG_INTO, Icon::StepInto},
                                   {IDM_DEBUG_OUT, Icon::StepOut},
                                   {IDM_DEBUG_BREAKPOINT, Icon::Breakpoint},
                                   {IDM_BUILD_PROJECT, Icon::Build},
                                   {IDM_REBUILD_PROJECT, Icon::Rebuild},
                                   {IDM_CLEAN_PROJECT, Icon::Clean},
                                   {IDM_BUILD_GROUP, Icon::BuildAll},
                                   {IDM_REBUILD_GROUP, Icon::RebuildAll},
                                   {IDM_CLEAN_GROUP, Icon::CleanAll},
                                   {IDM_SVN_UPDATE, Icon::UpdateCopy},
                                   {IDM_SVN_COMMIT, Icon::Commit},
                                   {IDM_SVN_ITEM_COMMIT, Icon::Commit},
                                   {IDM_SVN_ITEM_UPDATE, Icon::UpdateCopy},
                                   {IDM_SVN_ITEM_DIFF, Icon::Differences},
                                   {IDM_SVN_ITEM_LOG, Icon::History},
                                   {IDM_SVN_ITEM_REVERT, Icon::Revert},
                                   {IDM_SVN_ITEM_EXPLORE, Icon::Folder},
                                   {IDM_SVN_ITEM_BRANCH, Icon::Branch},
                                   {IDM_SVN_ITEM_MERGE, Icon::Merge},
                                   {IDM_SVN_ITEM_REVISION, Icon::UpdateCopy},
                                   {IDM_SVN_ITEM_PROPS, Icon::Properties},
                                   {IDM_SVN_REFRESH, Icon::Reload},
                                   {IDM_SVN_ROOT, Icon::Folder}}) {
        bitmaps.push_back(CreateIconBitmap(icons_, {icon}));
        SetMenuPicture(GetMenu(hwnd_), static_cast<UINT>(id), bitmaps.back());
    }
    std::ranges::for_each(menuBitmaps_, DeleteObject);
    menuBitmaps_ = std::move(bitmaps);
}

/// All colors, at the start and after a switch between light and dark.
void MainWindow::ApplyTheme()
{
    Theme::ApplyToWindow(hwnd_);
    toolbars_.ApplyTheme();
    for (const HWND control : {tree_.Handle(), status_, progress_}) {
        Theme::ApplyToControl(control);
    }
    filter_.ApplyTheme();
    explorer_.ApplyTheme();
    searches_.ApplyTheme();
    working_.ApplyTheme();
    changes_.ApplyTheme();
    chat_.ApplyTheme();
    outlineView_.ApplyTheme();
    tabs_.ApplyTheme();
    rightTabs_.ApplyTheme();
    documentTabs_.ApplyTheme();
    for (Editor* editor : editors_) {
        editor->file.ApplyTheme();
        editor->tabs.ApplyTheme();
        editor->designer.ApplyTheme();
    }
    properties_.ApplyTheme();
    output_.ApplyTheme();
    monitor_.ApplyTheme();
    referencesView_.ApplyTheme();
    debugView_.ApplyTheme();
    stacksView_.ApplyTheme();
    bottomTabs_.ApplyTheme();
    title_.ApplyTheme();
    UpdateIcons();
    CheckMenuRadioItem(GetMenu(hwnd_), IDM_THEME_SYSTEM, IDM_THEME_DARK,
                       IDM_THEME_SYSTEM + static_cast<UINT>(Theme::Mode()), MF_BYCOMMAND);
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
    for (FloatingPanel* window : Windows()) {
        window->ApplyTheme();
    }
    settingsPage_.Refresh();
}

void MainWindow::SaveView()
{
    view_.theme = Theme::Mode();
    view_.zoom  = editor_->file.Zoom();
    view_.miniMapWidth = editor_->file.MiniMapWidth();
    view_.structureHeight = editor_->designer.StructureHeight();
    for (size_t i = 0; i < kPanels; ++i) {
        if (floats_[i].Handle()) {
            view_.floatBounds[i] = floats_[i].Bounds();
        }
    }
    Settings::SaveView(view_);
    for (const std::unique_ptr<Editor>& editor : fileWindows_) {
        RememberFloat(*editor, true);
    }
}

/// Without a change to its state and its picture.
static void SetMenuText(HMENU menu, UINT id, const wchar_t* text)
{
    MENUITEMINFOW item{sizeof(item)};
    item.fMask      = MIIM_STRING;
    item.dwTypeData = const_cast<wchar_t*>(text);
    SetMenuItemInfoW(menu, id, FALSE, &item);
}

/// To the file view, the designer and the menu.
void MainWindow::ApplyTextOptions()
{
    const TextOptions& options = view_.text;
    HMENU menu = GetMenu(hwnd_);
    for (Editor* editor : editors_) {
        editor->file.SetOptions(options);
        editor->designer.SetAids(view_.formGrid, view_.formGuidelines);
        editor->designer.SetLocked(view_.lockControls);
        editor->file.SetAssistance(view_.suggestions, view_.quickInfo);
        editor->file.SetCloseBrackets(view_.closeBrackets);
        editor->file.SetContinue(view_.claudeContinues);
        editor->file.SetNextEdit(view_.claudeSuggestsEdits);
    }
    for (const auto& [id, on] : {std::pair{IDM_VIEW_WORD_WRAP, options.wordWrap},
                                 {IDM_VIEW_FORM_GRID, view_.formGrid},
                                 {IDM_VIEW_FORM_GUIDES, view_.formGuidelines},
                                 {IDM_FORM_LOCK, view_.lockControls},
                                 {IDM_VIEW_SUGGESTIONS, view_.suggestions},
                                 {IDM_VIEW_QUICK_INFO, view_.quickInfo},
                                 {IDM_VIEW_CLOSE_BRACKETS, view_.closeBrackets},
                                 {IDM_CLAUDE_CONTINUE_AUTO, view_.claudeContinues},
                                 {IDM_CLAUDE_EDIT_AUTO, view_.claudeSuggestsEdits},
                                 {IDM_SHOW_SPACE_TAB, options.showSpaceTab},
                                 {IDM_SHOW_LINE_ENDS, options.showLineEnds},
                                 {IDM_SHOW_INDENT_GUIDES, options.showIndentGuides}}) {
        CheckMenuItem(menu, static_cast<UINT>(id), MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED));
    }
    if (const auto length = std::ranges::find(kHistoryLengths, view_.historyLength); length != std::end(kHistoryLengths)) {
        CheckMenuRadioItem(menu, IDM_HISTORY_LENGTH_FIRST, IDM_HISTORY_LENGTH_LAST,
                           IDM_HISTORY_LENGTH_FIRST + static_cast<UINT>(length - std::begin(kHistoryLengths)), MF_BYCOMMAND);
    }
    CheckMenuRadioItem(menu, IDM_TAB_SIZE_1, IDM_TAB_SIZE_8, IDM_TAB_SIZE_1 + static_cast<UINT>(options.tabWidth) - 1,
                       MF_BYCOMMAND);
}

/// To the tree and the menu.
void MainWindow::ApplyProjectOrder()
{
    tree_.SortByName(view_.projectsByName);
    CheckMenuRadioItem(GetMenu(hwnd_), IDM_SORT_BUILD_ORDER, IDM_SORT_NAME,
                       view_.projectsByName ? IDM_SORT_NAME : IDM_SORT_BUILD_ORDER, MF_BYCOMMAND);
}

/// Reads the list each time, since another instance may have changed it.
void MainWindow::FillRecentMenu()
{
    while (DeleteMenu(recentMenu_, 0, MF_BYPOSITION)) {
    }
    recent_ = Settings::LoadRecent();
    for (size_t i = 0; i < recent_.size(); ++i) {
        wchar_t path[kRecentLength]{};
        PathCompactPathExW(path, recent_[i].c_str(), kRecentLength, 0);
        std::wstring text = i < 9 ? std::format(L"&{} ", i + 1) : i == 9 ? L"1&0 " : L"";
        text += MenuText(path);
        AppendMenuW(recentMenu_, MF_STRING, IDM_RECENT_FIRST + i, text.c_str());
    }
    if (recent_.empty()) {
        AppendMenuW(recentMenu_, MF_STRING | MF_GRAYED, 0, L"(empty)");
        return;
    }
    AppendMenuW(recentMenu_, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(recentMenu_, MF_STRING, IDM_RECENT_CLEAR, L"&Clear List");
}

/// Below the arrow of the button Open.
void MainWindow::ShowRecentMenu()
{
    const RECT button = ButtonRect(IDM_FILE_OPEN);
    TPMPARAMS around{sizeof(around), button}; // if there is no room below, the menu opens above it
    TrackPopupMenuEx(recentMenu_, TPM_LEFTBUTTON | TPM_VERTICAL, button.left, button.bottom, hwnd_, &around);
}

/// In the Help menu, and with a button in the toolbar that is there only for a newer version.
void MainWindow::ShowUpdateState()
{
    HMENU menu = GetMenu(hwnd_);
    std::wstring text = Updater::MenuText();
    MENUITEMINFOW item{};
    item.cbSize     = sizeof(item);
    item.fMask      = MIIM_STRING;
    item.dwTypeData = text.data();
    SetMenuItemInfoW(menu, IDM_HELP_UPDATES, FALSE, &item);
    CheckMenuItem(menu, IDM_HELP_UPDATES_AUTO, MF_BYCOMMAND | (view_.checkForUpdates ? MF_CHECKED : MF_UNCHECKED));
    UpdateToolbars();
}

/// The update dialog, with the About dialog before it if that is asked for.
void MainWindow::ShowUpdates(bool about)
{
    // Above the settings page, if the command comes from there. The menu bar must not work then either.
    const HWND owner = GetLastActivePopup(hwnd_);
    EnableWindow(hwnd_, FALSE);
    const bool restart = (!about || ShowAbout(owner)) && Updater::ShowDialog(owner);
    EnableWindow(hwnd_, TRUE);
    SetForegroundWindow(owner);
    if (view_.checkForUpdates != Updater::Automatic()) {
        view_.checkForUpdates = Updater::Automatic();
        ShowUpdateState();
        SaveView();
    }
    if (restart) {
        restart_ = true;
        SendMessageW(hwnd_, WM_CLOSE, 0, 0);
        restart_ = !IsWindow(hwnd_); // otherwise the user has canceled that, to go on with changed files
    }
}

/// Between the pages on the left and the file; beside the window while these are hidden.
RECT MainWindow::TreeSplitterRect() const
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    RECT status{};
    GetWindowRect(status_, &status);
    const int left = view_.pages.LeftVisible() ? Scale(view_.treeWidth) : -Scale(kSplitterWidth);
    return {left, toolbars_.Height(), left + Scale(kSplitterWidth),
            client.bottom - (status.bottom - status.top)};
}

/// Between the file and the pages on the right; empty while these are hidden.
RECT MainWindow::RightSplitterRect() const
{
    if (!view_.pages.RightVisible()) {
        return {};
    }
    RECT client{};
    GetClientRect(hwnd_, &client);
    const RECT tree = TreeSplitterRect();
    const int width = Scale(kSplitterWidth);
    // In a narrow window these pages give way first, but not completely.
    const int rest = client.right - tree.right - width;
    int widest = std::max(rest - Scale(kMinFileWidth), Scale(kMinRightWidth));
    if (rest - widest < Scale(kMinFileWidth) / 2) { // the file would be gone
        widest = 0;
    }
    const int left   = std::max<int>(client.right - std::min(Scale(view_.rightWidth), widest) - width, tree.right);
    return {left, tree.top, left + width, tree.bottom};
}

/// Between the file and what is below it; empty while that is hidden.
RECT MainWindow::OutputSplitterRect() const
{
    if (!BottomVisible()) {
        return {};
    }
    RECT client{};
    GetClientRect(hwnd_, &client);
    const RECT tree  = TreeSplitterRect();
    const int width  = Scale(kSplitterWidth);
    const int right  = view_.pages.RightVisible() ? RightSplitterRect().left : client.right;
    // In a low window the output gives way to the file, but not completely.
    const int highest = std::max<int>(tree.bottom - tree.top - width - Scale(kMinFileHeight), Scale(kMinOutputHeight));
    const int top     = std::max<int>(tree.bottom - std::min(Scale(view_.outputHeight), highest) - width, tree.top);
    return {tree.right, top, right, top + width};
}

/// How far a maximized panel moves everything that it covers to the right, out of the window. There the sizes stay, so
/// that a long file with word wrap need not be wrapped again. 0 if none is maximized.
LONG MainWindow::CoveredShift() const
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    return maximized_ ? client.right : 0;
}

/// Of the output, the references and the debugger, above their tabs.
RECT MainWindow::BottomArea() const
{
    const RECT tree   = TreeSplitterRect();
    const LONG bottom = tree.bottom - bottomTabs_.Height();
    if (maximized_ == Zone::Bottom) {
        const LONG top = tree.top + title_.Height();
        return {0, top, CoveredShift(), std::max(top, bottom)};
    }
    const RECT above = OutputSplitterRect();
    const LONG shift = CoveredShift();
    return {above.left + shift, above.bottom, above.right + shift, std::max(above.bottom, bottom)};
}

/// Between the build monitor and the output, in the area of both.
RECT MainWindow::MonitorSplitterIn(const RECT& area) const
{
    const int width = Scale(kSplitterWidth);
    const int space = std::max<int>(0, area.right - area.left - width);
    const int least = std::min(Scale(kMinMonitorWidth), space / 2);
    const int left  = area.left + std::clamp(MulDiv(space, view_.monitorShare, 100), least, space - least);
    return {left, area.top, left + width, area.bottom};
}

/// Empty while one of them is hidden, or if they are in a window of their own.
RECT MainWindow::MonitorSplitterRect() const
{
    return OutputOnTop() && view_.monitor ? MonitorSplitterIn(BottomArea()) : RECT{};
}

/// @param left   Of the splitter, from the left edge of the monitor.
/// @param width  Of the monitor and the output.
void MainWindow::SetMonitorShare(int left, int width)
{
    const int space    = std::max(1, width - Scale(kSplitterWidth));
    view_.monitorShare = std::clamp(MulDiv(std::clamp(left, 0, space), 100, space), 5, 95); // as in the settings
}

void MainWindow::StartDragging(POINT point)
{
    if (const RECT monitorSplitter = MonitorSplitterRect(); PtInRect(&monitorSplitter, point)) {
        SetCapture(hwnd_);
        dragging_   = Splitter::Monitor;
        dragOffset_ = point.x - monitorSplitter.left;
        return;
    }
    if (maximized_) {
        return;
    }
    if (const RECT outputSplitter = OutputSplitterRect(); PtInRect(&outputSplitter, point)) {
        SetCapture(hwnd_);
        dragging_   = Splitter::Output;
        dragOffset_ = point.y - outputSplitter.top;
        return;
    }
    const RECT treeSplitter = TreeSplitterRect();
    const RECT rightSplitter = RightSplitterRect();
    if (PtInRect(&rightSplitter, point)) {
        SetCapture(hwnd_);
        dragging_   = Splitter::Right;
        dragOffset_ = point.x - rightSplitter.left;
    } else if (PtInRect(&treeSplitter, point)) {
        SetCapture(hwnd_);
        dragging_   = Splitter::Tree;
        dragOffset_ = point.x - treeSplitter.left;
    }
}

void MainWindow::Drag(POINT point)
{
    const auto unscale = [this](int value) {
        return MulDiv(value, USER_DEFAULT_SCREEN_DPI, static_cast<int>(dpi_));
    };
    if (dragging_ == Splitter::Tree) {
        RECT client{};
        GetClientRect(hwnd_, &client);
        const int right = view_.pages.RightVisible() ? kSplitterWidth + view_.rightWidth : 0;
        const int limit = unscale(client.right) - kSplitterWidth - kMinFileWidth - right;
        view_.treeWidth = std::max(kMinTreeWidth, std::min(unscale(point.x - dragOffset_), limit));
        Layout();
    } else if (dragging_ == Splitter::Right) {
        RECT client{};
        GetClientRect(hwnd_, &client);
        const int limit = unscale(client.right - TreeSplitterRect().right) - kSplitterWidth - kMinFileWidth;
        const int width = unscale(client.right - (point.x - dragOffset_)) - kSplitterWidth;
        view_.rightWidth = std::max(kMinRightWidth, std::min(width, limit));
        Layout();
    } else if (dragging_ == Splitter::Output) {
        const RECT tree  = TreeSplitterRect();
        const int limit  = unscale(tree.bottom - tree.top) - kSplitterWidth - kMinFileHeight;
        const int height = unscale(tree.bottom - (point.y - dragOffset_)) - kSplitterWidth;
        view_.outputHeight = std::max(kMinOutputHeight, std::min(height, limit));
        Layout();
    } else if (dragging_ == Splitter::Monitor) {
        const RECT area = BottomArea();
        SetMonitorShare(point.x - dragOffset_ - area.left, area.right - area.left);
        Layout();
    }
}

void MainWindow::Layout()
{
    if (maximized_ && !ZoneVisible(*maximized_)) { // it was closed or has got a window of its own
        maximized_.reset();
    }
    PlaceToolbars();
    SendMessageW(status_, WM_SIZE, 0, 0); // also moves it to the bottom at full width
    const auto place = [](HWND window, const RECT& area) {
        MoveWindow(window, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top), TRUE);
    };
    RECT client{};
    GetClientRect(hwnd_, &client);
    const RECT splitter = TreeSplitterRect();
    const LONG shift    = CoveredShift();
    if (maximized_) {
        title_.SetText(MaximizedTitle());
        place(title_.Handle(), {0, splitter.top, client.right, splitter.top + title_.Height()});
    }
    ShowWindow(title_.Handle(), maximized_ ? SW_SHOWNA : SW_HIDE);

    // The pages lie on each other, with the tabs below.
    const RECT sideSplitter = RightSplitterRect();
    const LONG side   = view_.pages.RightVisible() ? sideSplitter.left : client.right; // where the pages on the right begin
    const LONG bottom = std::max<LONG>(splitter.top, splitter.bottom - tabs_.Height());
    for (const bool right : {false, true}) {
        RECT area = right ? RECT{sideSplitter.right + shift, splitter.top, client.right + shift, bottom}
                          : RECT{shift, splitter.top, splitter.left + shift, bottom};
        if (maximized_ == (right ? Zone::Right : Zone::Left)) {
            area = {0, std::min(bottom, splitter.top + title_.Height()), client.right, bottom};
        }
        if (view_.pages.SideVisible(right)) {
            place((right ? rightTabs_ : tabs_).Handle(), {area.left, bottom, area.right, splitter.bottom});
        }
        for (const Page page : view_.pages.On(right)) {
            MovePanel(PanelOf(page), area);
        }
    }
    RECT middle{splitter.right, splitter.top, side, splitter.bottom};
    if (BottomVisible()) {
        const RECT area = BottomArea();
        place(bottomTabs_.Handle(), {area.left, area.bottom, area.right, splitter.bottom});
        for (const Panel panel : BottomPanels()) {
            MovePanel(panel, area);
        }
        middle.bottom = OutputSplitterRect().top;
    }
    if (maximized_ == Zone::Files) {
        middle = {0, std::min<LONG>(splitter.bottom, splitter.top + title_.Height()), client.right, splitter.bottom};
    } else {
        OffsetRect(&middle, shift, 0);
    }
    if (DockedDocument() != Documents::kNone) {
        const int below = std::min<int>(middle.bottom, middle.top + documentTabs_.Height());
        MoveWindow(documentTabs_.Handle(), middle.left, middle.top, std::max(0L, middle.right - middle.left),
                   below - middle.top, TRUE);
        middle.top = below;
    }
    LayoutEditor(mainEditor_, middle);
    // These have moved over each other, which leaves remains of one on the other.
    const bool shifted = std::exchange(top_, splitter.top) != splitter.top; // by another line of toolbars
    if (maximized_ != covering_ || view_.pages.LeftVisible() != leftShown_ || shifted) {
        if (maximized_ || covering_) {
            EnableCovered();
        }
        RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        covering_  = maximized_;
        leftShown_ = view_.pages.LeftVisible();
        edge_      = side;
    } else if (side != edge_) {
        const RECT moved{std::min(side, edge_), splitter.top, client.right, splitter.bottom};
        RedrawWindow(hwnd_, &moved, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        edge_ = side;
    }

    LayoutStatus();
    InvalidateRect(hwnd_, nullptr, TRUE);
}

/// The parts of the file are on the right, the last one with the size grip. While loading, the
/// progress bar covers the description.
void MainWindow::LayoutStatus()
{
    RECT client{};
    GetClientRect(status_, &client);
    const int zoom        = std::max(0L, client.right - Scale(kZoomWidth) - GetSystemMetricsForDpi(SM_CXVSCROLL, dpi_));
    const int description = std::max(0, zoom - Scale(kProgressWidth));
    const int width       = std::max(Scale(kSelectionWidth), selectionWidth_);
    const int selection   = std::clamp(description - width, std::min(description, Scale(kMinStatusWidth)), description);
    const int parts[kStatusParts]{selection, description, zoom, -1};
    SendMessageW(status_, SB_SETPARTS, kStatusParts, reinterpret_cast<LPARAM>(parts));
    RECT part{};
    SendMessageW(status_, SB_GETRECT, kDescriptionPart, reinterpret_cast<LPARAM>(&part));
    InflateRect(&part, -Scale(2), -Scale(3));
    MoveWindow(progress_, part.left, part.top, std::max(0L, part.right - part.left),
               std::max(0L, part.bottom - part.top), TRUE);
}

void MainWindow::OnCommand(int id)
{
    // In a field that is being filled in, these are for its text.
    if (id == IDM_EDIT_UNDO || id == IDM_EDIT_REDO) {
        const HWND focus = GetFocus();
        wchar_t name[16]{};
        GetClassNameW(focus, name, ARRAYSIZE(name));
        if (_wcsicmp(name, WC_EDITW) == 0 && !(GetWindowLongPtrW(focus, GWL_STYLE) & ES_READONLY)) {
            SendMessageW(focus, WM_UNDO, 0, 0); // a second time does it again
            return;
        }
    }
    FinishEditing();
    if (id >= IDM_RECENT_FIRST && static_cast<size_t>(id - IDM_RECENT_FIRST) < recent_.size()) {
        Open({recent_[static_cast<size_t>(id - IDM_RECENT_FIRST)]});
        return;
    }
    if (id >= IDM_MOVE_FIRST && static_cast<size_t>(id - IDM_MOVE_FIRST) < moveTargets_.size()) {
        MoveToFolder(std::wstring(moveTargets_[static_cast<size_t>(id - IDM_MOVE_FIRST)]));
        return;
    }
    if (id >= IDM_TOOLBAR_FIRST && id <= IDM_TOOLBAR_LAST) {
        ChangeToolbars(id);
        return;
    }
    if (id >= IDM_CONFIGURATION_FIRST && id <= IDM_PLATFORM_LAST) {
        const Project* project = ToolProject();
        const auto configuration = static_cast<size_t>(id - IDM_CONFIGURATION_FIRST);
        const auto platform      = static_cast<size_t>(id - IDM_PLATFORM_FIRST);
        if (project && id >= IDM_PLATFORM_FIRST && platform < platforms_.size()) {
            Activate({project}, nullptr, &platforms_[platform]);
        } else if (project && id < IDM_PLATFORM_FIRST && configuration < configurations_.size()) {
            Activate({project}, &configurations_[configuration], nullptr);
        }
        return;
    }
    if (id >= IDM_TOOL_FIRST && static_cast<size_t>(id - IDM_TOOL_FIRST) < tools_.size()) {
        RunTool(Tool(tools_[static_cast<size_t>(id - IDM_TOOL_FIRST)]));
        return;
    }
    if (id >= IDM_TAB_SIZE_1 && id <= IDM_TAB_SIZE_8) {
        view_.text.tabWidth = id - IDM_TAB_SIZE_1 + 1;
        ApplyTextOptions();
        SaveView();
        return;
    }
    if (id >= IDM_HISTORY_LENGTH_FIRST && id <= IDM_HISTORY_LENGTH_LAST) {
        view_.historyLength = kHistoryLengths[id - IDM_HISTORY_LENGTH_FIRST];
        history_.SetLength(view_.historyLength);
        ApplyTextOptions();
        SaveView();
        return;
    }
    if (id >= IDM_FORM_ALIGN_GRID && id < IDM_FORM_LOCK) {
        if (Designing()) {
            editor_->designer.Run(static_cast<FormDesigner::Command>(id - IDM_FORM_ALIGN_GRID));
        }
        return;
    }
    if (id >= IDM_SVN_COMMIT && id <= IDM_SVN_ITEM_PROPS && !(id >= IDM_SVN_UNVERSIONED && id <= IDM_CHANGE_PREVIOUS)) {
        RunSvn(id, SelectedTarget());
        return;
    }
    const auto toggle = [this](bool& option) {
        option = !option;
        ApplyTextOptions();
        SaveView();
    };
    switch (id) {
    case IDM_TOOLBAR_BUTTONS:
        ShowButtonMenu();
        break;
    case IDM_TOOLBAR_ALL:
    case IDM_TOOLBAR_RESET:
        ChangeToolbars(id);
        break;
    case IDM_FILE_SETTINGS:
        FillRecentMenu();
        settingsPage_.Show(hwnd_, [this](UINT command) { return DescribeSetting(command); });
        break;
    case IDM_SETTINGS_BACKUP:
        BackUpSettings();
        break;
    case IDM_SETTINGS_COMPARE:
        CompareSettings();
        break;
    case IDM_SETTINGS_BACKUP_FOLDER:
        ChooseBackupFolder();
        break;
    case IDM_LEVEL_ACTIVATE:
        ActivateSelectedLevel();
        break;
    case IDM_TOOLS_CONFIGURE:
        ConfigureTools();
        break;
    case IDM_PROJECT_RUN:
        RunProject();
        break;
    case IDM_PROGRAMS_END:
        EndPrograms();
        break;
    case IDM_PROJECT_START:
        if (const Project* project = StartProject()) {
            EditStartParameters(std::filesystem::path(project->path));
        }
        break;
    case IDM_BUILD_GROUP:
    case IDM_BUILD_PROJECT:
        StartBuild(BuildAction::Build, id == IDM_BUILD_GROUP);
        break;
    case IDM_REBUILD_GROUP:
    case IDM_REBUILD_PROJECT:
        StartBuild(BuildAction::Rebuild, id == IDM_REBUILD_GROUP);
        break;
    case IDM_CLEAN_GROUP:
    case IDM_CLEAN_PROJECT:
        StartBuild(BuildAction::Clean, id == IDM_CLEAN_GROUP);
        break;
    case IDM_BUILD_STOP:
        StopBuild();
        break;
    case IDM_VIEW_OUTPUT:
        ShowOutput(!OutputVisible());
        SaveView();
        break;
    case IDM_VIEW_MONITOR: // it cannot be there without the output
        ShowMonitor(!MonitorVisible());
        SaveView();
        break;
    case IDM_VIEW_REFERENCES:
        ShowReferences(!ReferencesVisible());
        break;
    case IDM_VIEW_DEBUG:
        ShowDebug(!DebugVisible());
        break;
    case IDM_VIEW_STACKS:
        ShowParallelStacks(!StacksVisible());
        SaveView();
        break;
    case IDM_DEBUG_START:
    case IDM_DEBUG_CONTINUE:
    case IDM_DEBUG_PAUSE:
    case IDM_DEBUG_STOP:
    case IDM_DEBUG_OVER:
    case IDM_DEBUG_INTO:
    case IDM_DEBUG_OUT:
    case IDM_DEBUG_RUN_TO:
    case IDM_DEBUG_BREAKPOINT:
    case IDM_DEBUG_REMOVE_ALL:
    case IDM_DEBUG_WATCH:
    case IDM_DEBUG_EXCEPTIONS:
    case IDM_DEBUG_EXTERNAL:
        OnDebugCommand(id);
        break;
    case IDM_REFACTOR_RENAME:
    case IDM_REFACTOR_SIGNATURE:
    case IDM_REFACTOR_EXTRACT:
    case IDM_DOCUMENT_SYMBOL:
    case IDM_DOCUMENT_FILE:
    case IDM_DOCUMENT_CODE:
        ChangeCode(id);
        break;
    case IDM_CLAUDE_KEY:
        AskForClaudeKey(GetLastActivePopup(hwnd_));
        break;
    case IDM_CLAUDE_MODEL_FIRST:
    case IDM_CLAUDE_MODEL_FIRST + 1:
    case IDM_CLAUDE_MODEL_LAST:
        Settings::SaveClaudeModel(static_cast<size_t>(id - IDM_CLAUDE_MODEL_FIRST));
        ShowClaudeModel();
        break;
    case IDM_OUTPUT_COLORS:
        ConfigureOutputColors();
        break;
    case IDM_VIEW_BACK:
    case IDM_VIEW_FORWARD:
        GoHistory(id == IDM_VIEW_BACK);
        break;
    case IDM_VIEW_HISTORY:
        ShowHistoryList();
        break;
    case IDM_VIEW_WORD_WRAP:
        toggle(view_.text.wordWrap);
        break;
    case IDM_VIEW_SUGGESTIONS:
        toggle(view_.suggestions);
        break;
    case IDM_VIEW_QUICK_INFO:
        toggle(view_.quickInfo);
        break;
    case IDM_VIEW_CLOSE_BRACKETS:
        toggle(view_.closeBrackets);
        break;
    case IDM_CLAUDE_CONTINUE_AUTO:
        toggle(view_.claudeContinues);
        break;
    case IDM_CLAUDE_EDIT_AUTO:
        toggle(view_.claudeSuggestsEdits);
        break;
    case IDM_VIEW_FORM_GRID:
        toggle(view_.formGrid);
        break;
    case IDM_VIEW_FORM_GUIDES:
        toggle(view_.formGuidelines);
        break;
    case IDM_FORM_LOCK:
        toggle(view_.lockControls);
        break;
    case IDM_FORM_HIDE:
        if (Designing()) {
            iconsHidden_ = !iconsHidden_;
            for (Editor* editor : editors_) {
                editor->designer.ShowNonVisual(!iconsHidden_);
            }
            SetMenuText(GetMenu(hwnd_), IDM_FORM_HIDE,
                        iconsHidden_ ? L"Show Non-Visual Co&mponents\tCtrl+H" : L"Hide Non-Visual Co&mponents\tCtrl+H");
        }
        break;
    case IDM_VIEW_MINIMAP:
        ShowMiniMap(!view_.miniMap);
        SaveView();
        break;
    case IDM_SHOW_SPACE_TAB:
        toggle(view_.text.showSpaceTab);
        break;
    case IDM_SHOW_LINE_ENDS:
        toggle(view_.text.showLineEnds);
        break;
    case IDM_SHOW_INDENT_GUIDES:
        toggle(view_.text.showIndentGuides);
        break;
    case IDM_FILE_OPEN:
        Open(AskForProjects(L"Open"));
        break;
    case IDM_FILE_ADD:
        Add(AskForProjects(L"Add Projects"));
        break;
    case IDM_FILE_NEW_PROJECT:
        AddNewProject();
        break;
    case IDM_FILE_RELOAD:
        if (view_.filesystem) {
            explorer_.Refresh();
            ReadFilesAgain();
        } else if (!open_.files.empty() && ConfirmDiscard()) {
            LoadRequest request = open_;
            request.reload = true;
            Load(std::move(request));
        }
        break;
    case IDM_RECENT_CLEAR:
        // Above the settings page, if the command comes from there.
        if (MessageBoxW(GetLastActivePopup(hwnd_), L"Clear the list of recent files?", kTitle,
                        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) {
            Settings::ClearRecent();
            FillRecentMenu();
        }
        break;
    case IDM_FILE_CLOSE:
        if (ConfirmDiscard()) {
            CloseFile();
        }
        break;
    case IDM_FILE_SAVE:
        Save();
        break;
    case IDM_EDIT_UNDO:
    case IDM_EDIT_REDO:
        UndoRedo(id == IDM_EDIT_UNDO);
        break;
    case IDM_EDIT_SUGGEST:
        editor_->file.Suggest();
        break;
    case IDM_CLAUDE_CONTINUE:
        editor_->file.Continue();
        break;
    case IDM_CLAUDE_EDIT:
        editor_->file.SuggestEdit();
        break;
    case IDM_EDIT_PARAMETERS:
        editor_->file.ShowParameters();
        break;
    case IDM_EDIT_COMMENT_LINES:
        editor_->file.Comment(FileView::CommentCommand::ToggleLines);
        break;
    case IDM_EDIT_COMMENT_BLOCK:
        editor_->file.Comment(FileView::CommentCommand::AddBlock);
        break;
    case IDM_EDIT_UNCOMMENT_BLOCK:
        editor_->file.Comment(FileView::CommentCommand::RemoveBlock);
        break;
    case IDM_PROJECT_ADD_FILES:
        AddFiles();
        break;
    case IDM_REFERENCE_ADD:
        AddReference();
        break;
    case IDM_RUNTIME_PACKAGES:
        LinkWithPackages();
        break;
    case IDM_NEW_FORM:
        AddNew(unit::Kind::Form);
        break;
    case IDM_NEW_FRAME:
        AddNew(unit::Kind::Frame);
        break;
    case IDM_NEW_DATA_MODULE:
        AddNew(unit::Kind::DataModule);
        break;
    case IDM_NEW_UNIT:
        AddNew(unit::Kind::Unit);
        break;
    case IDM_NEW_OTHER:
        AddNew(std::nullopt);
        break;
    case IDM_NEW_FOLDER:
        AddFolder();
        break;
    case IDM_CONFIGURATION_NEW:
        AddConfiguration();
        break;
    case IDM_OPTION_SET_NEW:
        AddOptionSet();
        break;
    case IDM_OPTION_SET_APPLY:
        ApplyOptionSet();
        break;
    case IDM_PLATFORM_ADD:
        AddPlatform();
        break;
    case IDM_PLATFORM_DELETE:
        DeletePlatform();
        break;
    case IDM_FOLDER_RENAME:
        RenameFolder();
        break;
    case IDM_MOVE_OUT:
        MoveToFolder({});
        break;
    case IDM_PROJECT_CLONE:
        CloneUnit();
        break;
    case IDM_PROJECT_REMOVE:
        RemoveSelected();
        break;
    case IDM_GENERATE_SOLUTION:
    case IDM_GENERATE_PROJECT:
        GenerateVisualStudio(id == IDM_GENERATE_SOLUTION);
        break;
    case IDM_PROJECT_ACTIVATE:
        ActivateSelected();
        break;
    case IDM_BUILD_SOONER:
    case IDM_BUILD_LATER:
        MoveInBuildOrder(id == IDM_BUILD_SOONER);
        break;
    case IDM_BUILD_ORDER:
        ChangeBuildOrder();
        break;
    case IDM_SHOW_IN_EXPLORER:
        ShowSelectedInExplorer();
        break;
    case IDM_COPY_NAME:
    case IDM_COPY_RELATIVE:
    case IDM_COPY_FULL:
        CopySelectedPath(id);
        break;
    case IDM_SORT_BUILD_ORDER:
    case IDM_SORT_NAME:
        view_.projectsByName = id == IDM_SORT_NAME;
        ApplyProjectOrder();
        ShowSelection(); // which points into the tree
        SaveView();
        break;
    case IDM_PROPERTY_ADD:
        AddProperty();
        break;
    case IDM_PROJECT_OPTIONS:
        ChangeOptions();
        break;
    case IDM_PROPERTY_REMOVE:
        RemoveProperty();
        break;
    case IDCANCEL: // IsDialogMessageW makes it from Escape
        if (dropping_) {
            ReleaseCapture();
        } else if (searches_.CancelDrop() || outlineView_.CancelDrop()) {
            break;
        } else if (loader_.Running()) {
            CancelLoading();
        } else if (generator_.Running()) {
            generator_.Stop();
        } else if (referencesView_.HasFocus()) {
            if (referenceSearch_.Running()) {
                referenceSearch_.Cancel();
                referencesView_.ShowProblem(L"The search was stopped");
            } else if (!referencesView_.OnEscape()) {
                ShowReferences(false);
            }
        } else if (debugView_.HasFocus()) {
            if (!debugView_.OnEscape()) {
                ShowDebug(false);
            }
        } else if (stacksView_.HasFocus()) {
            ShowParallelStacks(false);
            SaveView();
        } else if (output_.HasFocus()) {
            if (!output_.OnEscape()) {
                ShowOutput(false);
                SaveView();
            }
        } else if (GetFocus() == monitor_.Handle()) {
            if (monitor_.Selected()) {
                monitor_.ClearSelection();
            } else {
                ShowMonitor(false);
                SaveView();
            }
        } else if (IsChild(editor_->file.Handle(), GetFocus())) {
            editor_->file.HideFind();
        } else if (IsChild(editor_->designer.PanelHandle(), GetFocus())) {
            FocusFile();
        } else if (IsChild(working_.Handle(), GetFocus())) {
            working_.OnEscape();
        } else if (IsChild(outlineView_.Handle(), GetFocus())) {
            outlineView_.OnEscape();
        } else if (!SourceVisible() || IsChild(searches_.Handle(), GetFocus())) { // the fields are not to be seen
            break;
        } else if (view_.filesystem) {
            explorer_.OnEscape();
        } else {
            filter_.Clear();
        }
        break;
    case kFileId: // its search bar was opened or closed
        UpdateFindCommands();
        break;
    case kFileTabsId:
        SwitchDesigner(editor_->tabs.Active() == 0);
        SaveView();
        break;
    case IDM_VIEW_DESIGNER: {
        const bool focused = editor_->Contains(GetFocus());
        SwitchDesigner(!editor_->design);
        if (focused && FormShown()) {
            FocusFile();
        }
        SaveView();
        break;
    }
    case IDM_EDIT_FIND:
        if (Designing()) { // what is to be found is in the text
            SwitchDesigner(false);
        }
        UncoverFiles();
        editor_->file.ShowFind();
        UpdateFindCommands(); // a click on the button has changed it
        break;
    case IDM_VIEW_PROJECTS:
        FocusPage(Page::Projects);
        break;
    case IDM_VIEW_WORKING_FILES:
        FocusPage(Page::WorkingFiles);
        break;
    case IDM_VIEW_CHANGES:
        FocusPage(Page::Changes);
        break;
    case IDM_VIEW_CHAT:
        FocusPage(Page::Chat);
        break;
    case IDM_VIEW_OUTLINE:
        FocusPage(Page::Outline);
        break;
    case IDM_CHAT_SELECTION:
    case IDM_CHAT_FUNCTION:
    case IDM_CHAT_FILE:
        SendToChat(id);
        break;
    case IDM_SVN_REFRESH:
    case IDM_SVN_UNVERSIONED:
    case IDM_SVN_IGNORED:
    case IDM_SVN_ROOT:
        OnChangesCommand(id);
        break;
    case IDM_CHANGE_NEXT:
    case IDM_CHANGE_PREVIOUS:
        GoToChange(id == IDM_CHANGE_NEXT);
        break;
    case IDM_VIEW_FILESYSTEM:
        FocusPage(Page::Filesystem);
        break;
    case IDM_VIEW_SEARCHES:
        FocusPage(Page::Searches);
        break;
    case IDM_VIEW_RIGHT:
        ToggleZone(Zone::Right);
        break;
    case IDM_VIEW_LEFT:
        ToggleZone(Zone::Left);
        break;
    case IDM_VIEW_BOTTOM:
        ToggleZone(Zone::Bottom);
        break;
    case IDM_RIGHT_WORKING_FILES:
        MovePage(Page::WorkingFiles, !view_.pages.OnRight(Page::WorkingFiles));
        break;
    case IDM_RIGHT_CHANGES:
        MovePage(Page::Changes, !view_.pages.OnRight(Page::Changes));
        break;
    case IDM_RIGHT_FILESYSTEM:
        MovePage(Page::Filesystem, !view_.pages.OnRight(Page::Filesystem));
        break;
    case IDM_RIGHT_SEARCHES:
        MovePage(Page::Searches, !view_.pages.OnRight(Page::Searches));
        break;
    case IDM_RIGHT_PROPERTIES:
        MovePage(Page::Properties, !view_.pages.OnRight(Page::Properties));
        break;
    case IDM_RIGHT_CHAT:
        MovePage(Page::Chat, !view_.pages.OnRight(Page::Chat));
        break;
    case IDM_RIGHT_OUTLINE:
        MovePage(Page::Outline, !view_.pages.OnRight(Page::Outline));
        break;
    case IDM_DOCUMENT_KEEP:
        KeepDocument(documents_.ActiveIndex());
        break;
    case IDM_DOCUMENT_NEXT:
    case IDM_DOCUMENT_PREVIOUS:
        NextDocument(id == IDM_DOCUMENT_NEXT);
        break;
    case IDM_DOCUMENT_CLOSE:
        if (documents_.Active()) {
            CloseDocument(documents_.ActiveIndex());
        }
        break;
    case IDM_DOCUMENT_CLOSE_OTHERS:
        if (documents_.Active()) {
            CloseOtherDocuments(documents_.ActiveIndex());
        }
        break;
    case IDM_DOCUMENT_CLOSE_ALL:
        CloseAllDocuments();
        break;
    case IDM_PANE_NEXT:
    case IDM_PANE_PREVIOUS:
        if (!IsChild(hwnd_, GetFocus())) { // from another window back to this one
            SetFocus(hwnd_);
            FocusEditor(mainEditor_);
        } else if (const HWND next = GetNextDlgTabItem(hwnd_, chat_.HasFocus() ? chat_.Handle() : GetFocus(),
                                                       id == IDM_PANE_PREVIOUS)) {
            SetFocus(next);
        }
        break;
    case IDM_EDIT_SAVE_SEARCH:
        OnSaveSearch();
        break;
    case IDM_EDIT_FIND_IN_FILES:
        ShowPage(Page::Filesystem);
        SaveView();
        explorer_.FocusSearch();
        break;
    case IDM_SEARCH_UNITS:
        SearchUnits();
        break;
    case IDM_FIND_SYMBOL:
        FindSymbol();
        break;
    case IDM_FIND_REFERENCES:
        FindReferences();
        break;
    case IDM_REFERENCE_NEXT:
    case IDM_REFERENCE_PREVIOUS:
        if (references_) {
            referencesView_.Next(id == IDM_REFERENCE_NEXT);
        }
        break;
    case IDM_LIST_SYMBOLS:
        if (!Designing()) {
            UncoverFiles();
            editor_->file.ShowSymbols();
        }
        break;
    case IDM_GO_TO_SYMBOL:
        GoToSymbol();
        break;
    case IDM_GO_TO_OTHER_FILE:
        GoToOtherFile();
        break;
    case IDM_GO_TO_FORM:
        GoToForm();
        break;
    case IDM_EDIT_FIND_NEXT:
    case IDM_EDIT_FIND_PREVIOUS:
        if (Designing()) {
            SwitchDesigner(false);
        }
        editor_->file.FindNext(id == IDM_EDIT_FIND_NEXT);
        break;
    case IDM_HELP_TOPIC:
        ShowHelp();
        break;
    case IDM_HELP_UPDATES:
    case IDM_HELP_ABOUT:
        ShowUpdates(id == IDM_HELP_ABOUT);
        break;
    case IDM_HELP_UPDATES_AUTO:
        view_.checkForUpdates = !view_.checkForUpdates;
        Updater::SetAutomatic(view_.checkForUpdates);
        ShowUpdateState();
        SaveView();
        break;
    case IDM_FILE_EXIT:
        SendMessageW(hwnd_, WM_CLOSE, 0, 0);
        break;
    case IDM_EDIT_COPY_VALUE:
        properties_.CopyValue();
        break;
    case IDM_EDIT_COPY_JSON:
        properties_.CopyAllAsJson();
        break;
    case IDM_VIEW_PROPERTIES:
        ToggleProperties();
        break;
    case IDM_THEME_SYSTEM:
    case IDM_THEME_LIGHT:
    case IDM_THEME_DARK:
        Theme::SetMode(static_cast<ThemeMode>(id - IDM_THEME_SYSTEM));
        ApplyTheme();
        SaveView();
        break;
    case IDM_VIEW_EXPAND_ALL:
        if (SearchesMeant()) {
            searches_.ExpandAll(true);
        } else {
            tree_.ExpandAll(true);
        }
        break;
    case IDM_VIEW_COLLAPSE_ALL:
        if (SearchesMeant()) {
            searches_.ExpandAll(false);
        } else if (view_.filesystem) {
            explorer_.CollapseAll();
        } else {
            tree_.ExpandAll(false);
        }
        break;
    default:
        break;
    }
}

/// Of C++Builder, for what has the focus: the word at the caret, the component or property of a form, or the
/// option of a project.
void MainWindow::ShowHelp()
{
    const HWND focus = GetFocus();
    docwiki::Topic topic; // the main page
    if (Designing() && (focus == editor_->designer.ViewHandle() || IsChild(editor_->designer.PanelHandle(), focus))) {
        topic = editor_->designer.HelpTopic();
    } else if (properties_.HasFocus()) {
        topic = docwiki::ForOption(properties_.SelectedName());
    } else if (!Designing() && editor_->file.HasText() && IsChild(editor_->file.Handle(), focus)) {
        const std::string text = editor_->file.Text();
        const size_t caret     = editor_->file.CaretPosition();
        const std::filesystem::path path(editor_->file.Path());
        const Language language = LanguageOf(path);
        if (language == Language::Form) {
            topic = docwiki::ForForm(text, caret);
        } else if (language == Language::Cpp || language == Language::Pascal) {
            std::string header;
            if (const auto file = std::filesystem::path(path).replace_extension(L".h"); file != path) {
                OnReadForm(file, header);
            }
            topic = docwiki::ForCode(text, caret, header);
        } else {
            topic = docwiki::ForWord(text, caret);
        }
    }
    const bool opened = docwiki::Open(hwnd_, topic);
    SetStatus((opened ? L"Help: " : L"The browser cannot be opened: ") + docwiki::Url(topic));
}

/// The commands of the menu bar with their state and picture; 0 stands for a separator.
void MainWindow::AppendCommands(HMENU menu, std::initializer_list<int> ids) const
{
    for (const int id : ids) {
        const auto command = static_cast<UINT>(id);
        wchar_t text[200]{};
        GetMenuStringW(GetMenu(hwnd_), command, text, ARRAYSIZE(text), MF_BYCOMMAND);
        const UINT state = GetMenuState(GetMenu(hwnd_), command, MF_BYCOMMAND) & (MF_GRAYED | MF_DISABLED);
        AppendMenuW(menu, id == 0 ? MF_SEPARATOR : MF_STRING | state, command, id == 0 ? nullptr : text);
        MENUITEMINFOW picture{sizeof(picture), MIIM_BITMAP};
        if (id != 0 && GetMenuItemInfoW(GetMenu(hwnd_), command, FALSE, &picture) && picture.hbmpItem) {
            SetMenuPicture(menu, command, picture.hbmpItem);
        }
    }
}

/// For the node under the mouse, which gets selected, or the selected one.
void MainWindow::ShowTreeMenu(POINT point)
{
    const HWND tree = tree_.Handle();
    if (point.x == -1 && point.y == -1) { // opened with the keyboard
        RECT item{};
        if (const HTREEITEM selected = TreeView_GetSelection(tree)) {
            TreeView_GetItemRect(tree, selected, &item, TRUE);
        }
        point = {item.left, item.bottom};
        ClientToScreen(tree, &point);
    } else {
        TVHITTESTINFO hit{point};
        ScreenToClient(tree, &hit.pt);
        if (const HTREEITEM item = TreeView_HitTest(tree, &hit)) {
            TreeView_SelectItem(tree, item);
        }
    }
    SetFocus(tree); // a click with the right button does not move it
    FinishEditing();
    UpdateEditCommands();
    HMENU menu = CreatePopupMenu();
    const auto appendMenu = [&](int position) { // the submenu of the menu bar with its text and state
        const HMENU project = GetSubMenu(GetMenu(hwnd_), kProjectMenu);
        wchar_t text[200]{};
        GetMenuStringW(project, static_cast<UINT>(position), text, ARRAYSIZE(text), MF_BYPOSITION);
        const UINT state = GetMenuState(project, static_cast<UINT>(position), MF_BYPOSITION) & (MF_GRAYED | MF_DISABLED);
        const HMENU below = CreatePopupMenu();
        AppendMenuW(menu, MF_POPUP | (state & 0xFF), reinterpret_cast<UINT_PTR>(below), text);
        return below;
    };
    const auto appendPossible = [&](std::initializer_list<int> ids) { // leaves out what is not possible here
        for (const int id : ids) {
            if (!(GetMenuState(GetMenu(hwnd_), static_cast<UINT>(id), MF_BYCOMMAND) & (MF_GRAYED | MF_DISABLED))) {
                AppendCommands(menu, {id});
            }
        }
    };
    const auto endsWithSeparator = [&menu] { // GetMenuState() mixes the number of entries into that of a submenu
        MENUITEMINFOW last{sizeof(last), MIIM_FTYPE};
        const int count = GetMenuItemCount(menu);
        return count > 0 && GetMenuItemInfoW(menu, static_cast<UINT>(count - 1), TRUE, &last) &&
               (last.fType & MFT_SEPARATOR);
    };
    const auto appendSeparator = [&] { // none at the top, nor two in a row
        if (GetMenuItemCount(menu) > 0 && !endsWithSeparator()) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
    };
    const auto appendFile = [&](bool tools) { // for a node that is a file
        if (!SelectedPath().empty()) {
            appendSeparator();
            AppendCommands(menu, {IDM_SHOW_IN_EXPLORER});
            AppendCommands(appendMenu(kCopyPathPosition), {IDM_COPY_NAME, IDM_COPY_RELATIVE, IDM_COPY_FULL});
        }
        if (tools) {
            appendSeparator();
            const HMENU toolsMenu = CreatePopupMenu();
            FillToolsMenu(toolsMenu);
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(toolsMenu), L"&Tools");
        }
    };
    // Each node has only the commands for itself; the menu bar has all of them.
    switch (tree_.SelectedKind()) {
    case ProjectTree::Kind::Group:
        AppendCommands(menu, {IDM_FILE_ADD, IDM_FILE_NEW_PROJECT});
        appendSeparator();
        appendPossible({IDM_BUILD_GROUP, IDM_REBUILD_GROUP, IDM_CLEAN_GROUP, IDM_BUILD_STOP});
        appendSeparator();
        appendPossible({IDM_BUILD_ORDER, IDM_GENERATE_SOLUTION});
        appendFile(true);
        break;
    case ProjectTree::Kind::Project:
        appendPossible({IDM_BUILD_PROJECT, IDM_REBUILD_PROJECT, IDM_CLEAN_PROJECT, IDM_BUILD_STOP, IDM_PROJECT_RUN, IDM_DEBUG_START,
                        IDM_PROJECT_START});
        appendSeparator();
        appendPossible({IDM_PROJECT_ACTIVATE, IDM_BUILD_SOONER, IDM_BUILD_LATER, IDM_PROJECT_REMOVE});
        appendSeparator();
        appendPossible({IDM_PROJECT_OPTIONS, IDM_GENERATE_PROJECT});
        appendFile(true);
        break;
    case ProjectTree::Kind::Settings:
        if (!ProjectsToActivate().empty() || ProjectsWithoutSelectedLevel() > 0) {
            AppendMenuW(menu, MF_STRING, IDM_LEVEL_ACTIVATE, L"&Set as Active");
            appendSeparator();
        }
        appendPossible({IDM_CONFIGURATION_NEW, IDM_OPTION_SET_NEW, IDM_OPTION_SET_APPLY, IDM_PLATFORM_ADD, IDM_PLATFORM_DELETE});
        appendSeparator();
        appendPossible({IDM_PROPERTY_ADD, IDM_PROJECT_OPTIONS});
        appendFile(false);
        break;
    case ProjectTree::Kind::Contains:
    case ProjectTree::Kind::Folder:
        AppendCommands(menu, {IDM_PROJECT_ADD_FILES});
        AppendCommands(appendMenu(kNewPosition), {IDM_NEW_FORM, IDM_NEW_FRAME, IDM_NEW_DATA_MODULE, 0, IDM_NEW_UNIT, 0,
                                                  IDM_NEW_OTHER, 0, IDM_NEW_FOLDER});
        appendSeparator();
        appendPossible({IDM_FOLDER_RENAME, IDM_PROJECT_REMOVE});
        break;
    case ProjectTree::Kind::File:
        appendPossible({IDM_PROJECT_CLONE});
        if (CanMoveSelected()) {
            FillMoveMenu(appendMenu(kMovePosition));
        }
        appendPossible({IDM_PROJECT_REMOVE});
        appendFile(true);
        break;
    case ProjectTree::Kind::Requires:
        AppendCommands(menu, {IDM_REFERENCE_ADD});
        appendSeparator();
        appendPossible({IDM_RUNTIME_PACKAGES, IDM_PROJECT_OPTIONS});
        CheckMenuItem(menu, IDM_RUNTIME_PACKAGES,
                      tree_.SelectedProject() && tree_.SelectedProject()->runtimePackages ? MF_CHECKED : MF_UNCHECKED);
        break;
    case ProjectTree::Kind::Reference:
        appendPossible({IDM_PROJECT_REMOVE});
        appendFile(false);
        break;
    default: // a directory, whose files are added with "Contains"
        break;
    }
    if (const SvnTarget target = SelectedTarget(); !target.files.empty()) {
        appendSeparator();
        AppendSvnMenu(menu, target);
    }
    if (endsWithSeparator()) {
        DeleteMenu(menu, static_cast<UINT>(GetMenuItemCount(menu) - 1), MF_BYPOSITION);
    }
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
}

/// The commands of the menu bar for the properties.
void MainWindow::ShowPropertyMenu(POINT point)
{
    FinishEditing();
    UpdateEditCommands();
    if (point.x == -1 && point.y == -1) { // opened with the keyboard
        point = {Scale(20), Scale(20)};
        ClientToScreen(properties_.ListHandle(), &point);
    }
    HMENU menu = CreatePopupMenu();
    AppendCommands(menu, {IDM_PROPERTY_ADD, IDM_PROPERTY_REMOVE, 0, IDM_EDIT_COPY_VALUE, IDM_EDIT_COPY_JSON, 0,
                          IDM_HELP_TOPIC});
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
}

std::vector<std::filesystem::path> MainWindow::AskForProjects(const wchar_t* title)
{
    return AskForFiles(hwnd_, title,
                       {{L"C++Builder projects and groups (*.cbproj;*.groupproj)", L"*.cbproj;*.groupproj"},
                        {L"C++Builder projects (*.cbproj)", L"*.cbproj"},
                        {L"Project groups (*.groupproj)", L"*.groupproj"}},
                       {});
}

void MainWindow::Open(std::vector<std::filesystem::path> files, std::optional<Place> place)
{
    FinishEditing();
    if (files.empty() || !ConfirmDiscard()) {
        return;
    }
    const bool temporary = files.size() > 1;
    LoadRequest request{std::move(files), temporary};
    request.place = std::move(place);
    Load(std::move(request));
}

void MainWindow::Add(std::vector<std::filesystem::path> files, std::optional<Place> place)
{
    if (files.empty()) {
        return;
    }
    LoadRequest request{{}, true, true};
    if (loader_.Running()) { // starting again drops what is being read, so ask for that as well
        request = loader_.Request();
        request.temporary = true;
        request.reload    = false;
    }
    std::ranges::move(files, std::back_inserter(request.files));
    if (place) {
        request.place = std::move(place);
    }
    Load(std::move(request));
}

void MainWindow::Load(LoadRequest request)
{
    if (request.files.empty()) {
        return;
    }
    if (request.place) {
        std::error_code error;
        for (std::filesystem::path* path : {&request.place->project, &request.place->file}) {
            if (std::filesystem::path full = std::filesystem::absolute(*path, error); !path->empty() && !error) {
                *path = std::move(full);
            }
        }
    }
    for (std::filesystem::path& file : request.files) {
        std::error_code error;
        if (std::filesystem::path full = std::filesystem::absolute(file, error); !error) {
            file = std::move(full);
        }
    }
    if (!request.add) {
        LockFiles(true); // what is typed now would get lost
    }
    loader_.Start(std::move(request), hwnd_, kLoadedMessage);
    SetTimer(hwnd_, kProgressTimer, kProgressInterval, nullptr);
}

void MainWindow::OnLoaded(WPARAM run)
{
    std::unique_ptr<LoadResult> result = loader_.Take(run);
    if (!result) {
        return;
    }
    HideProgress();
    PostMessageW(hwnd_, kHandOverMessage, 0, 0);
    LockFiles(false);
    FinishEditing();
    LoadRequest& request = result->request;
    std::optional<Place> place = std::exchange(request.place, std::nullopt);
    const bool another = !request.add;
    const bool reload  = request.reload;
    const bool focus   = place.has_value(); // it was asked for
    if (!request.reload && result->error.empty()) {
        ShowPage(Page::Projects, false); // what was opened is there
    }
    if (!result->error.empty()) {
        const std::wstring what = request.files.size() == 1 ? request.files.front().wstring() : L"the files";
        const std::wstring message = L"Cannot open " + what + L"\n\n" + result->error;
        MessageBoxW(hwnd_, message.c_str(), kTitle, MB_OK | MB_ICONERROR);
        // Not if only its drive is missing at the moment.
        std::error_code error;
        if (request.files.size() == 1 && std::filesystem::exists(request.files.front().root_path(), error) &&
            !std::filesystem::exists(request.files.front(), error)) {
            Settings::RemoveRecent(request.files.front());
        }
        return;
    }
    if (!request.reload) {
        std::vector<std::filesystem::path> files;
        std::ranges::copy_if(request.files, std::back_inserter(files), [](const std::filesystem::path& file) {
            std::error_code error;
            return std::filesystem::exists(file, error);
        });
        Settings::AddRecent(files);
    }

    bool restored = false; // what was open the last time, even if that was nothing
    size_t known = 0; // projects to add that were there already
    if (request.add) {
        const size_t count = result->group.projects.size();
        if (tree_.Content().kind == ProjectGroup::Kind::File && !open_.files.empty()) {
            known = AddToGroup(std::move(result->group));
        } else {
            known = count - tree_.Add(std::move(result->group));
            std::ranges::move(request.files, std::back_inserter(open_.files));
            open_.temporary = true;
            MarkModified(); // of a project that was changed, removed and is back again
        }
    } else {
        RecordPlace();
        for (const Editor* editor : editors_) {
            KeepState(*editor);
        }
        const std::wstring selected = tree_.SelectedFile();
        const std::filesystem::path project = tree_.SelectedProject() ? tree_.SelectedProject()->path : std::filesystem::path();
        if (!reload) {
            SaveWorkingFiles(true);
            loose_.clear();
            documents_.Clear();
            followedNode_.clear();
        }
        for (Editor* editor : editors_) {
            editor->file.Clear(); // so that a reload reads the file again, although it is the same one
            editor->designer.Clear();
        }
        edited_.Clear();
        tree_.Show(std::move(result->group), reload);
        if (reload) { // what is open stays open, and nothing else is opened
            selecting_ = true;
            tree_.Select(project, selected);
            selecting_ = false;
            followedNode_ = tree_.SelectedFile();
        }
        open_ = std::move(request);
        open_.reload = false;
        if (!reload && RestoreWorkingFiles()) { // so nothing is opened just because the tree selects something
            restored      = true;
            followedNode_ = tree_.SelectedFile();
        }
    }
    OpenBreakpoints(true);
    SearchContents(); // the filter applies to what is new as well

    std::vector<std::filesystem::path> folders;
    for (const std::filesystem::path& file : open_.files) {
        std::filesystem::path folder = file.parent_path();
        if (std::ranges::none_of(folders, [&folder](const std::filesystem::path& present) {
                return EqualNoCase(present.native(), folder.native());
            })) {
            folders.push_back(std::move(folder));
        }
    }
    explorer_.SetProjectFolders(std::move(folders));
    RefreshChanges(another && !reload);

    UpdateSummary();
    SetStatus(known > 0 ? summary_ + std::format(L" ({} already in the group)", known) : summary_);
    UpdateState();
    if (another) {
        const std::filesystem::path group = OpenGroup();
        if (!reload) { // otherwise the way back and forward stays
            history_.Open(group);
        }
        if (!place && !reload && !group.empty() && !view_.filesystem) {
            place = history_.Last(group);
            if (const Document* shown = documents_.Active(); restored && place && (!shown || !SamePath(shown->path, place->file))) {
                place.reset();
            }
        }
        if (std::error_code error; focus) {
            GoTo(*place);
        } else if (place && std::filesystem::exists(place->file, error)) { // without a word if it is gone
            GoTo(*place, false, false);
        } else if (const Document* shown = documents_.Active(); restored && shown) {
            loose_ = SelectNode(Document(*shown)) ? std::filesystem::path() : shown->path;
            ShowSelection();
        }
        UpdateHistoryCommands();
    } else if (place) {
        GoTo(*place);
    }
}

/// The status text about the group.
void MainWindow::UpdateSummary()
{
    summary_.clear();
    if (const ProjectGroup& group = tree_.Content(); group.kind != ProjectGroup::Kind::Single) {
        summary_ = std::format(L"{} project{}", group.projects.size(), group.projects.size() == 1 ? L"" : L"s");
        if (const size_t failed = FailedProjects(group); failed > 0) {
            summary_ += std::format(L", {} could not be read", failed);
        }
    }
}

/// Keeps what was shown before.
void MainWindow::CancelLoading()
{
    if (loader_.Running()) {
        loader_.Cancel();
        LockFiles(false);
        HideProgress();
        PostMessageW(hwnd_, kHandOverMessage, 0, 0);
    }
}

// --- Started again with the same files ---

namespace {

/// Where the command line wants to go; nothing if it only names what to open.
std::optional<Place> PlaceOf(const CommandLine& line)
{
    if (line.file.empty() && line.project.empty()) {
        return std::nullopt;
    }
    Place place;
    place.project = line.project;
    place.file    = line.file;
    if (line.line) {
        place.position = TextPosition{*line.line - 1, line.column.value_or(1) - 1, 0};
    }
    return place;
}

} // namespace

void MainWindow::Open(const CommandLine& line)
{
    const std::optional<Place> place = PlaceOf(line);
    if (!line.files.empty()) {
        Open(line.files, place);
    } else if (place) {
        GoTo(*place);
    }
}

bool MainWindow::HandOver(const CommandLine& line)
{
    if (line.Empty()) {
        return false;
    }
    std::wstring text;
    for (const std::wstring& argument : line.Arguments()) {
        text.append(argument).push_back(L'\0');
    }
    COPYDATASTRUCT data{kHandOverData, static_cast<DWORD>(text.size() * sizeof(wchar_t)), text.data()};

    std::vector<HWND> windows; // the last one used comes first
    for (HWND window = nullptr; (window = FindWindowExW(nullptr, window, kClassName, nullptr)) != nullptr;) {
        windows.push_back(window);
    }
    return std::ranges::any_of(windows, [&data](HWND window) {
        DWORD process = 0;
        GetWindowThreadProcessId(window, &process);
        AllowSetForegroundWindow(process); // this process may do that, as the user has just started it
        DWORD_PTR taken = FALSE;
        return SendMessageTimeoutW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data), SMTO_ABORTIFHUNG,
                                   kHandOverTimeout, &taken) &&
               taken == TRUE;
    });
}

/// Returns whether this window has open what the other process was started with. It does not wait for more.
bool MainWindow::OnHandedOver(const COPYDATASTRUCT& data)
{
    if (data.dwData != kHandOverData || !data.lpData || data.cbData % sizeof(wchar_t) != 0) {
        return false;
    }
    const std::wstring_view text(static_cast<const wchar_t*>(data.lpData), data.cbData / sizeof(wchar_t));
    std::vector<std::wstring> arguments;
    for (size_t start = 0; start < text.size();) {
        const size_t end = std::min(text.find(L'\0', start), text.size());
        arguments.emplace_back(text.substr(start, end - start));
        start = end + 1;
    }
    CommandLine line = CommandLine::Parse(arguments);
    if (!line.error.empty() || !HasOpen(line)) {
        return false;
    }
    handedOver_ = std::move(line);
    PostMessageW(hwnd_, kHandOverMessage, 0, 0);
    return true;
}

/// Whether the group and the projects are open here, or are just being read. A file alone has to belong to
/// one of the projects.
bool MainWindow::HasOpen(const CommandLine& line) const
{
    const bool replacing = loader_.Running() && !loader_.Request().add && !loader_.Request().reload;
    std::vector<std::filesystem::path> open = replacing ? loader_.Request().files : open_.files;
    if (!replacing) {
        for (const Project& project : tree_.Content().projects) {
            open.push_back(project.path);
        }
    }
    const auto contains = [](const std::vector<std::filesystem::path>& files, const std::filesystem::path& file) {
        return std::ranges::any_of(files, [&file](const auto& present) { return SamePath(present, file); });
    };
    if (line.files.empty()) {
        return contains(open, line.file) || (!replacing && contains(ProjectFiles(), line.file));
    }
    return std::ranges::all_of(line.files, [&](const auto& file) { return contains(open, file); });
}

/// Comes to the front and goes to the place, but not while a file is read or a dialog is open; then this is
/// called again afterwards.
void MainWindow::GoToHandedOver()
{
    if (!handedOver_) {
        return;
    }
    if (IsIconic(hwnd_)) {
        ShowWindow(hwnd_, SW_RESTORE);
    }
    if (loader_.Running() || !IsWindowEnabled(hwnd_)) {
        SetForegroundWindow(GetLastActivePopup(hwnd_));
        return;
    }
    settingsPage_.Close(); // it covers the file
    SetForegroundWindow(hwnd_);
    const CommandLine line = *std::exchange(handedOver_, std::nullopt);
    const std::optional<Place> place = PlaceOf(line);
    if (!place || !HasOpen(line)) { // something else was opened in the meantime
        return;
    }
    RecordPlace(); // where the user comes from
    if (!GoTo(*place) && place->file.empty()) {
        SetStatus(L"The group does not show " + place->project.wstring());
    }
}

void MainWindow::ShowProgress()
{
    if (!loader_.Running()) {
        const size_t done  = generator_.Progress().done;
        const size_t total = generator_.Progress().total;
        const std::filesystem::path& file = generated_.only.empty() ? generated_.solution : generated_.only;
        SetStatus(std::format(L"Generating for Visual Studio: {} (Esc cancels)", file.filename().wstring()));
        SendMessageW(progress_, PBM_SETRANGE32, 0, static_cast<LPARAM>(std::max<size_t>(total, 1)));
        SendMessageW(progress_, PBM_SETPOS, done, 0);
        ShowWindow(progress_, SW_SHOWNA);
        return;
    }
    const size_t done  = loader_.Progress().done;
    const size_t total = loader_.Progress().total;
    std::wstring text  = L"Loading ";
    if (const auto& files = loader_.Request().files; files.size() == 1) {
        text += files.front().filename().wstring();
    } else {
        text += std::format(L"{} files", files.size());
    }
    if (total > 0) {
        text += std::format(L": {} of {} projects", done, total);
    }
    SetStatus(text + L" (Esc cancels)");
    SendMessageW(progress_, PBM_SETRANGE32, 0, static_cast<LPARAM>(std::max<size_t>(total, 1)));
    SendMessageW(progress_, PBM_SETPOS, done, 0);
    ShowWindow(progress_, SW_SHOWNA);
}

void MainWindow::HideProgress()
{
    if (loader_.Running() || generator_.Running()) { // the other one goes on
        return;
    }
    KillTimer(hwnd_, kProgressTimer);
    ShowWindow(progress_, SW_HIDE);
    SetStatus(summary_);
}

void MainWindow::SetStatus(const std::wstring& text)
{
    SetStatusPart(kTextPart, text);
}

/// Without flicker while the caret moves: only what is new gets drawn.
void MainWindow::SetStatusPart(int part, const std::wstring& text)
{
    const auto index = static_cast<WPARAM>(part);
    std::wstring old(LOWORD(SendMessageW(status_, SB_GETTEXTLENGTHW, index, 0)), L'\0');
    SendMessageW(status_, SB_GETTEXTW, index, reinterpret_cast<LPARAM>(old.data()));
    if (text != old) {
        SendMessageW(status_, SB_SETTEXTW, index, reinterpret_cast<LPARAM>(text.c_str()));
    }
}

/// What the status bar says about the file, its selection and the zoom.
void MainWindow::ShowFileStatus()
{
    const bool designing = Designing();
    const std::wstring selection = designing ? editor_->designer.SelectionText() : editor_->file.SelectionText();
    SIZE size{};
    HDC dc = GetDC(status_);
    const HGDIOBJ previous = SelectObject(dc, font_);
    GetTextExtentPoint32W(dc, selection.c_str(), static_cast<int>(selection.size()), &size);
    SelectObject(dc, previous);
    ReleaseDC(status_, dc);
    const int width = std::max(Scale(kSelectionWidth), static_cast<int>(size.cx) + Scale(12));
    if (width != selectionWidth_) {
        selectionWidth_ = width;
        LayoutStatus();
    }
    SetStatusPart(kSelectionPart, selection);
    SetStatusPart(kDescriptionPart, designing ? editor_->designer.Description() : editor_->file.Description());
    const bool zoom = designing ? editor_->designer.HasForm() : editor_->file.HasText();
    SetStatusPart(kZoomPart, zoom ? std::format(L"Zoom {}%", designing ? editor_->designer.Zoom() : editor_->file.ZoomPercent()) : L"");
    UpdateOutlineCaret();
    SetTimer(hwnd_, kPlaceTimer, kPlaceDelay, nullptr); // everything that leads to another place comes through here
}

/// On the zoom, a click opens a menu and a double click goes back to 100 %, as in ClipWatch.
/// One on the encoding opens the menu for that.
void MainWindow::OnStatusClick(const NMMOUSE& mouse)
{
    if (mouse.dwItemSpec == kDescriptionPart && mouse.hdr.code == NM_CLICK) {
        if (const std::optional<POINT> corner = EncodingCorner(mouse.pt.x)) {
            ShowEncodingMenu(*corner);
        }
        return;
    }
    if (mouse.dwItemSpec != kZoomPart || !(Designing() ? editor_->designer.HasForm() : editor_->file.HasText())) {
        return;
    }
    if (mouse.hdr.code == NM_DBLCLK) {
        KillTimer(hwnd_, kZoomMenuTimer);
        if (Designing()) {
            editor_->designer.SetZoom(100);
        } else {
            editor_->file.SetZoom(0);
        }
        zoomReset_ = true;
    } else if (!std::exchange(zoomReset_, false)) {
        SetTimer(hwnd_, kZoomMenuTimer, GetDoubleClickTime(), nullptr);
    }
}

void MainWindow::CloseFile()
{
    CancelLoading();
    RecordPlace();
    SaveWorkingFiles(true);
    contentSearch_.Cancel();
    std::ranges::for_each(editors_, [this](const Editor* editor) { KeepBreakpoints(*editor); }); // while the projects are there
    loose_.clear();
    documents_.Clear();
    followedNode_.clear();
    edited_.Clear();
    tree_.Clear();
    ShowFilterStatus();
    open_ = {};
    RefreshChanges(true);
    summary_.clear();
    SetStatus(summary_);
    UpdateState();
    history_.Open({});
    UpdateHistoryCommands();
}

/// In place of a message.
void MainWindow::ShowUsualStatus()
{
    SetStatus(loose_.empty() ? summary_ : loose_.wstring() + L" (not in the tree)");
}

/// Title, enabled commands and properties after a file was opened or closed.
void MainWindow::UpdateState()
{
    OpenBreakpoints(false);
    UpdateSymbolProjects();
    ShowSelection();
    UpdateTitle();
}

/// The title, and the commands that depend on what is open and changed.
void MainWindow::UpdateTitle()
{
    const bool open = !open_.files.empty();
    const std::wstring name =
        open_.temporary ? tree_.Content().name : open ? open_.files.front().filename().wstring() : L"";
    const bool modified = Typed() || !edited_.Modified().empty();
    const std::wstring title = (modified ? L"*" : L"") + (open ? name + L" - " + kTitle : std::wstring(kTitle));
    SetWindowTextW(hwnd_, title.c_str());
    const bool any = open || view_.filesystem;
    for (const auto& [id, enabled] : {std::pair{IDM_FILE_RELOAD, any},
                                      {IDM_FILE_SAVE, modified},
                                      {IDM_FILE_CLOSE, open},
                                      {IDM_SEARCH_UNITS, open},
                                      {IDM_FIND_SYMBOL, open},
                                      {IDM_EDIT_COPY_VALUE, any},
                                      {IDM_EDIT_COPY_JSON, any},
                                      // Of the filesystem, a whole drive takes too long.
                                      {IDM_VIEW_EXPAND_ALL, view_.pages.Visible(Page::Searches) || (open && !view_.filesystem)},
                                      {IDM_VIEW_COLLAPSE_ALL, any || view_.pages.Visible(Page::Searches)}}) {
        EnableMenuItem(GetMenu(hwnd_), static_cast<UINT>(id), MF_BYCOMMAND | (enabled ? MF_ENABLED : MF_GRAYED));
        EnableButton(id, enabled);
    }
    ShowDocuments();
}

/// The properties of the selected node, or of the selected file in the explorer, and the open files.
///
/// @param open  Whether the user has just selected it, so that its file is opened. Otherwise that happens only if
///              another one is selected than the last time.
void MainWindow::ShowSelection(bool open)
{
    CommitText(); // before another file takes its place
    if (!stale_.empty()) {
        PostMessageW(hwnd_, kLeftMessage, 0, 0); // not while the tree changes its selection
    }
    if (view_.filesystem) {
        ShowExplorerSelection(open);
    } else {
        ShowProjectSelection(open);
    }
    const bool another = ShowDocument();
    if (!loose_.empty() || looseNamed_) {
        ShowUsualStatus();
    }
    looseNamed_ = !loose_.empty();
    ShowDesigner();
    if (const Document* shown = documents_.Active(); another && shown && shown->designed && Designing()) {
        editor_->designer.Reveal(*shown->designed);
    }
    if (!view_.filesystem) {
        // The place of what the filter has found; not away from where the user types.
        const std::optional<TextPosition> position = tree_.SelectedPosition();
        if (position && (open || another) && SamePath(tree_.SelectedFile(), editor_->file.Path()) &&
            !IsChild(editor_->file.Handle(), GetFocus())) {
            RevealInFile(*position);
        }
    } else if (const std::optional<TextPosition> position = explorer_.SelectedPosition();
               position && (open || another) && !IsChild(editor_->file.Handle(), GetFocus())) {
        if (const std::vector<ExplorerItem> selection = explorer_.Selection();
            selection.size() == 1 && editor_->file.HasText() && documents_.Active() &&
            EqualNoCase(selection.front().Title(), documents_.Active()->title)) {
            RevealInFile(*position);
        }
    }
    ShowDocuments();
    ShowFileStatus();
    UpdateFindCommands();
    UpdateRunCommands();
}

void MainWindow::ShowProjectSelection(bool open)
{
    const std::optional<PropertyFile> owner = SelectedPropertyFile();
    properties_.Show(tree_.SelectedSections(), owner ? owner->path : std::filesystem::path());
    const std::wstring& path = tree_.SelectedFile();
    if (path.empty() || (!open && path == followedNode_)) {
        return;
    }
    followedNode_ = path;
    const Project* project = tree_.SelectedProject();
    OpenDocument({.path = path, .project = project ? project->path : std::filesystem::path(), .title = path, .preview = true});
}

// --- The open files ---

/// Those that are shown.
void MainWindow::ReadFilesAgain()
{
    for (Editor* editor : editors_) {
        KeepState(*editor);
        editor->file.Clear(); // so that it is read again
        editor->designer.Clear();
    }
    ShowSelection();
}

/// Without showing it yet, see ShowDocument().
void MainWindow::OpenDocument(Document document)
{
    KeepState(*editor_);
    // A new file, for example. A project only shows its changes there.
    if (edited_.Modified(document.path) && !AffectsTree(document.path)) {
        document.preview = false;
    }
    const std::filesystem::path path = document.path;
    documents_.Open(std::move(document));
    if (Document& opened = *documents_.At(documents_.ActiveIndex()); !opened.preview && !opened.floating) {
        opened.floating = opened.problem.empty() && FloatWanted(opened.path);
    }
    if (symbols::IsCppFile(path) && !symbolFiles_.contains(symbols::KeyOf(path)) && !symbols_.Get()->FindFile(path)) {
        UpdateSymbolSources();
    }
}

/// Remembers where the user is in the file that is shown.
void MainWindow::KeepState(const Editor& editor)
{
    Document* document = documents_.At(documents_.Find(editor.file.Path()));
    if (!document || !editor.file.HasText()) {
        return;
    }
    document->state = editor.file.GetState();
    document->designed = Designing(editor) ? editor.designer.SelectedPosition() : std::nullopt;
}

/// The active one in the middle or in its own window, or nothing. Returns whether another one was shown before.
bool MainWindow::ShowDocument()
{
    UpdateEditors();
    const Document* document = documents_.Active();
    if (!document) {
        mainEditor_.document.clear();
        mainEditor_.file.Clear();
        return false;
    }
    Editor& editor = EditorOf(*document);
    const bool another = &editor != editor_ || document->path.native() != editor.file.Path();
    editor_ = &editor;
    ShowDocumentIn(editor, *document);
    ShowOtherEditors();
    ShowEditorWindows();
    return another;
}

void MainWindow::ShowDocumentIn(Editor& editor, const Document& document)
{
    editor.document = document.path;
    const bool another = document.path.native() != editor.file.Path();
    if (another) {
        KeepState(editor); // if that did not happen yet
    }
    if (document.problem.empty()) {
        ShowFile(editor, document.path, document.editable);
    } else if (another) {
        editor.file.ShowProblem(document.path.native(), document.problem);
        editor.editable = false;
    }
    if (another && document.state) {
        editor.file.Restore(*document.state);
    }
}

/// With what is typed at the moment.
std::vector<std::filesystem::path> MainWindow::ChangedFiles() const
{
    std::vector<std::filesystem::path> files = edited_.Modified();
    for (const Editor* editor : editors_) {
        const std::filesystem::path shown = editor->file.Path();
        if (editor->file.Changed() && std::ranges::none_of(files, [&shown](const auto& file) { return SamePath(file, shown); })) {
            files.push_back(shown);
        }
    }
    return files;
}

/// The project or the group that is open; empty for a temporary group, as that cannot be opened again.
std::filesystem::path MainWindow::OpenGroup() const
{
    return open_.temporary || open_.files.empty() ? std::filesystem::path() : open_.files.front();
}

/// The open files of the group for the next time.
///
/// @param closing  Otherwise only if others are open than those saved last, not for each place in them.
void MainWindow::SaveWorkingFiles(bool closing)
{
    const std::filesystem::path group = OpenGroup();
    if (group.empty()) {
        return;
    }
    for (const Editor* editor : editors_) {
        KeepState(*editor);
    }
    std::vector<WorkingFiles::File> files;
    std::vector<std::wstring> saved{group.native()};
    const std::vector<Document>& all = documents_.All();
    const std::vector<size_t> order = documents_.ByUse();
    for (size_t i = 0; i < all.size(); ++i) {
        const Document& document = all[i];
        if (!document.editable || !document.problem.empty()) { // in an archive
            continue;
        }
        WorkingFiles::File file{document.path, document.project, document.preview, document.filesystem};
        file.use = static_cast<size_t>(std::ranges::find(order, i) - order.begin());
        if (document.state) {
            file.caret = static_cast<size_t>(document.state->caret);
            file.line  = static_cast<size_t>(document.state->line);
        }
        saved.push_back(std::format(L"{}|{}|{}", file.path.native(), file.preview, file.use));
        files.push_back(std::move(file));
    }
    if ((closing || saved != savedDocuments_) && WorkingFiles::Save(Settings::File().parent_path(), group, files)) {
        savedDocuments_ = std::move(saved);
    }
}

/// Opens the files that were open when the group was closed, without those that are gone, but does not show them yet.
/// Returns false if nothing is known about the group.
bool MainWindow::RestoreWorkingFiles()
{
    const std::filesystem::path group = OpenGroup();
    const auto files = group.empty() ? std::nullopt : WorkingFiles::Load(Settings::File().parent_path(), group);
    if (!files) {
        return false;
    }
    std::vector<Document> documents;
    for (const WorkingFiles::File& file : *files) {
        std::error_code error;
        if (!std::filesystem::is_regular_file(file.path, error) ||
            std::ranges::any_of(documents, [&file](const Document& other) { return SamePath(other.path, file.path); })) {
            continue;
        }
        Document document{.path = file.path, .project = file.project, .title = file.path.wstring(),
                          .filesystem = file.filesystem, .preview = file.preview};
        document.floating = !file.preview && FloatWanted(file.path);
        document.used     = files->size() - std::min(file.use, files->size());
        FileView::State state;
        state.caret = state.anchor = static_cast<sptr_t>(file.caret);
        state.line     = static_cast<sptr_t>(file.line);
        document.state = std::move(state);
        documents.push_back(std::move(document));
    }
    documents_.Restore(std::move(documents));
    return true;
}

/// Without extension; empty if the file is in none of the projects.
std::wstring MainWindow::ProjectName(const std::filesystem::path& file, const std::filesystem::path& preferred) const
{
    const std::wstring& path = file.native();
    const auto same = [&path](const std::wstring& other) { return other.size() == path.size() && EqualNoCase(other, path); };
    const Project* found = nullptr;
    for (const Project& project : tree_.Content().projects) {
        const bool contains = same(project.path.native()) || UsesOptionSet(project, file) ||
                              std::ranges::any_of(project.files, [&same](const SourceFile& source) {
                                  return same(source.path) || std::ranges::any_of(source.members, same, &SourceFile::path);
                              });
        if (contains && (!found || SamePath(project.path, preferred))) {
            found = &project;
        }
    }
    return found ? found->path.stem().wstring() : std::wstring();
}

/// The tabs and the list of the working files.
void MainWindow::ShowDocuments()
{
    const std::vector<std::filesystem::path> changed = ChangedFiles();
    const auto modified = [&changed](const std::filesystem::path& path) {
        return std::ranges::any_of(changed, [&path](const auto& file) { return SamePath(file, path); });
    };
    const auto nameOf = [](const Document& document) {
        return document.title.substr(document.title.find_last_of(L"\\/") + 1); // npos + 1 is 0
    };
    const std::vector<Document>& all = documents_.All();
    std::vector<DocumentTabs::Tab> tabs;
    tabDocuments_.clear();
    std::vector<WorkingFilesView::Entry> entries;
    for (size_t i = 0; i < all.size(); ++i) {
        const Document& document = all[i];
        const bool star = document.editable && modified(document.path);
        std::wstring name = nameOf(document);
        if (std::ranges::count_if(all, [&](const Document& other) { return EqualNoCase(nameOf(other), name); }) > 1) {
            name += L" (" + std::filesystem::path(document.title).parent_path().filename().wstring() + L")";
        }
        name += star ? L"*" : L"";
        if (Editor& editor = EditorOf(document); &editor != &mainEditor_) {
            editor.window.SetTitle(name);
        } else {
            tabs.push_back({name, document.title, document.preview});
            tabDocuments_.push_back(i);
        }
        entries.push_back({document.path, document.title, ProjectName(document.path, document.project), star, true,
                           i == documents_.ActiveIndex()});
    }
    for (const std::filesystem::path& file : changed) {
        if (documents_.Find(file) == Documents::kNone) {
            entries.push_back({file, file.wstring(), ProjectName(file, {}), true, false, false});
        }
    }
    const bool docked = !tabs.empty();
    const auto shownTab = std::ranges::find(tabDocuments_, documents_.Find(mainEditor_.document));
    documentTabs_.Set(std::move(tabs), static_cast<size_t>(shownTab - tabDocuments_.begin()));
    if (maximized_) {
        title_.SetText(MaximizedTitle());
    }
    working_.Set(std::move(entries));
    const HMENU menu = GetMenu(hwnd_);
    for (const auto& [id, enabled] : {std::pair{IDM_DOCUMENT_NEXT, all.size() > 1},
                                      {IDM_DOCUMENT_PREVIOUS, all.size() > 1},
                                      {IDM_DOCUMENT_KEEP, documents_.Active() && documents_.Active()->preview},
                                      {IDM_DOCUMENT_CLOSE, !all.empty()},
                                      {IDM_DOCUMENT_CLOSE_OTHERS, all.size() > 1},
                                      {IDM_DOCUMENT_CLOSE_ALL, !all.empty()}}) {
        EnableMenuItem(menu, static_cast<UINT>(id), MF_BYCOMMAND | (enabled ? MF_ENABLED : MF_GRAYED));
    }
    if (const bool shown = GetWindowLongPtrW(documentTabs_.Handle(), GWL_STYLE) & WS_VISIBLE; shown != docked) {
        ShowWindow(documentTabs_.Handle(), shown ? SW_HIDE : SW_SHOWNA);
        Layout();
    }
}

/// Selects the file of a document on the page that the commands are for, without opening anything because of that.
bool MainWindow::SelectNode(const Document& document)
{
    selecting_ = true;
    const bool selected = document.editable && (view_.filesystem ? explorer_.Select(document.path)
                                                                 : tree_.Select(document.project, document.path));
    selecting_ = false;
    if (selected && view_.filesystem) {
        followedItem_ = synchronized_ = document.path.native();
    } else if (selected) {
        followedNode_ = tree_.SelectedFile();
    }
    return selected;
}

/// @param use  See Documents::Activate().
void MainWindow::ActivateDocument(size_t index, bool focus, bool use)
{
    const Document* document = documents_.At(index);
    if (!document) {
        return;
    }
    const std::filesystem::path path = document->path;
    if (index != documents_.ActiveIndex()) {
        FinishEditing();
        RecordPlace(); // for the way back
        KeepState(*editor_);
        index = documents_.Find(path);
        documents_.Activate(index, use);
        loose_ = SelectNode(Document(documents_.All()[index])) ? std::filesystem::path() : path;
        if (!documents_.All()[index].editable) { // it cannot be selected again
            loose_.clear();
        }
        ShowSelection();
    } else if (use) {
        documents_.Activate(index);
    }
    if (focus) {
        FocusFile();
    }
}

/// What is not saved yet is not lost by that, as it is only saved with everything else.
void MainWindow::CloseDocument(size_t index)
{
    if (!documents_.At(index)) {
        return;
    }
    const std::filesystem::path path = documents_.All()[index].path;
    const bool focused = editor_->Contains(GetFocus());
    FinishEditing();
    RecordPlace();
    index = documents_.Find(path);
    const bool active = index == documents_.ActiveIndex();
    documents_.Close(index);
    if (active) {
        if (const size_t next = DockedDocument(); next != Documents::kNone) { // rather than in another window
            documents_.Activate(next, false);
        }
        loose_.clear();
        if (const Document* next = documents_.Active()) {
            loose_ = SelectNode(Document(*next)) || !next->editable ? std::filesystem::path() : next->path;
        }
        ShowSelection();
        if (focused) {
            SetFocus(hwnd_); // if there is no other one
            FocusFile();
        }
    } else {
        ShowDocument();
    }
    ShowDocuments();
    if (edited_.Modified(path)) {
        SetStatus(path.filename().wstring() + L" has changes that are not saved yet. It stays among the working files until then.");
    }
}

void MainWindow::CloseOtherDocuments(size_t index)
{
    ActivateDocument(index, false);
    if (documents_.Active()) {
        documents_.CloseOthers(documents_.ActiveIndex());
        ShowDocument();
        ShowDocuments();
    }
}

void MainWindow::CloseAllDocuments()
{
    if (documents_.Active()) {
        documents_.CloseOthers(documents_.ActiveIndex());
        CloseDocument(0);
    }
}

/// In the order of their use, as in Visual Studio: once goes to the one before, and further while Ctrl is held.
void MainWindow::NextDocument(bool forward)
{
    if (cycle_.empty()) {
        for (const size_t index : documents_.ByUse()) {
            cycle_.push_back(documents_.All()[index].path);
        }
        cyclePlace_ = 0;
    }
    if (cycle_.size() > 1) {
        cyclePlace_ = (cyclePlace_ + (forward ? 1 : cycle_.size() - 1)) % cycle_.size();
        ActivateDocument(documents_.Find(cycle_[cyclePlace_]), true, false);
    }
    SetTimer(hwnd_, kCycleTimer, kCycleInterval, nullptr);
}

void MainWindow::EndCycle()
{
    KillTimer(hwnd_, kCycleTimer);
    cycle_.clear();
    if (documents_.Active()) {
        documents_.Activate(documents_.ActiveIndex());
    }
}

/// It is no longer a preview, and gets its window again if it had one.
void MainWindow::KeepDocument(size_t index)
{
    Document* document = documents_.At(index);
    if (!document) {
        return;
    }
    if (std::exchange(document->preview, false) && document->problem.empty() && FloatWanted(document->path)) {
        FloatDocument(index);
    }
    ShowDocuments();
}

void MainWindow::OnTabMaximized(size_t index)
{
    if (Document* document = documents_.At(TabDocument(index))) {
        document->preview = false;
        ActivateDocument(TabDocument(index), true);
        ToggleMaximized(Zone::Files);
        ShowDocuments();
    }
}

void MainWindow::OnTabMoved(size_t from, size_t to)
{
    from = TabDocument(from);
    to   = TabDocument(to);
    if (documents_.At(from) && documents_.At(to)) {
        documents_.Move(from, to);
        ShowDocuments();
    }
}

void MainWindow::OnTabMenu(size_t index, POINT point)
{
    if (const Document* document = documents_.At(TabDocument(index))) {
        OnWorkingFileMenu(std::filesystem::path(document->path), point);
    }
}

void MainWindow::OnWorkingFile(const std::filesystem::path& path, bool focus)
{
    if (focus) {
        PostMessageW(hwnd_, kToFileMessage, 0, 0);
    }
    if (const size_t index = documents_.Find(path); index != Documents::kNone) {
        ActivateDocument(index, focus);
        return;
    }
    // It has only changes.
    FinishEditing();
    RecordPlace();
    OpenDocument({.path = path, .title = path.wstring()});
    loose_ = SelectNode(Document(*documents_.Active())) ? std::filesystem::path() : path;
    ShowSelection();
    if (focus) {
        FocusFile();
    }
}

void MainWindow::OnCloseWorkingFile(const std::filesystem::path& path)
{
    CloseDocument(documents_.Find(path));
}

/// The same menu as on a tab.
void MainWindow::OnWorkingFileMenu(const std::filesystem::path& path, POINT point)
{
    const Document* document = documents_.At(documents_.Find(path));
    const bool onDisk = !document || (document->editable && document->problem.empty());
    const std::wstring title = document ? document->title : path.wstring();
    HMENU menu = CreatePopupMenu();
    const auto add = [menu](UINT id, const wchar_t* text, bool enabled) {
        AppendMenuW(menu, MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED), id, text);
    };
    add(IDM_DOCUMENT_CLOSE, L"&Close\tCtrl+F4", document != nullptr);
    add(IDM_DOCUMENT_CLOSE_OTHERS, L"Close &Others", document && documents_.All().size() > 1);
    add(IDM_DOCUMENT_CLOSE_ALL, L"Close &All", !documents_.Empty());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    add(IDM_DOCUMENT_KEEP, L"&Keep Open\tCtrl+Alt+Home", document && document->preview);
    enum : UINT { kMaximize = 1, kFloat, kDock };
    if (document) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    if (document && document->floating) {
        add(kDock, L"&Dock\tCtrl+Double-click", true);
    } else if (document) {
        add(kMaximize, maximized_ == Zone::Files ? L"&Dock\tDouble-click" : L"Ma&ximize\tDouble-click", true);
        add(kFloat, L"&Own Window\tCtrl+Double-click", true);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    add(IDM_DOCUMENT_COPY_PATH, L"Copy Full &Path", true);
    add(IDM_DOCUMENT_SHOW_FOLDER, L"Show in File &Explorer", onDisk);
    const SvnTarget target = onDisk ? FileTarget(path) : SvnTarget();
    if (!target.files.empty()) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendSvnMenu(menu, target);
    }
    const auto command = static_cast<int>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr));
    DestroyMenu(menu);
    const size_t index = documents_.Find(path); // it may be another one by now
    switch (command) {
    case IDM_DOCUMENT_CLOSE:
        CloseDocument(index);
        break;
    case IDM_DOCUMENT_CLOSE_OTHERS:
        CloseOtherDocuments(index);
        break;
    case IDM_DOCUMENT_CLOSE_ALL:
        CloseAllDocuments();
        break;
    case IDM_DOCUMENT_KEEP:
        KeepDocument(index);
        break;
    case kMaximize:
        KeepDocument(index);
        ActivateDocument(documents_.Find(path), true);
        ToggleMaximized(Zone::Files);
        break;
    case kFloat:
        FloatDocument(index);
        break;
    case kDock:
        DockDocument(index);
        break;
    case IDM_DOCUMENT_COPY_PATH:
        CopyToClipboard(hwnd_, title);
        break;
    case IDM_DOCUMENT_SHOW_FOLDER:
        if (!ShowInFileExplorer(path)) {
            SetStatus(L"Cannot find " + path.wstring());
        }
        break;
    default:
        if (command >= IDM_SVN_ITEM_COMMIT && command <= IDM_SVN_ITEM_PROPS) {
            RunSvn(command, target);
        }
        break;
    }
}

/// In the designer as well, but there only once, since a change shows the selection of the tree again.
void MainWindow::RevealInFile(const TextPosition& position)
{
    editor_->file.Reveal(position);
    const std::wstring place = std::format(L"{}|{}|{}", editor_->file.Path(), position.line, position.column);
    if (Designing() && place != editor_->revealed) {
        ShowDesigner();
        editor_->designer.Reveal(position);
    }
    editor_->revealed = place;
}

/// Shows the file with what is not saved yet.
void MainWindow::ShowFile(Editor& editor, const std::filesystem::path& path, bool editable)
{
    KeepBreakpoints(editor);
    if (path.native() != editor.file.Path() && !AffectsTree(path)) { // for the others the tree has to be read, too
        edited_.Refresh(path);
    }
    if (const std::string* text = edited_.Text(path)) {
        const auto follow = path.native() == editor.file.Path() ? FollowSelectedBreakpoint(editor) : nullptr;
        if (editor.file.Show(path.native(), *text)) {
            KeepBreakpoints(editor); // they may be in other lines now
            if (follow) {
                follow();
            }
        }
    } else {
        editor.file.Show(path.native());
    }
    editor.file.SetEditable(editable);
    editor.editable = editable;
    ShowDebugMarks(editor);
    ShowOriginals(false);
}

// --- The designer ---

/// Whether the file is a form of the VCL.
bool MainWindow::FormShown(const Editor& editor)
{
    return editor.file.Visible() && EqualNoCase(std::filesystem::path(editor.file.Path()).extension().native(), L".dfm");
}

/// Shows the file in the designer if it is a form, otherwise only the text and the properties.
void MainWindow::ShowDesigner()
{
    ShowDesignerIn(*editor_);
    CheckMenuItem(GetMenu(hwnd_), IDM_VIEW_DESIGNER, MF_BYCOMMAND | (editor_->design ? MF_CHECKED : MF_UNCHECKED));
}

void MainWindow::ShowDesignerIn(Editor& editor)
{
    const bool form      = FormShown(editor);
    const bool designing = Designing(editor);
    const bool tabs      = GetWindowLongPtrW(editor.tabs.Handle(), GWL_STYLE) & WS_VISIBLE;
    if (designing) {
        std::string bytes;
        if (OnReadForm(editor.file.Path(), bytes)) {
            editor.designer.Show(editor.file.Path(), bytes, editor.editable);
        }
    } else if (!form) {
        editor.designer.Clear();
    }
    editor.file.SetHidden(designing);
    ShowProperties();
    ShowWindow(editor.tabs.Handle(), form ? SW_SHOWNA : SW_HIDE);
    if (form != tabs && editor.window.Handle()) {
        OnFloatLayout(editor.window);
    } else if (form != tabs) {
        Layout();
    }
}

/// Between the designer and the text of form files. What is selected in one of them is so in the other.
void MainWindow::SwitchDesigner(bool designer)
{
    const bool changed = editor_->design != designer && FormShown();
    if (changed) {
        editor_->designer.FinishEdit();
        CommitText();
    }
    editor_->design = designer;
    view_.designer  = designer; // for the next window
    editor_->tabs.SetActive(designer ? 0 : 1);
    ShowDesigner();
    if (changed && designer) {
        if (editor_->file.HasText()) {
            editor_->designer.Reveal(editor_->file.CaretPosition());
        }
    } else if (changed) {
        if (const std::optional<TextPosition> position = editor_->designer.SelectedPosition()) {
            editor_->file.Reveal(*position);
        }
    }
    ShowFileStatus();
    UpdateFindCommands();
}

void MainWindow::OnShowFormText()
{
    SwitchDesigner(false);
    SaveView();
    UncoverFiles();
    SetFocus(editor_->file.Handle());
}

bool MainWindow::OnFormEdit(const std::filesystem::path& file, const std::string& before, const std::string& after,
                            const std::vector<FormDesigner::FormFile>& others)
{
    const auto edits = [this, &others] {
        std::vector<EditedFiles::Edit> result;
        for (const FormDesigner::FormFile& other : others) {
            std::string present = edited_.Open(other.path);
            if (present != other.before) {
                throw xml::Error(other.path.filename().wstring() + L" has changed in the meantime.");
            }
            result.push_back({other.path, std::move(present), other.after});
        }
        return result;
    };
    if (!Edit(file, TextHash(before), [&after](const std::string&) { return after; }, edits)) {
        return false;
    }
    if (SamePath(file, editor_->file.Path())) {
        ShowFile(*editor_, file, editor_->editable);
        ShowDesigner();
    }
    ShowOtherEditors(); // the unit may be in one of them
    for (const FormDesigner::FormFile& other : others) {
        if (AffectsTree(other.path)) { // a project, if the form has another name
            ShowEdited(other.path);
        }
    }
    if (Document* document = documents_.At(documents_.Find(file))) {
        document->preview = false;
    }
    MarkModified();
    UpdateTitle();
    ShowFileStatus();
    return true;
}

/// The sources, headers and forms of all projects, each one once.
std::vector<std::filesystem::path> MainWindow::ProjectFiles() const
{
    const auto less = [](const std::filesystem::path& a, const std::filesystem::path& b) {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    };
    std::set<std::filesystem::path, decltype(less)> files(less);
    for (const Project& project : tree_.Content().projects) {
        for (const SourceFile& file : project.files) {
            files.emplace(file.path);
            for (const SourceFile& member : file.members) {
                files.emplace(member.path);
            }
        }
    }
    return {files.begin(), files.end()};
}

std::vector<code::FileUses> MainWindow::OnFindUses(const std::filesystem::path& form, const std::string& className,
                                                  const std::string& variable, const std::vector<std::string>& members)
{
    std::vector<std::filesystem::path> files = ProjectFiles();
    std::erase_if(files, [&form](const std::filesystem::path& file) { return SameUnit(file, form); });
    return code::FindInFiles(files,
                             [this](const std::filesystem::path& file, std::string& bytes) { return OnReadForm(file, bytes); },
                             className, variable, members);
}

FormDesigner::FormRename MainWindow::OnRenameForm(const std::filesystem::path& form, const unit::Form& from,
                                                  const unit::Form& to)
{
    FormDesigner::FormRename result;
    const auto add = [&result](const std::filesystem::path& file, std::string before, std::string after) {
        const bool present = std::ranges::any_of(
            result.files, [&file](const FormDesigner::FormFile& other) { return SamePath(other.path, file); });
        if (after != before && !present) {
            result.files.push_back({file, std::move(before), std::move(after)});
        }
    };
    const std::filesystem::path source = std::filesystem::path(form).replace_extension(L".cpp");
    std::set<std::wstring> known; // the files of the projects with the form
    for (const Project& project : tree_.Content().projects) {
        const auto item = std::ranges::find_if(project.files, [&form](const SourceFile& file) { return SameUnit(file.path, form); });
        if (item == project.files.end()) {
            continue;
        }
        const TakenNames taken = NamesIn(project);
        for (const std::wstring& name : taken.forms) {
            if (EqualNoCase(name, FromUtf8(to.name)) && !EqualNoCase(name, FromUtf8(from.name))) {
                throw xml::Error(project.path.filename().wstring() + L" already has a form of this name.");
            }
        }
        known.insert(taken.files.begin(), taken.files.end());
        std::string before = edited_.Open(project.path, project.hash);
        std::string after  = ProjectEdit::RenameForm(before, ItemsOf(*item), FromUtf8(from.name), FromUtf8(to.name));
        add(project.path, std::move(before), std::move(after));
        for (EditedFiles::Edit& edit : EditMainSource(MainSource(project), [&](const std::string& text) {
                 return unit::RenameUseForm(text, project.path.parent_path(), source, from, to);
             })) {
            add(edit.path, std::move(*edit.before), std::move(edit.after));
        }
    }
    std::vector<std::filesystem::path> files = ProjectFiles();
    std::erase_if(files, [&form](const std::filesystem::path& file) { return SameUnit(file, form); });
    result.uses = code::FindForm(
        files, [&known](const std::filesystem::path& file) { return known.contains(Lower(file.wstring())); },
        [this, &result](const std::filesystem::path& file, std::string& bytes) { // with what changes anyway
            for (const FormDesigner::FormFile& other : result.files) {
                if (SamePath(other.path, file)) {
                    bytes = other.after;
                    return true;
                }
            }
            return OnReadForm(file, bytes);
        },
        std::filesystem::path(form).replace_extension(L".h").filename().wstring(), from.className, from.name);
    return result;
}

/// Shows a file of the project at a place, with the caret in it.
void MainWindow::OnShowCode(const std::filesystem::path& file, size_t position)
{
    std::string bytes;
    if (!OnReadForm(file, bytes)) {
        return;
    }
    RecordPlace(); // where the user comes from
    Place place;
    if (const Project* project = view_.filesystem ? nullptr : tree_.SelectedProject()) {
        place.project = project->path;
    }
    place.file       = file;
    place.filesystem = view_.filesystem;
    const std::string before = bytes.substr(0, std::min(position, bytes.size()));
    const size_t line = before.rfind('\n') + 1; // npos + 1 is 0
    place.position = TextPosition{static_cast<size_t>(std::ranges::count(before, '\n')), before.size() - line, 0};
    GoTo(place);
}

/// Nothing if there is no text, or if it cannot be found again, as in an archive.
std::optional<Place> MainWindow::CurrentPlace() const
{
    if (!editor_->file.HasText() || !editor_->editable) {
        return std::nullopt;
    }
    Place place;
    const Document* document = documents_.Active();
    place.file = editor_->file.Path();
    if (document) {
        place.filesystem = document->filesystem;
        place.project    = document->filesystem ? std::filesystem::path() : document->project;
    }
    if (open_.temporary) { // that cannot be opened again, but the project
        place.group = place.project;
    } else if (!open_.files.empty()) {
        place.group = open_.files.front();
    }
    place.position = editor_->file.Caret();
    if (FormShown()) {
        place.designer = Designing();
        if (const std::optional<TextPosition> position = Designing() ? editor_->designer.SelectedPosition() : std::nullopt) {
            place.position = position;
        }
    }
    return place;
}

/// Takes the present place into the history.
void MainWindow::RecordPlace()
{
    KillTimer(hwnd_, kPlaceTimer);
    if (const std::optional<Place> place = CurrentPlace(); place && history_.Visit(*place)) {
        history_.Save();
        UpdateHistoryCommands();
    }
}

void MainWindow::GoHistory(bool back)
{
    RecordPlace(); // for the way back to here
    while (const Place* next = history_.Next(back)) {
        const Place place = *next;
        if (GoTo(place, true, false)) {
            KillTimer(hwnd_, kPlaceTimer);
            history_.Go(back, CurrentPlace().value_or(place));
            break;
        }
        history_.Skip(back);
    }
    UpdateHistoryCommands();
}

/// Of a place in another project or group, that is opened first.
void MainWindow::ShowHistoryList()
{
    RecordPlace();
    const std::optional<Place> place = ShowHistory(hwnd_, history_);
    if (!place) {
        return;
    }
    const auto open = [&place](const std::filesystem::path& path) { return SamePath(path, place->group); };
    if (place->filesystem || place->group.empty() || (!open_.temporary && std::ranges::any_of(open_.files, open)) ||
        (open_.temporary && std::ranges::any_of(tree_.Content().projects, open, &Project::path))) {
        GoTo(*place);
    } else {
        Open({place->group}, place);
    }
}

/// Of the project that the toolbar shows, or of all.
void MainWindow::SearchUnits()
{
    if (open_.files.empty()) {
        return;
    }
    FinishEditing();
    const bool wholeGroup = view_.unitsOfGroup;
    const std::optional<Place> place = ShowUnitSearch(hwnd_, tree_.Content(), StartProject(), view_.unitsOfGroup);
    if (view_.unitsOfGroup != wholeGroup) {
        SaveView();
    }
    if (place) {
        RecordPlace(); // where the user comes from
        GoTo(*place);
    }
}

void MainWindow::UpdateHistoryCommands()
{
    for (const auto& [id, enabled] : {std::pair{IDM_VIEW_BACK, history_.Next(true) != nullptr},
                                      {IDM_VIEW_FORWARD, history_.Next(false) != nullptr}}) {
        EnableMenuItem(GetMenu(hwnd_), static_cast<UINT>(id), MF_BYCOMMAND | (enabled ? MF_ENABLED : MF_GRAYED));
        EnableButton(id, enabled);
    }
}

bool MainWindow::GoTo(const Place& place, bool focus, bool keep)
{
    std::error_code error;
    if (!place.file.empty() && !edited_.Text(place.file) && !std::filesystem::is_regular_file(place.file, error)) {
        SetStatus(L"Cannot find " + place.file.wstring());
        return false;
    }
    FinishEditing();
    ShowPage(place.filesystem ? Page::Filesystem : Page::Projects, false);
    loose_.clear();
    if (place.file.empty()) {
        return place.filesystem ? explorer_.Select(place.file) : tree_.Select(place.project, place.file);
    }
    Document document{.path = place.file, .project = place.project, .title = place.file.wstring(),
                      .filesystem = place.filesystem, .preview = !keep && !FloatWanted(place.file)};
    if (!SelectNode(document)) { // it belongs to no project, or a filter hides it
        loose_ = place.file;
    } else if (const Project* project = place.filesystem ? nullptr : tree_.SelectedProject()) {
        document.project = project->path;
    }
    OpenDocument(std::move(document));
    ShowSelection();
    if (place.designer && FormShown() && *place.designer != editor_->design) {
        SwitchDesigner(*place.designer);
        SaveView();
    }
    if (place.position) {
        editor_->file.Reveal(*place.position);
        if (Designing()) {
            editor_->designer.Reveal(*place.position);
        }
    }
    ShowFileStatus();
    if (focus) {
        UncoverFiles();
        SetFocus(Designing() ? editor_->designer.ViewHandle() : editor_->file.Handle());
    }
    return true;
}

/// The header with the ancestor of a form: beside the form, among the files of the projects or where their
/// compiler finds it.
std::optional<std::filesystem::path> MainWindow::OnFindHeader(const std::filesystem::path& from,
                                                              const std::wstring& include)
{
    const std::filesystem::path relative(include);
    std::error_code error;
    if (std::filesystem::path beside = (from.parent_path() / relative).lexically_normal();
        std::filesystem::exists(beside, error)) {
        return beside;
    }
    const std::wstring name = relative.filename().wstring();
    for (const Project& project : tree_.Content().projects) {
        for (const SourceFile& file : project.files) {
            for (const SourceFile& member : file.members) {
                if (std::filesystem::path path(member.path);
                    EqualNoCase(path.filename().native(), name) && std::filesystem::exists(path, error)) {
                    return path;
                }
            }
        }
    }
    for (const Project& project : tree_.Content().projects) {
        for (const std::wstring& folder : project.includeFolders) {
            if (std::filesystem::path path = (folder / relative).lexically_normal(); std::filesystem::exists(path, error)) {
                return path;
            }
        }
    }
    return std::nullopt;
}

/// With what is not saved yet.
bool MainWindow::OnReadForm(const std::filesystem::path& file, std::string& bytes)
{
    if (const std::string* text = edited_.Text(file)) {
        bytes = *text;
        return true;
    }
    return ReadFileBytes(file, bytes).empty();
}

void MainWindow::OnFormStatus()
{
    if (Designing()) {
        ShowFileStatus();
    }
}

void MainWindow::ShowExplorerSelection(bool open)
{
    const std::vector<ExplorerItem> selection = explorer_.Selection();
    if (!loose_.empty()) {
        properties_.Show({});
        return;
    }
    if (selection.size() != 1) {
        properties_.Show(selection.empty() ? std::vector<PropertySection>()
                                           : std::vector<PropertySection>{
                                                 {L"Selection", {{L"Items", std::to_wstring(selection.size())}}}});
        return;
    }
    const ExplorerItem& item = selection.front();
    properties_.Show(item.Properties());
    if (item.folder) {
        return;
    }
    std::wstring key = item.Title();
    if (const std::optional<TextPosition> position = explorer_.SelectedPosition()) {
        key += std::format(L"|{}|{}", position->line, position->column);
    }
    if (!open && key == followedItem_) {
        return;
    }
    followedItem_ = key;
    Document document{.title = item.Title(), .filesystem = true, .editable = item.entry.empty(), .preview = true};
    document.path = item.OnDisk(kMaxUnpackedSize, document.problem);
    if (document.path.empty()) {
        document.path = document.title;
    }
    OpenDocument(std::move(document));
}

// --- The pages beside the file ---

HWND MainWindow::PageHandle(Page page) const
{
    switch (page) {
    case Page::WorkingFiles:
        return working_.Handle();
    case Page::Changes:
        return changes_.Handle();
    case Page::Filesystem:
        return explorer_.Handle();
    case Page::Chat:
        return chat_.Handle();
    case Page::Outline:
        return outlineView_.Handle();
    case Page::Searches:
        return searches_.Handle();
    case Page::Properties:
        return Designing() ? editor_->designer.PanelHandle() : properties_.ListHandle();
    default:
        return tree_.Handle();
    }
}

bool MainWindow::PageFocused(Page page) const
{
    const HWND focus = GetFocus();
    return focus == PageHandle(page) || IsChild(PageHandle(page), focus) ||
           (page == Page::Projects && IsChild(filter_.Handle(), focus)) ||
           (page == Page::Properties && properties_.HasFocus());
}

/// Puts a page on top on its side. The project tree and the explorer are also what the commands are for then.
///
/// @param reveal  Whether its side or its window is shown if the user has hidden that.
void MainWindow::ShowPage(Page page, bool reveal)
{
    // In one that may be hidden now
    const bool focused = std::ranges::any_of(view_.pages.On(view_.pages.OnRight(page)),
                                             [this](Page other) { return PageFocused(other); });
    const bool shown = view_.pages.Visible(page);
    if (reveal) {
        view_.pages.Show(page);
        Uncover(PanelOf(page));
    } else {
        view_.pages.SetActive(page);
    }
    if (page == Page::Searches) {
        searches_.SetCurrent(CurrentSearch());
    }
    UpdatePages();
    focusPage_ = page;
    if (page == Page::Projects || page == Page::Filesystem) {
        FollowPage(page == Page::Filesystem, true);
    }
    if (focused && !shown) {
        SetFocus(hwnd_); // which passes it on to the page
    }
}

/// For a command of the menu: with the focus in the field or the tree of the page.
void MainWindow::FocusPage(Page page)
{
    ShowPage(page);
    SaveView();
    if (RECT area{}; GetClientRect(PageHandle(page), &area) && IsRectEmpty(&area)) { // see RightSplitterRect()
        SetStatus(L"The window is too narrow for the right side");
        return;
    }
    if (page == Page::Filesystem) {
        explorer_.FocusFilter();
    } else if (page == Page::Projects) {
        filter_.Focus();
    } else if (page == Page::WorkingFiles) {
        working_.FocusFilter();
    } else if (page == Page::Outline) {
        outlineView_.FocusFilter();
    } else {
        SetFocus(PageHandle(page));
    }
}

/// To the other side, where it is on top then.
void MainWindow::MovePage(Page page, bool right)
{
    if ((view_.pages.OnRight(page) == right && !view_.pages.Floating(page)) || page == Page::Projects) {
        return;
    }
    const bool focused = PageFocused(page);
    view_.pages.Move(page, right);
    UpdatePages();
    if (focused) {
        SetFocus(PageHandle(page));
    }
    SaveView();
}

/// Shows and hides the pages and their tabs, and says so in the menu.
void MainWindow::UpdatePages()
{
    UpdateFloats();
    for (const bool right : {false, true}) {
        const std::vector<Page> pages = view_.pages.On(right);
        std::vector<std::wstring> captions;
        std::ranges::transform(pages, std::back_inserter(captions), [&](Page page) { return PanelCaption(PanelOf(page)); });
        TabStrip& tabs = right ? rightTabs_ : tabs_;
        tabs.SetCaptions(std::move(captions));
        tabs.SetActive(static_cast<int>(std::ranges::find(pages, view_.pages.Active(right)) - pages.begin()));
        ShowWindow(tabs.Handle(), view_.pages.SideVisible(right) ? SW_SHOWNA : SW_HIDE);
    }

    for (size_t i = 0; i < kPages; ++i) {
        const Page page    = static_cast<Page>(i);
        const bool visible = view_.pages.Visible(page);
        if (page == Page::Projects) {
            ShowWindow(filter_.Handle(), visible ? SW_SHOWNA : SW_HIDE);
            ShowWindow(tree_.Handle(), visible ? SW_SHOWNA : SW_HIDE);
        } else if (visible != shownPages_[i] || page == Page::WorkingFiles) {
            if (page == Page::WorkingFiles) {
                working_.Show(visible);
            } else if (page == Page::Changes) {
                changes_.Show(visible);
            } else if (page == Page::Chat) {
                chat_.Show(visible);
            } else if (page == Page::Outline) {
                outlineView_.Show(visible);
            } else if (page == Page::Filesystem) {
                explorer_.Show(visible);
            } else if (page == Page::Properties) {
                ShowProperties();
            } else {
                searches_.Show(visible);
            }
        }
        shownPages_[i] = visible;
    }
    UpdateOutline(); // it is not read while it is hidden
    const HMENU menu = GetMenu(hwnd_);
    for (const auto& [id, on] : {std::pair{IDM_VIEW_PROJECTS, view_.pages.Visible(Page::Projects)},
                                 {IDM_VIEW_WORKING_FILES, view_.pages.Visible(Page::WorkingFiles)},
                                 {IDM_VIEW_CHANGES, view_.pages.Visible(Page::Changes)},
                                 {IDM_VIEW_FILESYSTEM, view_.pages.Visible(Page::Filesystem)},
                                 {IDM_VIEW_SEARCHES, view_.pages.Visible(Page::Searches)},
                                 {IDM_VIEW_LEFT, view_.pages.LeftVisible()},
                                 {IDM_VIEW_RIGHT, view_.pages.RightVisible()},
                                 {IDM_RIGHT_WORKING_FILES, view_.pages.OnRight(Page::WorkingFiles)},
                                 {IDM_VIEW_CHAT, view_.pages.Visible(Page::Chat)},
                                 {IDM_RIGHT_CHAT, view_.pages.OnRight(Page::Chat)},
                                 {IDM_VIEW_OUTLINE, view_.pages.Visible(Page::Outline)},
                                 {IDM_RIGHT_OUTLINE, view_.pages.OnRight(Page::Outline)},
                                 {IDM_RIGHT_CHANGES, view_.pages.OnRight(Page::Changes)},
                                 {IDM_RIGHT_FILESYSTEM, view_.pages.OnRight(Page::Filesystem)},
                                 {IDM_RIGHT_SEARCHES, view_.pages.OnRight(Page::Searches)},
                                 {IDM_VIEW_PROPERTIES, view_.pages.Visible(Page::Properties)},
                                 {IDM_RIGHT_PROPERTIES, view_.pages.OnRight(Page::Properties)}}) {
        CheckMenuItem(menu, static_cast<UINT>(id), MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED));
    }
    for (const auto& [id, on] : {std::pair{IDM_VIEW_PROPERTIES, view_.pages.Visible(Page::Properties)},
                                 {IDM_VIEW_LEFT, view_.pages.LeftVisible()},
                                 {IDM_VIEW_RIGHT, view_.pages.RightVisible()}}) {
        CheckButton(id, on);
    }
    Layout();
    ShowFloats();
    // The commands are for what can be seen, if possible.
    if (!SourceVisible() && view_.pages.Visible(view_.filesystem ? Page::Projects : Page::Filesystem)) {
        FollowPage(!view_.filesystem, true);
    } else {
        UpdateTitle();
    }
}

/// Lets the commands and the properties be for the explorer or for the project tree. The open file stays.
///
/// @param select  Whether the explorer also selects that file, unless it has done so already. Not if the user has just
///                clicked something else there.
void MainWindow::FollowPage(bool filesystem, bool select)
{
    if (view_.filesystem == filesystem) {
        return;
    }
    view_.filesystem = filesystem;
    loose_.clear();
    if (filesystem) {
        if (const Document* document = documents_.Active();
            select && document && document->editable &&
            document->path.native() != synchronized_ && explorer_.Select(document->path)) {
            synchronized_ = document->path.native();
        }
        // What is selected there was opened then, or closed since.
        if (const std::vector<ExplorerItem> selection = explorer_.Selection(); selection.size() == 1) {
            followedItem_ = selection.front().Title();
            if (const std::optional<TextPosition> position = explorer_.SelectedPosition()) {
                followedItem_ += std::format(L"|{}|{}", position->line, position->column);
            }
        }
    } else {
        followedNode_ = tree_.SelectedFile();
    }
    if (view_.pages.Visible(Page::Searches)) {
        searches_.SetCurrent(CurrentSearch());
    }
    UpdateState();
}

/// Whether the commands to expand and to collapse are for the saved searches.
bool MainWindow::SearchesMeant() const
{
    return view_.pages.Visible(Page::Searches) && (!SourceVisible() || IsChild(searches_.Handle(), GetFocus()));
}

/// What the tabs below the pages tell.
void MainWindow::OnPageTabs(bool right, int code)
{
    const TabStrip& tabs = right ? rightTabs_ : tabs_;
    const std::vector<Page> pages = view_.pages.On(right);
    const auto index = static_cast<size_t>(code == TabStrip::kChanged ? tabs.Active() : tabs.Pressed());
    if (index >= pages.size()) {
        return;
    }
    const Page page = pages[index];
    const DWORD position = GetMessagePos();
    POINT point{GET_X_LPARAM(position), GET_Y_LPARAM(position)};
    if (code == TabStrip::kChanged) {
        FinishEditing();
        ShowPage(page);
        SaveView();
    } else if (code == TabStrip::kDropped) {
        RECT client{};
        GetClientRect(hwnd_, &client);
        ScreenToClient(hwnd_, &point);
        if (!maximized_ && PtInRect(&client, point)) {
            MovePage(page, point.x > client.right / 2);
        }
    } else if (code == TabStrip::kMaximize) {
        ToggleMaximized(right ? Zone::Right : Zone::Left);
    } else if (code == TabStrip::kFloat) {
        FloatPanel(PanelOf(page));
    } else if (code == TabStrip::kMenu) {
        ShowTabMenu(PanelOf(page), point);
    }
    settingsPage_.Refresh();
}

/// The context menu of a tab, also of those below the file.
void MainWindow::ShowTabMenu(Panel panel, POINT point)
{
    enum : UINT { kMaximize = 1, kFloat, kMove, kHide };
    const Zone zone = ZoneOf(panel);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kMaximize, maximized_ ? L"&Dock\tDouble-click" : L"Ma&ximize\tDouble-click");
    AppendMenuW(menu, MF_STRING, kFloat, L"&Own Window\tCtrl+Double-click");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    if (zone != Zone::Bottom) {
        AppendMenuW(menu, MF_STRING | (panel == Panel::Projects ? MF_GRAYED : MF_ENABLED), kMove,
                    zone == Zone::Right ? L"Move to the &Left" : L"Move to the &Right");
    }
    AppendMenuW(menu, MF_STRING, kHide,
                zone == Zone::Left     ? L"&Hide the Left Side\tCtrl+B"
                : zone == Zone::Bottom ? L"&Hide the Bottom\tCtrl+J"
                                       : L"&Hide the Right Side\tCtrl+Alt+B");
    const auto command = static_cast<UINT>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr));
    DestroyMenu(menu);
    if (command == kMaximize || command == kFloat) { // for the tab that was clicked, which may be behind
        if (IsPage(panel)) {
            ShowPage(static_cast<Page>(panel));
        } else {
            bottomTop_ = panel;
            ShowBottom();
        }
    }
    if (command == kMaximize) {
        ToggleMaximized(zone);
    } else if (command == kFloat) {
        FloatPanel(panel);
    } else if (command == kMove) {
        MovePage(static_cast<Page>(panel), zone != Zone::Right);
    } else if (command == kHide) {
        ToggleZone(zone);
    }
}

/// Their fields and trees tell when they get the focus, in the middle of that change.
void MainWindow::OnFilterFocus()
{
    PostMessageW(hwnd_, kFocusMessage, 0, 0);
}

void MainWindow::OnExplorerSelection(bool focus)
{
    if (!view_.pages.Visible(Page::Filesystem) && !view_.filesystem) {
        return;
    }
    FollowPage(true);
    loose_.clear();
    ShowSelection(true);
    if (focus) {
        if (const std::vector<ExplorerItem> selection = explorer_.Selection(); selection.size() == 1 && !selection.front().folder) {
            KeepDocument(documents_.ActiveIndex());
        }
        FocusFile();
        PostMessageW(hwnd_, kToFileMessage, 0, 0);
    }
}

void MainWindow::OnOpenProjects(std::vector<std::filesystem::path> files, bool add)
{
    if (add) {
        Add(std::move(files));
    } else {
        Open(std::move(files));
    }
}

/// Of the page below the saved searches, if these are shown; nothing if it shows everything.
std::optional<SearchParameters> MainWindow::CurrentSearch() const
{
    if (view_.filesystem) {
        return explorer_.Search();
    }
    SearchParameters search;
    search.filesystem = false;
    search.names      = filter_.Text();
    search.contents   = filter_.Contents();
    search.references = filter_.References();
    return search.Empty() ? std::nullopt : std::optional(search);
}

/// It is saved automatically once it stays for a while, not while the user still types.
void MainWindow::OnExplorerSearch()
{
    keptSearch_ = CurrentSearch();
    if (keptSearch_) {
        SetTimer(hwnd_, kSearchTimer, kSearchDelay, nullptr);
    } else {
        KillTimer(hwnd_, kSearchTimer);
    }
}

void MainWindow::KeepSearch()
{
    if (!keptSearch_ || searches_.AddRecent(*keptSearch_)) { // otherwise the timer tries it again
        KillTimer(hwnd_, kSearchTimer);
        keptSearch_.reset();
    }
}

void MainWindow::OnRunSearch(const SearchParameters& search)
{
    ShowPage(search.filesystem ? Page::Filesystem : Page::Projects);
    SaveView();
    if (search.filesystem) {
        explorer_.SetSearch(search);
        SetFocus(explorer_.Handle());
    } else {
        filter_.Set(search.names, search.contents, search.references);
        SetFocus(tree_.Handle());
    }
}

void MainWindow::OnSaveSearch()
{
    if (CurrentSearch()) {
        ShowPage(Page::Searches);
        SaveView();
        searches_.SaveCurrent();
    }
}

void MainWindow::OnFilterChanged()
{
    if (view_.searchContents != filter_.Contents() || view_.searchRequires != filter_.References()) {
        view_.searchContents = filter_.Contents();
        view_.searchRequires = filter_.References();
        SaveView();
    }
    FilterProjects({});
    SearchContents();
    OnExplorerSearch(); // likewise
}

/// By name, and by the content of the files as far as it is known.
void MainWindow::FilterProjects(ContentHits contents)
{
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    const bool hidden  = tree_.SelectedKind() == ProjectTree::Kind::None;
    const bool another = tree_.SetFilter({NamePattern(filter_.Text()), filter_.References(), std::move(contents)});
    // One that is back again may no longer be shown, or only as a file that is not in the tree.
    const bool back = hidden && tree_.SelectedKind() != ProjectTree::Kind::None;
    if (another || (back && (loose_.empty() || SamePath(tree_.SelectedFile(), loose_)))) {
        loose_.clear();
        ShowSelection();
    }
    SetCursor(previous);
}

/// In the background; until then the tree shows what matches by name.
void MainWindow::SearchContents()
{
    contentSearch_.Cancel();
    const std::wstring text = filter_.Text();
    // Wildcards are for names.
    if (tree_.Filtered() && filter_.Contents() && !NamePattern(text).HasWildcards()) {
        contentSearch_.Start(tree_.TextFiles(), text, hwnd_, kSearchedMessage);
    }
    ShowFilterStatus();
}

void MainWindow::OnContentsSearched(WPARAM run)
{
    if (ContentHits hits; contentSearch_.Take(run, hits)) {
        FilterProjects(std::move(hits));
        ShowFilterStatus();
    }
}

void MainWindow::ShowFilterStatus()
{
    const int height = filter_.Height();
    std::wstring status;
    if (tree_.Filtered() && !open_.files.empty()) {
        const size_t matches = tree_.Matches();
        const bool searching = contentSearch_.Running();
        status = tree_.Limited() ? std::format(L"The first {} matches", matches)
                 : matches > 0   ? std::format(L"{} match{}", matches, matches == 1 ? L"" : L"es")
                                 : L"No results";
        if (searching) {
            status = (matches > 0 ? status + L", searching" : L"Searching") + L" in files...";
        }
        filter_.SetStatus(status, matches == 0 && !searching);
    } else {
        filter_.SetStatus({}, false);
    }
    if (filter_.Height() != height) {
        Layout();
    }
}

void MainWindow::OnLeaveFilter()
{
    SetFocus(tree_.Handle());
    tree_.SelectFirstMatch();
}

void MainWindow::UpdateFindCommands()
{
    const bool text = editor_->file.HasText();
    for (const int id : {IDM_EDIT_FIND, IDM_EDIT_FIND_NEXT, IDM_EDIT_FIND_PREVIOUS}) {
        EnableMenuItem(GetMenu(hwnd_), static_cast<UINT>(id), MF_BYCOMMAND | (text || OutputVisible() ? MF_ENABLED : MF_GRAYED));
    }
    EnableButton(IDM_EDIT_FIND, text);
    CheckButton(IDM_EDIT_FIND, text && !Designing() && editor_->file.FindVisible());
}

void MainWindow::ShowMiniMap(bool show)
{
    view_.miniMap = show;
    for (Editor* editor : editors_) {
        editor->file.SetMiniMap(show);
    }
    CheckMenuItem(GetMenu(hwnd_), IDM_VIEW_MINIMAP, MF_BYCOMMAND | (show ? MF_CHECKED : MF_UNCHECKED));
}

/// On their page, those of the node or, in the designer, those of the components.
void MainWindow::ShowProperties()
{
    const bool visible = view_.pages.Visible(Page::Properties);
    properties_.SetVisible(visible && !Designing());
    for (Editor* editor : editors_) {
        editor->designer.SetVisible(Designing(*editor), visible && editor == editor_ && Designing());
    }
}

/// Hides them with their side or their window, or on the left behind the projects. The focus stays in the file.
void MainWindow::ToggleProperties()
{
    FinishEditing();
    if (!view_.pages.Visible(Page::Properties)) {
        ShowPage(Page::Properties);
        if (RECT area{}; GetClientRect(PageHandle(Page::Properties), &area) && IsRectEmpty(&area)) {
            SetStatus(L"The window is too narrow for the right side");
        }
    } else if (view_.pages.Floating(Page::Properties)) {
        view_.pages.CloseFloat(Page::Properties);
        UpdatePages();
    } else if (view_.pages.OnRight(Page::Properties)) {
        ShowSide(true, false);
    } else if (view_.pages.Floating(Page::Projects)) {
        ShowSide(false, false);
    } else {
        ShowPage(Page::Projects);
    }
    SaveView();
}

// --- Changing the projects and the group ---

/// Changes the text of a project or of the group and shows the result. The change gets the current
/// text and may throw xml::Error. Returns false if nothing has changed. Changes to other files that
/// belong to it are undone together with it.
///
/// @param hash  Of the text that the tree shows; nothing for a file that it does not show, which may be missing.
bool MainWindow::Edit(const std::filesystem::path& file, std::optional<size_t> hash,
                      const std::function<std::string(const std::string&)>& change,
                      const std::function<std::vector<EditedFiles::Edit>()>& others)
{
    std::wstring problem;
    if (loader_.Running() && !loader_.Request().add) {
        problem = L"Wait until the file is loaded, or cancel that with Escape.";
    } else {
        try {
            std::optional<std::string> before;
            std::error_code error;
            if (hash) {
                before = edited_.Open(file, *hash);
            } else {
                edited_.Refresh(file);
                if (edited_.Modified(file) || std::filesystem::exists(file, error)) {
                    before = edited_.Open(file);
                }
            }
            std::string after = change(before.value_or(std::string()));
            if (after == before) {
                return false;
            }
            // The project last, so that all it names is there when it gets saved.
            std::vector<EditedFiles::Edit> edits = others ? others() : std::vector<EditedFiles::Edit>();
            edits.push_back({file, std::move(before), std::move(after)});
            edited_.Change(std::move(edits));
            return true;
        } catch (const xml::Error& error) {
            problem = error.Message();
        }
    }
    const std::wstring message = L"Cannot change " + file.wstring() + L"\n\n" + problem;
    MessageBoxW(hwnd_, message.c_str(), kTitle, MB_OK | MB_ICONERROR);
    return false;
}

/// Reads the project or the group again from its changed text. For a group, projects that are loaded
/// already can be passed on. With an option set it is the projects that use it. While a text has errors,
/// the tree stays as it was.
void MainWindow::ShowEdited(const std::filesystem::path& file, std::deque<Project> loaded)
{
    if (IsActiveProjectFile(file)) {
        ShowActiveProject();
        return;
    }
    const std::string* text = edited_.Text(file);
    if (!text) {
        return;
    }
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    const auto read = [this](const std::filesystem::path& path) {
        std::string bytes;
        const std::string* text = edited_.Text(path);
        if (!text && ReadFileBytes(path, bytes).empty()) {
            text = &bytes;
        }
        return text ? LoadProject(path, *text, [this](const std::filesystem::path& file) { return edited_.Text(file); })
                    : LoadProjectOrError(path);
    };
    std::wstring problem;
    try {
        const ProjectGroup& content = tree_.Content();
        if (content.kind == ProjectGroup::Kind::File && SamePath(content.path, file)) {
            const std::vector<std::filesystem::path> paths = ProjectPaths(file, *text);
            std::deque<Project> missing; // read before the tree is taken apart, as that can fail
            const auto among = [](const std::deque<Project>& projects, const std::filesystem::path& path) {
                return std::ranges::any_of(projects,
                                           [&path](const Project& project) { return SamePath(project.path, path); });
            };
            for (const std::filesystem::path& path : paths) {
                if (!among(content.projects, path) && !among(missing, path) &&
                    (edited_.Text(path) || !among(loaded, path))) {
                    try {
                        missing.push_back(read(path));
                    } catch (const xml::Error&) {
                        missing.push_back(LoadProjectOrError(path));
                    }
                }
            }
            tree_.Update([&](ProjectGroup& group) {
                const std::filesystem::path active =
                    group.active < group.projects.size() ? group.projects[group.active].path : std::filesystem::path();
                std::deque<Project> projects;
                for (const std::filesystem::path& path : paths) {
                    for (std::deque<Project>* source : {&missing, &group.projects, &loaded}) {
                        const auto it = std::ranges::find_if(
                            *source, [&path](const Project& project) { return SamePath(project.path, path); });
                        if (it != source->end()) {
                            projects.push_back(std::move(*it));
                            source->erase(it);
                            break;
                        }
                    }
                }
                group.projects = std::move(projects);
                const auto it = std::ranges::find_if(
                    group.projects, [&active](const Project& project) { return SamePath(project.path, active); });
                group.active = group.projects.empty()      ? ProjectGroup::kNoActive
                               : it == group.projects.end() ? 0
                                                            : static_cast<size_t>(it - group.projects.begin());
                group.hash     = TextHash(*text);
                group.modified = edited_.Modified(file);
                DescribeGroup(group);
            });
        } else {
            xml::Parse(*text); // an option set would not throw, but have an error
            std::vector<std::pair<size_t, Project>> projects;
            for (size_t i = 0; i < content.projects.size(); ++i) {
                const Project& present = content.projects[i];
                if (SamePath(present.path, file) || UsesOptionSet(present, file)) {
                    projects.emplace_back(i, read(present.path));
                }
            }
            tree_.Update([&projects](ProjectGroup& group) {
                for (auto& [index, project] : projects) {
                    group.projects[index] = std::move(project);
                }
            });
        }
    } catch (const xml::Error& error) { // it was typed
        problem = file.filename().wstring() + L" has errors, the tree shows it as it was before: " + error.Message();
    }
    MarkModified();
    SetCursor(previous);
    UpdateSummary();
    if (tree_.Filtered()) {
        SearchContents();
    }
    UpdateState();
    SetStatus(problem.empty() ? summary_ : problem);
}

/// Whether it is the file in which C++Builder keeps the active project of the open group.
bool MainWindow::IsActiveProjectFile(const std::filesystem::path& file) const
{
    const ProjectGroup& content = tree_.Content();
    return content.kind == ProjectGroup::Kind::File && !content.path.empty() &&
           SamePath(ActiveProjectFile(content.path), file);
}

/// Reads that file again, which may not be there any more after an undo.
void MainWindow::ShowActiveProject()
{
    const std::filesystem::path file = ActiveProjectFile(tree_.Content().path);
    std::string bytes;
    if (const std::string* text = edited_.Text(file)) {
        bytes = *text;
    } else if (!ReadFileBytes(file, bytes).empty()) {
        bytes.clear();
    }
    tree_.Update([&bytes](ProjectGroup& group) {
        group.active = FindActiveProject(group, bytes);
        DescribeGroup(group);
    });
    MarkModified();
    UpdateState();
}

/// What an editor tells.
void MainWindow::OnFileCommand(int code, Editor& editor)
{
    switch (code) {
    case FileView::kStatusChanged:
        if (&editor == editor_) {
            ShowFileStatus();
        }
        break;
    case FileView::kStepDone:
        CommitText();
        break;
    case FileView::kEdited:
        if (&editor != editor_) { // another one was activated without the focus
            followedFocus_ = nullptr;
        }
        if (Document* document = documents_.At(documents_.Find(editor.file.Path())); document && document->preview) {
            document->preview = false;
            marked_.clear(); // so that the tab shows it
        }
        if (marked_ != editor.file.Path()) {
            marked_ = editor.file.Path();
            PostMessageW(hwnd_, kTextMessage, 0, 0); // Scintilla is in the middle of the change
        }
        if (AffectsTree(editor.file.Path())) {
            SetTimer(hwnd_, kTreeTimer, kTreeDelay, nullptr);
        }
        break;
    case FileView::kReadOnly:
        SetStatus(editor.file.ReadOnlyReason());
        break;
    case FileView::kFollow:
        if (&editor == editor_) {
            GoToSymbol(true);
        }
        break;
    case FileView::kSymbolChosen:
        if (&editor != editor_) {
            break;
        }
        RecordPlace(); // for the way back
        RevealInFile(editor.file.ChosenSymbol());
        break;
    case FileView::kSettled:
        KeepBreakpoints(editor);
        ListBreakpoints();
        break;
    case FileView::kSymbolsRead:
        if (&editor == editor_) {
            UpdateOutline();
        }
        break;
    case FileView::kMessage:
        if (editor.file.Message().empty()) {
            ShowUsualStatus();
        } else {
            SetStatus(editor.file.Message());
        }
        break;
    case FileView::kBreakpoint:
        ToggleBreakpoint(editor);
        break;
    case FileView::kLeft:
        PostMessageW(hwnd_, kLeftMessage, 0, 0);
        break;
    default:
        break;
    }
}

/// Takes over what was typed as a step to undo.
void MainWindow::CommitText()
{
    for (Editor* editor : editors_) {
        std::optional<FileView::Edit> edit = editor->file.TakeEdit();
        if (!edit) {
            continue;
        }
        KeepBreakpoints(*editor);
        ListBreakpoints();
        const std::filesystem::path file = editor->file.Path();
        std::vector<EditedFiles::Edit> edits;
        edits.push_back({file, std::move(edit->before), std::move(edit->after)});
        edited_.Change(std::move(edits));
        if (AffectsTree(file)) {
            stale_ = file;
        }
    }
}

/// Shows in the tree and the properties what was typed into a project, a group or an option set.
void MainWindow::UpdateTree()
{
    KillTimer(hwnd_, kTreeTimer);
    if (!stale_.empty()) {
        ShowEdited(std::exchange(stale_, {}));
    }
}

/// Whether the tree shows the content of the file, not only its name.
bool MainWindow::AffectsTree(const std::filesystem::path& file) const
{
    if (IsActiveProjectFile(file)) {
        return true;
    }
    const std::wstring extension = file.extension().wstring();
    if (!EqualNoCase(extension, L".cbproj") && !EqualNoCase(extension, L".groupproj") &&
        !EqualNoCase(extension, L".optset")) {
        return false;
    }
    const ProjectGroup& content = tree_.Content();
    return (content.kind == ProjectGroup::Kind::File && SamePath(content.path, file)) ||
           std::ranges::any_of(content.projects, [&file](const Project& project) {
               return SamePath(project.path, file) || UsesOptionSet(project, file);
           });
}

/// The file whose properties are shown and can be changed: the selected option set, otherwise the project
/// of the selected node.
std::optional<MainWindow::PropertyFile> MainWindow::SelectedPropertyFile() const
{
    if (view_.filesystem) {
        return std::nullopt;
    }
    if (const OptionSet* set = tree_.SelectedOptionSet()) {
        return PropertyFile{set->path, set->hash};
    }
    if (const Project* project = tree_.SelectedProject()) {
        return PropertyFile{project->path, project->hash};
    }
    return std::nullopt;
}

/// The hash of the text from which the project or the option set in the tree was read.
std::optional<size_t> MainWindow::LoadedHash(const std::filesystem::path& file) const
{
    std::optional<size_t> hash;
    for (const Project& project : tree_.Content().projects) {
        if (SamePath(project.path, file)) {
            return project.hash;
        }
        if (UsesOptionSet(project, file)) {
            ForEachOptionSet(project, [&](const OptionSet& set) {
                if (SamePath(set.path, file)) {
                    hash = set.hash;
                }
            });
            return hash;
        }
    }
    return hash;
}

/// Applies the values typed into the properties.
void MainWindow::FinishEditing()
{
    CommitText();
    UpdateTree();
    for (Editor* editor : editors_) {
        editor->designer.FinishEdit();
    }
    properties_.FinishEdit();
    std::vector<PropertyPanel::Edit> edits = properties_.TakeEdits();
    for (size_t i = 0; i < edits.size(); ++i) {
        const PropertyPanel::Edit edit = edits[i];
        const std::optional<size_t> hash = LoadedHash(edit.file);
        if (!hash) {
            continue;
        }
        size_t before = 0;
        size_t after  = 0;
        const bool changed = Edit(edit.file, *hash, [&](const std::string& text) {
            std::string result = ProjectEdit::SetValue(text, edit.position, edit.value);
            before = text.size();
            after  = result.size();
            return WithBuildEvents(edit.file, text, std::move(result)); // these are at the end
        });
        if (!changed) {
            ShowSelection(); // the value as it was
            continue;
        }
        for (PropertyPanel::Edit& later : edits) {
            if (SamePath(later.file, edit.file) && later.position > edit.position) {
                later.position += after - before; // also right if it is less
            }
        }
        ShowEdited(edit.file);
    }
}

void MainWindow::UndoRedo(bool undo)
{
    // In the editor for its file, elsewhere for whatever was last.
    const bool typing = editor_->Contains(GetFocus());
    const std::filesystem::path scope = typing ? std::filesystem::path(editor_->file.Path()) : std::filesystem::path();
    std::vector<std::filesystem::path> files;
    try {
        files = undo ? edited_.Undo(scope) : edited_.Redo(scope);
    } catch (const xml::Error& error) {
        SetStatus(error.Message());
        MessageBeep(MB_OK);
        return;
    }
    if (files.empty()) {
        return;
    }
    std::wstring names;
    bool shown = false;
    for (const std::filesystem::path& file : files) {
        names += (names.empty() ? L"" : L", ") + file.filename().wstring();
        if (AffectsTree(file)) {
            ShowEdited(file); // it comes after the sources that changed with it
        }
    }
    MarkModified();
    UpdateState();
    for (const std::filesystem::path& file : files) {
        shown = shown || SamePath(file, editor_->file.Path());
    }
    if (!shown) {
        SetStatus((undo ? L"Undone in " : L"Redone in ") + names);
    }
}

/// Removes the empty event handlers from the units that are to be saved, as C++Builder does it, each unit in one step
/// to undo. A unit that is not understood for certain, or whose files cannot all be saved, stays as it is.
std::vector<MainWindow::Emptied> MainWindow::RemoveEmptyHandlers()
{
    std::vector<std::filesystem::path> units;
    for (const std::filesystem::path& file : edited_.Modified()) {
        const std::wstring extension = file.extension().wstring();
        if ((EqualNoCase(extension, L".cpp") || EqualNoCase(extension, L".h") || EqualNoCase(extension, L".dfm")) &&
            std::ranges::none_of(units, [&file](const auto& unit) { return SameUnit(unit, file); })) {
            units.push_back(file);
        }
    }
    std::vector<Emptied> result;
    if (units.empty()) {
        return result;
    }
    const std::vector<std::filesystem::path> all = ProjectFiles();
    for (const std::filesystem::path& unit : units) {
        std::vector<std::filesystem::path> files;
        for (const wchar_t* extension : {L".dfm", L".h", L".cpp"}) {
            files.push_back(std::filesystem::path(unit).replace_extension(extension));
        }
        std::error_code error;
        const bool writable = std::ranges::all_of(files, [&](const std::filesystem::path& file) {
            const DWORD attributes = GetFileAttributesW(file.c_str());
            return attributes == INVALID_FILE_ATTRIBUTES ? edited_.Modified(file)
                                                         : !(attributes & FILE_ATTRIBUTE_READONLY) &&
                                                               !(edited_.Modified(file) && edited_.ChangedOutside(file));
        });
        // What uses its methods can only be told for the unit of an open project.
        std::vector<std::filesystem::path> others = all;
        if (!writable || std::erase_if(others, [&unit](const auto& file) { return SameUnit(file, unit); }) == 0) {
            continue;
        }
        const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        try {
            const handlers::Unit before{edited_.Open(files[0]), edited_.Open(files[1]), edited_.Open(files[2])};
            handlers::Unit after = before;
            std::vector<std::string> methods = handlers::RemoveEmpty(
                after, edited_.Saved(files[2]),
                [&](const std::string& className, const std::string& variable, const std::vector<std::string>& names) {
                    return code::FindUsedMethods(
                        others, [this](const std::filesystem::path& file, std::string& bytes) { return OnReadForm(file, bytes); },
                        className, variable, names);
                });
            if (!methods.empty()) {
                std::vector<EditedFiles::Edit> edits;
                if (after.form != before.form) { // a method may be there without an event
                    edits.push_back({files[0], before.form, std::move(after.form)});
                }
                edits.push_back({files[1], before.header, std::move(after.header)});
                edits.push_back({files[2], before.source, std::move(after.source)});
                edited_.Change(std::move(edits));
                result.push_back({std::move(files), std::move(methods)});
            }
        } catch (const xml::Error&) { // saved as it is
        }
        SetCursor(previous);
    }
    return result;
}

/// Writes all changed files. Returns false if one of them could not be saved.
bool MainWindow::Save()
{
    const std::vector<Emptied> emptied = RemoveEmptyHandlers();
    std::vector<std::filesystem::path> failed;
    bool saved = true;
    std::wstring names;
    for (const std::filesystem::path& file : edited_.Modified()) {
        if (edited_.ChangedOutside(file)) {
            const std::wstring question = L"Another program has changed or removed this file since it was opened:\n\n" +
                                          file.wstring() + L"\n\nOverwrite it with the version shown here?";
            if (MessageBoxW(hwnd_, question.c_str(), kTitle, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
                saved = false;
                continue;
            }
        }
        if (const std::wstring error = edited_.Save(file); !error.empty()) {
            MessageBoxW(hwnd_, (L"Cannot save " + file.wstring() + L"\n\n" + error).c_str(), kTitle,
                        MB_OK | MB_ICONERROR);
            saved = false;
            failed.push_back(file);
            continue;
        }
        names += (names.empty() ? L"" : L", ") + file.filename().wstring();
    }
    std::vector<std::string> methods;
    for (const Emptied& unit : emptied) {
        const auto among = [&failed](const std::filesystem::path& file) {
            return std::ranges::any_of(failed, [&file](const auto& other) { return SamePath(other, file); });
        };
        if (std::ranges::none_of(unit.files, among)) {
            methods.insert(methods.end(), unit.methods.begin(), unit.methods.end());
            continue;
        }
        // Without one of its files the others would not fit any more, so they get their methods back.
        edited_.Undo(unit.files.back());
        for (const std::filesystem::path& file : unit.files) {
            if (edited_.Modified(file) && !among(file)) {
                edited_.Save(file);
            }
        }
    }
    MarkModified();
    if (tree_.Filtered()) {
        SearchContents(); // which reads the files
    }
    symbols_.Refresh();
    RefreshChanges();
    UpdateState();
    std::wstring status = names.empty() ? summary_ : L"Saved " + names;
    constexpr size_t kMaxMethods = 4;
    for (size_t i = 0; i < std::min(methods.size(), kMaxMethods); ++i) {
        status += (i > 0 ? L", " : methods.size() == 1 ? L". Removed the empty event handler " : L". Removed empty event handlers: ") +
                  FromUtf8(methods[i]);
    }
    if (methods.size() > kMaxMethods) {
        status += std::format(L" and {} more", methods.size() - kMaxMethods);
    }
    SetStatus(status);
    return saved;
}

/// Asks whether to save before the changes get lost. Returns false if the user wants to go on here.
bool MainWindow::ConfirmDiscard()
{
    const std::vector<std::filesystem::path> files = edited_.Modified();
    if (files.empty()) {
        return true;
    }
    constexpr size_t kMaxNames = 10;
    std::wstring question = L"Save the changes to these files?\n";
    for (size_t i = 0; i < std::min(files.size(), kMaxNames); ++i) {
        question += L"\n" + files[i].wstring();
    }
    if (files.size() > kMaxNames) {
        question += std::format(L"\nand {} more", files.size() - kMaxNames);
    }
    switch (MessageBoxW(hwnd_, question.c_str(), kTitle, MB_YESNOCANCEL | MB_ICONQUESTION)) {
    case IDYES:
        return Save();
    case IDNO:
        return true;
    default:
        return false;
    }
}

/// Shows which files differ from those on the disk.
void MainWindow::MarkModified()
{
    const std::vector<std::filesystem::path> files = ChangedFiles();
    if (std::ranges::none_of(files, [this](const auto& file) { return file.native() == marked_; })) {
        marked_.clear();
    }
    const auto modified = [&files](const std::filesystem::path& path) {
        return std::ranges::any_of(files, [&path](const auto& file) { return SamePath(file, path); });
    };
    tree_.Update([&](ProjectGroup& group) {
        group.modified = group.kind == ProjectGroup::Kind::File &&
                         (modified(group.path) || modified(ActiveProjectFile(group.path)));
        for (Project& project : group.projects) {
            if (const std::string* text = edited_.Text(project.path); text && TextHash(*text) != project.hash) {
                try {
                    project = LoadProject(project.path, *text,
                                          [this](const std::filesystem::path& file) { return edited_.Text(file); });
                } catch (const xml::Error&) { // it stays as it was before the text had errors
                }
            }
            project.modified = modified(project.path);
            for (SourceFile& file : project.files) {
                file.modified = modified(file.path);
                for (SourceFile& member : file.members) {
                    member.modified = modified(member.path);
                    file.modified   = file.modified || member.modified;
                }
            }
            ForEachOptionSet(project, [&modified](OptionSet& set) { set.modified = modified(set.path); });
        }
    });
}

/// The state and the texts of the commands that change something.
void MainWindow::UpdateEditCommands()
{
    const HMENU menu = GetMenu(hwnd_);
    const Project* project = view_.filesystem ? nullptr : tree_.SelectedProject();
    const SourceFile* source = view_.filesystem ? nullptr : tree_.SelectedSource();
    const std::vector<PropertySection>& sections = tree_.SelectedSections();
    const bool levels = std::ranges::any_of(sections, [](const PropertySection& section) { return section.level.has_value(); });

    std::wstring remove = L"&Remove";
    const bool folder = !view_.filesystem && tree_.FolderNodeSelected();
    if (folder) {
        remove += L" the Folder \"" + MenuText(tree_.SelectedFolder()->name) + L"\"";
    } else if (source && project) {
        remove += L" \"" + MenuText(source->name) + L"\" from the Project";
    } else if (tree_.ProjectNodeSelected() && project) {
        remove += L" \"" + MenuText(project->path.filename().wstring()) + L"\" from the Group";
    }
    ModifyMenuW(menu, IDM_PROJECT_REMOVE, MF_BYCOMMAND | MF_STRING, IDM_PROJECT_REMOVE, (remove + L"\tDel").c_str());

    const bool linkable = CanLinkWithPackages();
    SetMenuText(menu, IDM_RUNTIME_PACKAGES,
                (L"Lin&k with Runtime Packages" +
                 (linkable ? L" (" + MenuText(project->activeConfiguration) + L", " +
                                 PlatformDisplayName(project->activePlatform.empty() ? L"Win32" : project->activePlatform) + L')'
                           : std::wstring())).c_str());
    CheckMenuItem(menu, IDM_RUNTIME_PACKAGES, linkable && project->runtimePackages ? MF_CHECKED : MF_UNCHECKED);

    const bool writable = project && project->error.empty();
    const std::optional<size_t> place = SelectedBuildPlace();
    const size_t projects = tree_.Content().projects.size();
    const bool onDisk = !SelectedPath().empty();
    const HWND focus = GetFocus();
    wchar_t name[16]{};
    GetClassNameW(focus, name, ARRAYSIZE(name));
    const bool typing = _wcsicmp(name, WC_EDITW) == 0;
    const bool inFile = editor_->Contains(focus);
    const std::filesystem::path scope = inFile ? editor_->file.Path() : std::wstring();
    const auto canComment = [this](FileView::CommentCommand command) { return !Designing() && editor_->file.CanComment(command); };
    for (const auto& [id, enabled] : {std::pair{IDM_EDIT_UNDO, typing || Typed() || edited_.CanUndo(scope)},
                                      {IDM_EDIT_REDO, typing || edited_.CanRedo(scope)},
                                      {IDM_EDIT_COMMENT_LINES, canComment(FileView::CommentCommand::ToggleLines)},
                                      {IDM_EDIT_COMMENT_BLOCK, canComment(FileView::CommentCommand::AddBlock)},
                                      {IDM_EDIT_UNCOMMENT_BLOCK, canComment(FileView::CommentCommand::RemoveBlock)},
                                      {IDM_EDIT_SUGGEST, !Designing() && editor_->file.CanSuggest()},
                                      {IDM_CLAUDE_CONTINUE, !Designing() && editor_->file.CanSuggest()},
                                      {IDM_CLAUDE_EDIT, !Designing() && editor_->file.CanSuggest()},
                                      {IDM_EDIT_PARAMETERS, !Designing() && editor_->file.HasParameters()},
                                      {IDM_EDIT_SAVE_SEARCH, CurrentSearch().has_value()},
                                      {IDM_CHAT_SELECTION, !Designing() && editor_->file.HasText() && editor_->file.HasSelection()},
                                      {IDM_CHAT_FUNCTION, !Designing() && editor_->file.HasText() && symbols::IsCppFile(editor_->file.Path())},
                                      {IDM_CHAT_FILE, !Designing() && editor_->file.HasText()},
                                      {IDM_LIST_SYMBOLS, !Designing() && editor_->file.SymbolsVisible()},
                                      {IDM_GO_TO_SYMBOL, !Designing() && editor_->file.HasText() && symbols::IsCppFile(editor_->file.Path())},
                                      {IDM_REFACTOR_RENAME, CanChangeCode()},
                                      {IDM_REFACTOR_SIGNATURE, CanChangeCode()},
                                      {IDM_REFACTOR_EXTRACT, CanChangeCode() && editor_->file.HasSelection()},
                                      {IDM_DOCUMENT_SYMBOL, CanChangeCode()},
                                      {IDM_DOCUMENT_FILE, CanChangeCode()},
                                      {IDM_DOCUMENT_CODE, CanChangeCode()},
                                      {IDM_FIND_REFERENCES, !Designing() && editor_->file.HasText() && symbols::IsCppFile(editor_->file.Path())},
                                      {IDM_GO_TO_OTHER_FILE, FormShown() || symbols::IsCppFile(editor_->file.Path())},
                                      {IDM_GO_TO_FORM, FormShown() || symbols::IsCppFile(editor_->file.Path())},
                                      {IDM_FILE_SAVE, typing || Typed() || !edited_.Modified().empty()},
                                      {IDM_PROJECT_ADD_FILES, writable},
                                      {IDM_REFERENCE_ADD, CanAddReference()},
                                      {IDM_RUNTIME_PACKAGES, CanLinkWithPackages()},
                                      {IDM_NEW_FORM, writable},
                                      {IDM_NEW_FRAME, writable},
                                      {IDM_NEW_DATA_MODULE, writable},
                                      {IDM_NEW_UNIT, writable},
                                      {IDM_NEW_OTHER, writable},
                                      {IDM_NEW_FOLDER, writable},
                                      {IDM_FOLDER_RENAME, folder},
                                      {IDM_CONFIGURATION_NEW, !ChosenConfiguration().empty()},
                                      {IDM_OPTION_SET_NEW, !ChosenConfiguration().empty()},
                                      {IDM_OPTION_SET_APPLY, !ChosenConfiguration().empty()},
                                      {IDM_PLATFORM_ADD, CanAddPlatform()},
                                      {IDM_PLATFORM_DELETE, CanDeletePlatform()},
                                      {IDM_PROJECT_CLONE, CanCloneSelected()},
                                      {IDM_PROJECT_REMOVE, CanRemoveSelected()},
                                      {IDM_GENERATE_SOLUTION, CanGenerate(true)},
                                      {IDM_GENERATE_PROJECT, CanGenerate(false)},
                                      {IDM_PROJECT_ACTIVATE, CanActivateSelected()},
                                      {IDM_BUILD_SOONER, place && *place > 0},
                                      {IDM_BUILD_LATER, place && *place + 1 < projects},
                                      {IDM_BUILD_ORDER, !view_.filesystem && projects > 1 &&
                                                            tree_.Content().kind == ProjectGroup::Kind::File},
                                      {IDM_SHOW_IN_EXPLORER, onDisk},
                                      {IDM_COPY_NAME, onDisk},
                                      {IDM_COPY_RELATIVE, onDisk},
                                      {IDM_COPY_FULL, onDisk},
                                      {IDM_PROPERTY_ADD, project && levels},
                                      {IDM_PROJECT_OPTIONS, writable},
                                      {IDM_PROPERTY_REMOVE, project && properties_.Removable()}}) {
        EnableMenuItem(menu, static_cast<UINT>(id), MF_BYCOMMAND | (enabled ? MF_ENABLED : MF_GRAYED));
    }
    UpdateRunCommands();
    UpdateSvnCommands();
    const bool designing = Designing();
    for (int id = IDM_FORM_ALIGN_GRID; id <= IDM_FORM_HIDE; ++id) {
        const bool enabled = designing && editor_->designer.CanRun(static_cast<FormDesigner::Command>(id - IDM_FORM_ALIGN_GRID));
        EnableMenuItem(menu, static_cast<UINT>(id), MF_BYCOMMAND | (enabled ? MF_ENABLED : MF_GRAYED));
    }
    const HMENU projectMenu = GetSubMenu(menu, kProjectMenu);
    EnableMenuItem(projectMenu, kNewPosition, MF_BYPOSITION | (writable ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(projectMenu, kCopyPathPosition, MF_BYPOSITION | (onDisk ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(projectMenu, kMovePosition, MF_BYPOSITION | (CanMoveSelected() ? MF_ENABLED : MF_GRAYED));
}

// --- Visual Studio ---

/// The solution for what is open, or the selected project.
bool MainWindow::CanGenerate(bool solution) const
{
    if (generator_.Running() || build_ || !building_.empty()) { // a build reads the files
        return false;
    }
    if (solution) { // a temporary group has no place for one
        return !tree_.Content().projects.empty() && tree_.Content().kind != ProjectGroup::Kind::Temporary;
    }
    const Project* project = view_.filesystem ? nullptr : tree_.SelectedProject();
    return project && project->error.empty();
}

void MainWindow::GenerateVisualStudio(bool solution)
{
    FinishEditing();
    if (!CanGenerate(solution)) {
        return;
    }
    vs::Request request = GenerateRequest(solution ? std::filesystem::path() : tree_.SelectedProject()->path);
    if (ConfirmDiscard()) { // the generator reads the files on the disk
        StartGenerating(std::move(request));
    }
}

/// For what is open.
///
/// @param only  The project that is to be generated; empty for all and the solution.
vs::Request MainWindow::GenerateRequest(const std::filesystem::path& only) const
{
    vs::Request request;
    const ProjectGroup& group = tree_.Content();
    request.group = group.path;
    std::ranges::transform(group.projects, std::back_inserter(request.projects), &Project::path);
    request.only = only;
    if (only.empty()) {
        request.solution = group.path.empty() ? request.projects.front() : group.path;
        request.solution.replace_extension(L".slnx");
    }
    return request;
}

void MainWindow::StartGenerating(vs::Request request)
{
    generated_ = request;
    generator_.Start(std::move(request), hwnd_, kGeneratedMessage);
    SetTimer(hwnd_, kProgressTimer, kProgressInterval, nullptr);
    UpdateEditCommands();
}

void MainWindow::OnGenerated(WPARAM run)
{
    const std::unique_ptr<vs::Report> report = generator_.Take(run);
    if (!report) {
        return;
    }
    HideProgress();
    const std::optional<Build> build = std::exchange(build_, std::nullopt);
    if (const bool ready = ShowGenerated(*report, build.has_value()); build && ready) {
        RunBuild(*build, *report);
    } else if (build && generator_.Running()) { // once more, as files are to be replaced
        build_ = build;
    }
    debugAfterBuild_ = debugAfterBuild_ && (build_ || !building_.empty()); // otherwise that has failed
    UpdateEditCommands();
}

namespace {

/// One line for each entry, but not more than fit on a screen.
std::wstring Lines(const std::vector<std::wstring>& entries)
{
    constexpr size_t kMaxLines = 15;
    std::wstring result;
    for (size_t i = 0; i < std::min(entries.size(), kMaxLines); ++i) {
        result += L"\n" + entries[i];
    }
    return entries.size() > kMaxLines ? result + std::format(L"\nand {} more", entries.size() - kMaxLines) : result;
}

} // namespace

/// The numbers go to the status bar. A window opens for what the user has to know or to decide only.
///
/// @param building  A build is to follow. Its output has the notes then.
/// @return Whether the files are there for it.
bool MainWindow::ShowGenerated(const vs::Report& report, bool building)
{
    const auto count = [](size_t number, const wchar_t* one, const wchar_t* more) {
        return std::format(L"{} {}", number, number == 1 ? one : more);
    };
    std::wstring text = report.canceled ? L"Generating for Visual Studio canceled: "
                                        : (generated_.only.empty() ? generated_.solution : generated_.only)
                                                  .filename()
                                                  .wstring() + L": ";
    text += count(report.written.size(), L"file", L"files") + L" written, " + std::to_wstring(report.unchanged) +
            L" unchanged";
    if (!report.makefiles.empty()) {
        text += L", " + count(report.makefiles.size(), L"makefile project", L"makefile projects");
    }
    if (!report.errors.empty()) {
        text += L", " + count(report.errors.size(), L"error", L"errors");
    }
    if (!loader_.Running()) {
        SetStatus(text);
    }
    if (report.canceled || !IsWindowEnabled(hwnd_)) { // no second window above another one
        return !report.canceled && report.errors.empty() && report.foreign.empty();
    }
    if (!report.errors.empty()) {
        MessageBoxW(hwnd_,
                    ((generated_.only.empty() ? L"The solution was not written, as there are errors:\n"
                                              : L"The project could not be generated:\n") +
                     Lines(report.errors)).c_str(),
                    kTitle, MB_OK | MB_ICONERROR);
    } else if (!report.foreign.empty()) {
        std::vector<std::wstring> names;
        std::ranges::transform(report.foreign, std::back_inserter(names),
                               [](const std::filesystem::path& file) { return file.wstring(); });
        const std::wstring question =
            L"These files do not come from CbprojEditor and were left as they are:\n" + Lines(names) +
            (building ? L"\n\nReplace them? With No they are built as they are." : L"\n\nReplace them?");
        const int answer = MessageBoxW(hwnd_, question.c_str(), kTitle,
                                       (building ? MB_YESNOCANCEL : MB_YESNO) | MB_ICONWARNING | MB_DEFBUTTON2);
        if (building && answer == IDNO) {
            return true;
        }
        if (answer == IDYES && !generator_.Running()) {
            vs::Request request = generated_;
            request.replace = true;
            StartGenerating(std::move(request));
        }
    } else if (building) {
        return true;
    } else {
        std::wstring details;
        if (!report.makefiles.empty()) {
            details = L"These projects call MSBuild of C++Builder, as the toolset cannot build them:\n" +
                      Lines(report.makefiles);
        }
        if (!report.notes.empty()) {
            details += (details.empty() ? L"Notes:\n" : L"\n\nNotes:\n") + Lines(report.notes);
        }
        const bool known = details == std::exchange(generatedDetails_, details);
        if (!known && !details.empty()) {
            MessageBoxW(hwnd_, (text + L"\n\n" + details).c_str(), kTitle, MB_OK | MB_ICONINFORMATION);
        }
    }
    return false;
}

// --- Building with Visual Studio ---

/// The project whose configuration and platform count: for the group its active one or else the first, otherwise the
/// one that the toolbar shows. nullptr if that cannot be built.
const Project* MainWindow::BuildProject(bool group) const
{
    const ProjectGroup& content = tree_.Content();
    const Project* project = nullptr;
    if (!group) {
        project = StartProject();
    } else if (content.kind == ProjectGroup::Kind::File && !content.projects.empty()) { // others have no solution
        project = &content.projects[content.active < content.projects.size() ? content.active : 0];
    }
    return project && project->error.empty() ? project : nullptr;
}

/// Brings the files for Visual Studio up to date first; OnGenerated() goes on.
void MainWindow::StartBuild(BuildAction action, bool group)
{
    debugAfterBuild_ = false;
    if (generator_.Running() || loader_.Running() || build_ || !building_.empty() || !BuildProject(group)) {
        return;
    }
    if ((Typed() || !edited_.Modified().empty()) && !Save()) {
        return;
    }
    const Project* project = BuildProject(group); // saving may have read it again
    if (!project) {
        return;
    }
    Build build;
    build.action        = action;
    build.configuration = project->activeConfiguration;
    build.platform      = project->activePlatform;
    if (group) {
        const std::deque<Project>& projects = tree_.Content().projects;
        const auto others = std::ranges::count_if(projects, [project](const Project& other) {
            return other.error.empty() && (!EqualNoCase(other.activeConfiguration, project->activeConfiguration) ||
                                           !EqualNoCase(other.activePlatform, project->activePlatform));
        });
        if (others > 0) {
            build.note = std::format(L"{} of {} projects have another configuration or platform active. The solution is "
                                     L"built for that of {}: {}, {}.\n",
                                     others, projects.size(), project->path.stem().wstring(), build.configuration,
                                     PlatformDisplayName(build.platform));
        }
    }
    vs::Request request = GenerateRequest(group ? std::filesystem::path() : project->path);
    build.file = group ? request.solution : std::filesystem::path(project->path).replace_extension(L".vcxproj");
    // In the folder of the group also for a project, as templates and scripts begin their paths at $(SolutionDir).
    const ProjectGroup& content = tree_.Content();
    build.temporary = (content.kind == ProjectGroup::Kind::File ? content.path : build.file).parent_path() / build.file.stem();
    build.temporary += L".com.slnx";
    build_ = std::move(build);
    request.outdatedOnly = true;
    StartGenerating(std::move(request));
}

/// Calls devenv.com for the files that the generator has made.
void MainWindow::RunBuild(const Build& build, const vs::Report& report)
{
    const std::wstring name = build.file.filename().wstring();
    std::wstring error;
    const auto target = std::ranges::find_if(report.targets, [&build](const vs::Target& possible) {
        return EqualNoCase(possible.configuration, build.configuration) && EqualNoCase(possible.bdsPlatform, build.platform);
    });
    const std::filesystem::path devenv = vs::FindDevenv();
    if (target == report.targets.end()) {
        error = std::format(L"{}, {} is active, but the project for Visual Studio only has:\n", build.configuration,
                            PlatformDisplayName(build.platform));
        for (const vs::Target& possible : report.targets) {
            error += L"\n" + possible.configuration + L", " + PlatformDisplayName(possible.bdsPlatform);
        }
    } else if (devenv.empty()) {
        error = L"There is no Visual Studio with devenv.com on this computer.";
    } else {
        tools::Call call;
        buildTarget_    = target->configuration + L'|' + target->platform;
        call.program    = devenv.wstring();
        call.parameters = L'"' + build.temporary.wstring() + (build.action == BuildAction::Build     ? L"\" /Build \""
                                                                 : build.action == BuildAction::Rebuild ? L"\" /Rebuild \""
                                                                                                        : L"\" /Clean \"") + buildTarget_ + L'"';
        call.folder     = build.temporary.parent_path().wstring();
        call.console    = true;
        call.hidden     = true;
        call.variables  = BuildTimeline::Variables(Settings::File().parent_path());
        output_.Clear();
        buildText_.Clear();
        output_.Append(L"devenv.com " + call.parameters + L"\n" + build.note);
        for (const std::vector<std::wstring>* lines : {&report.makefiles, &report.notes}) {
            for (const std::wstring& line : *lines) {
                output_.Append(L"Note: " + line + L"\n");
            }
        }
        try {
            if (EqualNoCase(build.file.extension().native(), L".slnx")) {
                vs::WriteBuildSolution(build.file, build.temporary);
            } else {
                vs::WriteBuildSolution(build.file, report.targets, build.temporary);
            }
            buildSolution_ = build.temporary;
            error = buildRun_.Start(call, hwnd_, kBuildMessage);
        } catch (const xml::Error& problem) {
            error = problem.Message();
        }
    }
    if (!error.empty()) {
        RemoveBuildSolution();
        MessageBoxW(hwnd_, (L"Cannot build " + name + L"\n\n" + error).c_str(), kTitle, MB_OK | MB_ICONERROR);
        return;
    }
    building_     = name;
    buildAction_  = build.action;
    buildStopped_ = false;
    buildStart_   = GetTickCount64();
    monitor_.Start(build.action == BuildAction::Build     ? L"Build"
                   : build.action == BuildAction::Rebuild ? L"Rebuild"
                                                          : L"Clean");
    ShowOutput(true);
    const std::wstring doing = build.action == BuildAction::Build     ? L"Building "
                               : build.action == BuildAction::Rebuild ? L"Rebuilding "
                                                                      : L"Cleaning ";
    SetStatus(doing + name + L" for " + buildTarget_ + L" (Ctrl+Break stops)");
}

void MainWindow::OnBuildNews()
{
    const ScriptRun::News news = buildRun_.Take();
    if (building_.empty()) {
        return;
    }
    if (const std::wstring text = buildText_.Add(news.output, news.exitCode.has_value()); !text.empty()) {
        output_.Append(monitor_.Add(text));
    }
    if (news.exitCode) {
        RemoveBuildSolution();
        monitor_.End(buildStopped_         ? BuildTimeline::Result::Stopped
                     : *news.exitCode == 0 ? BuildTimeline::Result::Succeeded
                                           : BuildTimeline::Result::Failed);
        const wchar_t* result = buildStopped_ ? L"stopped" : *news.exitCode == 0 ? L"succeeded" : L"failed";
        const wchar_t* action = buildAction_ == BuildAction::Build     ? L"Build"
                                : buildAction_ == BuildAction::Rebuild ? L"Rebuild"
                                                                       : L"Clean";
        const std::wstring text =
            std::format(L"{} of {} for {} {} after {:.1f} s", action, std::exchange(building_, {}), buildTarget_, result,
                        static_cast<double>(GetTickCount64() - buildStart_) / 1000);
        output_.Append(L"\n" + text + L"\n");
        SetStatus(text);
        UpdateEditCommands();
        if (std::exchange(debugAfterBuild_, false) && !buildStopped_ && *news.exitCode == 0) {
            StartDebugging(false);
        }
    }
}

/// OnBuildNews() tells the end.
void MainWindow::StopBuild()
{
    if (!building_.empty()) {
        buildStopped_ = true;
        buildRun_.Stop();
    }
}

void MainWindow::RemoveBuildSolution()
{
    if (!buildSolution_.empty()) {
        std::error_code ignored; // the next build replaces it
        const std::filesystem::path solution = std::exchange(buildSolution_, {});
        const std::filesystem::path cache    = solution.parent_path() / L".vs"; // where Visual Studio has a folder for it
        std::filesystem::remove(solution, ignored);
        std::filesystem::remove_all(cache / solution.filename(), ignored);
        std::filesystem::remove(cache, ignored); // only if there is nothing else in it
    }
}

void MainWindow::ShowOutput(bool show)
{
    view_.output = show;
    if (show) {
        bottomTop_ = Panel::Output;
        Uncover(Panel::Output);
    } else if (output_.HasFocus() || GetFocus() == monitor_.Handle()) {
        LeaveBottom();
    }
    ShowBottom();
}

/// With the output if that is hidden; to hide the monitor leaves the output.
void MainWindow::ShowMonitor(bool show)
{
    if (show && !OutputVisible()) {
        view_.monitor = true;
        ShowOutput(true);
        return;
    }
    if (view_.output) { // otherwise it comes back with the output
        view_.monitor = show;
    }
    if (!show && GetFocus() == monitor_.Handle()) {
        SetFocus(output_.Handle());
    }
    ShowBottom();
}

void MainWindow::ShowReferences(bool show)
{
    references_ = show;
    if (show) {
        bottomTop_ = Panel::References;
        Uncover(Panel::References);
    }
    if (!show && referencesView_.HasFocus()) {
        LeaveBottom();
    }
    ShowBottom();
}

/// The focus goes back to the file.
void MainWindow::LeaveBottom()
{
    UncoverFiles();
    SetFocus(Designing() ? editor_->designer.ViewHandle() : editor_->file.Handle());
}

/// What is to be seen below the file.
void MainWindow::ShowBottom()
{
    UpdateFloats();
    const bool output  = OutputVisible();
    const bool monitor = MonitorVisible();
    const bool references = ReferencesVisible();
    const bool debugger = DebugVisible();
    const bool stacks = StacksVisible();
    ShowWindow(output_.Handle(), output ? SW_SHOWNA : SW_HIDE);
    ShowWindow(monitor_.Handle(), monitor ? SW_SHOWNA : SW_HIDE);
    ShowWindow(referencesView_.Handle(), references ? SW_SHOWNA : SW_HIDE);
    ShowWindow(debugView_.Handle(), debugger ? SW_SHOWNA : SW_HIDE);
    ShowWindow(stacksView_.Handle(), stacks ? SW_SHOWNA : SW_HIDE);
    const std::vector<Panel> panels = BottomPanels();
    std::vector<std::wstring> captions;
    std::ranges::transform(panels, std::back_inserter(captions), PanelCaption);
    bottomTabs_.SetCaptions(std::move(captions));
    const auto top = std::ranges::find(panels, PanelOnTop(Zone::Bottom));
    bottomTabs_.SetActive(top == panels.end() ? 0 : static_cast<int>(top - panels.begin()));
    ShowWindow(bottomTabs_.Handle(), panels.empty() ? SW_HIDE : SW_SHOWNA);
    for (const auto& [id, shown] : {std::pair{IDM_VIEW_OUTPUT, output},
                                    {IDM_VIEW_MONITOR, monitor},
                                    {IDM_VIEW_REFERENCES, references},
                                    {IDM_VIEW_DEBUG, debugger},
                                    {IDM_VIEW_STACKS, stacks},
                                    {IDM_VIEW_BOTTOM, !panels.empty()}}) {
        CheckMenuItem(GetMenu(hwnd_), static_cast<UINT>(id), MF_BYCOMMAND | (shown ? MF_CHECKED : MF_UNCHECKED));
    }
    CheckButton(IDM_VIEW_BOTTOM, !panels.empty());
    for (const int id : {IDM_REFERENCE_NEXT, IDM_REFERENCE_PREVIOUS}) {
        EnableMenuItem(GetMenu(hwnd_), static_cast<UINT>(id), MF_BYCOMMAND | (references_ ? MF_ENABLED : MF_GRAYED));
    }
    UpdateFindCommands();
    Layout();
    OnFloatLayout(floats_[static_cast<size_t>(Panel::Output)]); // the monitor may have come or gone
    ShowFloats();
    ReadParallelStacks();
}

/// To the place that the line with the caret in the output names.
void MainWindow::GoToMessage()
{
    const std::optional<BuildMessage> found = output_.MessageAtCaret();
    if (!found) {
        return;
    }
    // A path begins at the folder of its project, which mostly stands at the end of the line. Without that the first
    // project with such a file counts.
    std::vector<const Project*> projects;
    for (const Project& project : tree_.Content().projects) {
        projects.push_back(&project);
    }
    std::ranges::stable_partition(projects, [&found](const Project* project) {
        return EqualNoCase(std::filesystem::path(project->path).replace_extension().native(),
                           std::filesystem::path(found->project).replace_extension().native());
    });
    for (const Project* project : projects) {
        Place place;
        place.file = (project->path.parent_path() / found->file).lexically_normal();
        if (std::error_code error; std::filesystem::is_regular_file(place.file, error)) {
            const bool own = std::ranges::any_of(project->files, [&place](const SourceFile& file) {
                const auto same = [&place](const SourceFile& other) { return EqualNoCase(other.path, place.file.native()); };
                return same(file) || std::ranges::any_of(file.members, same);
            });
            if (own) {
                place.project = project->path;
            }
            place.position = TextPosition{found->line - 1, found->column - 1, 0};
            place.designer = false;
            GoTo(place);
            return;
        }
    }
    SetStatus(L"Cannot find " + found->file);
}

void MainWindow::AddFiles()
{
    const Project* project = view_.filesystem ? nullptr : tree_.SelectedProject();
    if (!project || !project->error.empty()) {
        return;
    }
    const std::filesystem::path path = project->path;
    const std::wstring folder = tree_.SelectedFolder() ? tree_.SelectedFolder()->id : std::wstring();
    const std::wstring title = L"Add Files to " + path.filename().wstring();
    const std::vector<std::filesystem::path> files =
        AskForFiles(hwnd_, title.c_str(),
                    {{L"Source files (*.cpp;*.c;*.pas;*.h;*.hpp;*.rc;*.res;*.dfm;*.fmx;*.lib)",
                      L"*.cpp;*.cc;*.cxx;*.c;*.pas;*.h;*.hpp;*.rc;*.res;*.dfm;*.fmx;*.lib;*.obj;*.asm"},
                     {L"All files (*.*)", L"*.*"}},
                    path.parent_path());
    // The content may be another one after the dialog.
    project = tree_.SelectedProject();
    if (files.empty() || !project || !SamePath(project->path, path)) {
        return;
    }
    const bool changed = Edit(path, project->hash, [&](const std::string& text) {
        if (std::ranges::any_of(files, [](const std::filesystem::path& file) {
                return EqualNoCase(file.extension().native(), L".bpi");
            })) {
            throw xml::Error(L"A .bpi file belongs to what the project requires. Use Add Reference for it.");
        }
        return ProjectEdit::AddFiles(text, path, files, folder);
    }, [&, main = MainSource(*project)] {
        return EditMainSource(main, [&](const std::string& text) {
            std::string result = text;
            for (std::filesystem::path file : files) {
                std::string form;
                if (!EqualNoCase(file.extension().native(), L".cpp") && !EqualNoCase(file.extension().native(), L".dfm") &&
                    !EqualNoCase(file.extension().native(), L".fmx")) {
                    continue;
                }
                if (!ReadSource(file.replace_extension(L".dfm"), form) && !ReadSource(file.replace_extension(L".fmx"), form)) {
                    continue;
                }
                const unit::Form names = unit::ReadForm(form);
                std::string header;
                ReadSource(file.replace_extension(L".h"), header);
                file.replace_extension(L".cpp");
                std::error_code error;
                if (!names.name.empty() && std::filesystem::exists(file, error)) {
                    result = unit::AddUseForm(result, path.parent_path(), file, names.name,
                                              unit::DesignClass(header, names.className));
                }
            }
            return result;
        });
    });
    if (changed) {
        ShowEdited(path);
        SetStatus(L"Added to " + path.filename().wstring() + L": " + files.front().filename().wstring() +
                  (files.size() > 1 ? std::format(L" and {} more", files.size() - 1) : L""));
    }
}

/// Creates a project on the disk and adds it to what is open.
void MainWindow::AddNewProject()
{
    FinishEditing();
    const ProjectGroup& content = tree_.Content();
    std::filesystem::path folder = content.path.parent_path();
    if (folder.empty() && !content.projects.empty()) { // next to the folder of the first project
        folder = content.projects.front().path.parent_path().parent_path();
    }
    wchar_t* documents = nullptr;
    if (folder.empty() && SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents))) {
        folder = documents;
    }
    CoTaskMemFree(documents);
    const std::optional<NewProject> wanted = AskForNewProject(hwnd_, folder);
    GUID guid{};
    wchar_t id[40]{};
    if (!wanted || FAILED(CoCreateGuid(&guid)) || StringFromGUID2(guid, id, ARRAYSIZE(id)) == 0) {
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(wanted->path.parent_path(), error);
    std::wstring problem = error ? L"The folder cannot be created." : L"";
    for (const unit::File& file : newproject::Create(wanted->kind, wanted->path, id)) {
        if (problem.empty()) {
            problem = WriteFileBytes(file.path, file.bytes);
        }
    }
    if (!problem.empty()) {
        MessageBoxW(hwnd_, (L"Cannot create " + wanted->path.wstring() + L"\n\n" + problem).c_str(), kTitle,
                    MB_OK | MB_ICONERROR);
        return;
    }
    Add({wanted->path}, Place{{}, wanted->path});
}

/// A static library links nothing.
bool MainWindow::CanAddReference() const
{
    const Project* project = view_.filesystem ? nullptr : tree_.SelectedProject();
    return project && project->error.empty() && !std::filesystem::path(project->name).extension().native().starts_with(L".lib");
}

/// A package is always linked with others, and a static library with nothing.
bool MainWindow::CanLinkWithPackages() const
{
    const Project* project = view_.filesystem ? nullptr : tree_.SelectedProject();
    return project && project->error.empty() && !project->packageSections.empty();
}

/// Switches between runtime packages and static libraries, for the active configuration and platform.
void MainWindow::LinkWithPackages()
{
    FinishEditing();
    if (!CanLinkWithPackages()) {
        return;
    }
    const Project* project = tree_.SelectedProject();
    const std::filesystem::path path = project->path;
    const bool link = !project->runtimePackages;
    const std::wstring level = project->activeConfiguration + L", " +
                               PlatformDisplayName(project->activePlatform.empty() ? L"Win32" : project->activePlatform);
    if (!Edit(path, project->hash, [&](const std::string& text) {
            return references::LinkWithPackages(text, *project, link,
                                                [this](const std::filesystem::path& file) { return edited_.Text(file); });
        })) {
        return;
    }
    ShowEdited(path);
    SetStatus(path.filename().wstring() + L" is linked " + (link ? L"with runtime packages" : L"without runtime packages") +
              L" for " + level + L" (Ctrl+Z undoes it)");
}

/// Adds packages to what the project requires, from their .bpi files or their projects.
void MainWindow::AddReference()
{
    if (!CanAddReference()) {
        return;
    }
    const std::filesystem::path path = tree_.SelectedProject()->path;
    const std::wstring title = L"Add Reference to " + path.filename().wstring();
    const std::vector<std::filesystem::path> files =
        AskForFiles(hwnd_, title.c_str(),
                    {{L"Packages and their projects (*.bpi;*.cbproj)", L"*.bpi;*.cbproj"},
                     {L"Packages (*.bpi)", L"*.bpi"},
                     {L"C++Builder projects (*.cbproj)", L"*.cbproj"}},
                    path.parent_path());
    const Project* project = tree_.SelectedProject(); // the content may be another one after the dialog
    if (files.empty() || !project || !SamePath(project->path, path)) {
        return;
    }
    const auto unsaved = [this](const std::filesystem::path& file) { return edited_.Text(file); };
    const std::filesystem::path group =
        tree_.Content().kind == ProjectGroup::Kind::File ? tree_.Content().path : std::filesystem::path();
    std::vector<references::Reference> added;
    bool grouped = false;
    bool present = false;
    const bool changed = Edit(path, project->hash, [&](const std::string& text) {
        for (const std::filesystem::path& file : files) {
            std::string content;
            if (EqualNoCase(file.extension().native(), L".cbproj") && !ReadSource(file, content)) {
                throw xml::Error(file.wstring() + L" does not exist.");
            }
            added.push_back(references::Resolve(file, content, *project, unsaved));
        }
        std::string result = references::Add(text, *project, added, unsaved);
        present = result == text;
        return result;
    }, [&] {
        std::vector<EditedFiles::Edit> edits;
        std::vector<std::filesystem::path> needed;
        for (const references::Reference& reference : added) {
            if (!reference.project.empty()) {
                needed.push_back(reference.project);
            }
        }
        if (!group.empty() && !needed.empty()) { // so that they are built first
            std::string before = edited_.Open(group, tree_.Content().hash);
            std::string after  = ProjectEdit::AddDependencies(before, group, path, needed);
            if (after != before) {
                grouped = true;
                edits.push_back({group, std::move(before), std::move(after)});
            }
        }
        return edits;
    });
    if (!changed) {
        if (present) {
            SetStatus(path.filename().wstring() + L" requires that already");
        }
        return;
    }
    bool libraries = false; // it is linked without runtime packages, at least somewhere
    try {
        const std::string* text = edited_.Text(path);
        libraries = text && references::UsesLibraries(*text, path, unsaved);
    } catch (const xml::Error&) {
        // It has just been read.
    }
    if (grouped) {
        ShowEdited(group);
    }
    ShowEdited(path);
    std::wstring names;
    std::wstring missing;
    for (const references::Reference& reference : added) {
        names += (names.empty() ? L"" : L", ") + reference.name;
        missing += libraries && reference.noLibrary ? L"\n" + reference.project.wstring() : L"";
    }
    SetStatus(path.filename().wstring() + L" requires " + names + L" now" +
              (grouped ? L", and the group builds it before" : L""));
    if (!missing.empty()) {
        MessageBoxW(hwnd_, (path.filename().wstring() + L" is linked without runtime packages (UsePackages) and needs static "
                            L"libraries. These packages make none, as ILINK_GenerateLibFile is false:\n" + missing).c_str(),
                    kTitle, MB_OK | MB_ICONWARNING);
    }
}

/// Creates a unit or a single file and adds it to the project, in the virtual folder that is selected.
void MainWindow::AddNew(std::optional<unit::Kind> kind)
{
    const Project* project = view_.filesystem ? nullptr : tree_.SelectedProject();
    if (!project || !project->error.empty()) {
        return;
    }
    const std::filesystem::path path = project->path;
    const std::filesystem::path directory = path.parent_path();
    const std::wstring folder = tree_.SelectedFolder() ? tree_.SelectedFolder()->id : std::wstring();
    const TakenNames taken = NamesIn(*project);
    // Next to the selected file, as the project names that folder.
    const std::filesystem::path target = tree_.SelectedDirectory();
    std::filesystem::path relative = target.lexically_relative(directory);
    relative = target.empty() || relative == L"." ? std::filesystem::path() : relative.empty() ? target : relative;

    const auto locate = [&directory](const std::wstring& name) { return (directory / name).lexically_normal(); };
    // A file that would be overwritten, or a form that would become part of the unit.
    const auto present = [&](unit::Kind wanted, const std::filesystem::path& unit) -> std::wstring {
        const std::vector<const wchar_t*> extensions =
            wanted == unit::Kind::Header ? std::vector{L".h"}
            : wanted == unit::Kind::C    ? std::vector{L".c"}
            : wanted == unit::Kind::Cpp  ? std::vector{L".cpp", L".dfm", L".fmx"}
                                         : std::vector{L".cpp", L".h", L".dfm", L".fmx"};
        for (const wchar_t* extension : extensions) {
            std::filesystem::path file = unit;
            file += extension;
            std::error_code error;
            if (edited_.Text(file) || std::filesystem::exists(file, error) || taken.files.contains(Lower(file.wstring()))) {
                return file.filename().wstring();
            }
        }
        return {};
    };
    const auto suggest = [&](unit::Kind wanted) {
        NewFile file{wanted, {}, {}};
        const bool single = wanted == unit::Kind::C || wanted == unit::Kind::Cpp || wanted == unit::Kind::Header;
        for (int i = 1; file.name.empty(); ++i) {
            const std::wstring name = (single ? L"File" : L"Unit") + std::to_wstring(i);
            if (!taken.units.contains(Lower(name)) && present(wanted, locate((relative / name).wstring())).empty()) {
                file.name = (relative / name).wstring();
            }
        }
        const wchar_t* base = wanted == unit::Kind::Form         ? L"Form"
                              : wanted == unit::Kind::Frame      ? L"Frame"
                              : wanted == unit::Kind::DataModule ? L"DataModule"
                                                                 : L"Thread";
        for (int i = 1; unit::HasClass(wanted) && file.className.empty(); ++i) {
            const std::wstring name = base + std::to_wstring(i);
            if (!taken.forms.contains(name)) {
                file.className = "T" + ToUtf8(name);
            }
        }
        return file;
    };
    const auto check = [&](const NewFile& file) -> std::wstring {
        const std::filesystem::path unit = locate(file.name);
        std::error_code error;
        if (file.kind != unit::Kind::Header && taken.units.contains(Lower(unit.filename().wstring()))) {
            return L"The project already has a unit of this name.";
        }
        if (!std::filesystem::is_directory(unit.parent_path(), error)) {
            return L"The folder " + unit.parent_path().wstring() + L" does not exist.";
        }
        if (const std::wstring other = present(file.kind, unit); !other.empty()) {
            return other + L" already exists.";
        }
        if (unit::HasForm(file.kind) && taken.forms.contains(FromUtf8(file.className.substr(1)))) {
            return L"The project already has a form of this name.";
        }
        return {};
    };
    const std::optional<NewFile> wanted = AskForNewFile(hwnd_, kind, path.filename().wstring(), suggest, check);
    project = tree_.SelectedProject(); // the content may be another one after the dialog
    if (!wanted || !project || !SamePath(project->path, path)) {
        return;
    }

    std::string classGroup = "System.Classes.TPersistent";
    for (const PropertySection& section : project->sections) {
        for (const Property& property : section.properties) {
            if (property.name == L"FrameworkType" && property.value != L"None") {
                classGroup = property.value == L"FMX" ? "Fmx.Controls.TControl" : "Vcl.Controls.TControl";
            }
        }
    }
    const std::filesystem::path main = MainSource(*project);
    std::vector<unit::File> files;
    std::filesystem::path source;
    const bool changed = Edit(path, project->hash, [&](const std::string& text) {
        files  = unit::Create(wanted->kind, locate(wanted->name), wanted->className, classGroup);
        source = files.front().path;
        return ProjectEdit::AddFiles(text, path, {source}, folder,
                                     [&files](const std::filesystem::path& file, std::string& bytes) {
            const auto it = std::ranges::find_if(files, [&file](const unit::File& other) { return SamePath(other.path, file); });
            if (it != files.end()) {
                bytes = it->bytes;
            }
            return it != files.end();
        });
    }, [&] {
        std::vector<EditedFiles::Edit> edits;
        for (const unit::File& file : files) {
            edits.push_back({file.path, std::nullopt, file.bytes});
        }
        if (unit::HasForm(wanted->kind)) {
            if (main.empty()) {
                throw xml::Error(L"The main source of the project, which needs a USEFORM for the form, was not found.");
            }
            std::ranges::move(EditMainSource(main, [&](const std::string& text) {
                return unit::AddUseForm(text, directory, source, wanted->className.substr(1),
                                        unit::DesignClass(files[1].bytes, wanted->className));
            }), std::back_inserter(edits));
        }
        return edits;
    });
    if (changed) {
        ShowEdited(path);
        tree_.SelectFile(source);
        SetStatus(L"Added " + source.filename().wstring() + L" to " + path.filename().wstring() +
                  L". Save (Ctrl+S) creates the files.");
    }
}

/// Adds a virtual folder below the selected one, otherwise at the top.
void MainWindow::AddFolder()
{
    const Project* project = view_.filesystem ? nullptr : tree_.SelectedProject();
    if (!project || !project->error.empty()) {
        return;
    }
    const std::filesystem::path path = project->path;
    const VirtualFolder* above = tree_.SelectedFolder();
    const std::wstring parent = above ? above->id : std::wstring();
    const std::wstring title = L"New Virtual Folder in " + (above ? above->name : path.filename().wstring());
    const std::optional<std::wstring> name = AskForFolder(hwnd_, title, {}, FolderCheck(*project, above, {}));
    project = tree_.SelectedProject(); // the content may be another one after the dialog
    if (!name || !project || !SamePath(project->path, path)) {
        return;
    }
    GUID guid{};
    wchar_t id[40]{};
    if (FAILED(CoCreateGuid(&guid)) || StringFromGUID2(guid, id, ARRAYSIZE(id)) == 0) {
        return;
    }
    if (Edit(path, project->hash,
             [&](const std::string& text) { return ProjectEdit::AddFolder(text, parent, id, *name); })) {
        ShowEdited(path);
        tree_.SelectFolder(id);
        SetStatus(L"Added the folder " + *name + L" to " + path.filename().wstring());
    }
}

void MainWindow::RenameFolder()
{
    if (view_.filesystem || !tree_.FolderNodeSelected()) {
        return;
    }
    const Project* project = tree_.SelectedProject();
    const std::filesystem::path path = project->path;
    const std::wstring id = tree_.SelectedFolder()->id;
    const std::optional<std::wstring> name =
        AskForFolder(hwnd_, L"Rename Virtual Folder", std::wstring(tree_.SelectedFolder()->name),
                     FolderCheck(*project, FolderAbove(project->folders, id), id));
    project = tree_.SelectedProject(); // the content may be another one after the dialog
    if (!name || !project || !SamePath(project->path, path)) {
        return;
    }
    if (Edit(path, project->hash, [&](const std::string& text) { return ProjectEdit::RenameFolder(text, id, *name); })) {
        ShowEdited(path);
        tree_.SelectFolder(id);
    }
}

bool MainWindow::CanMoveSelected() const
{
    const Project* project = view_.filesystem ? nullptr : tree_.SelectedProject();
    const SourceFile* source = tree_.SelectedSource();
    return project && source && !source->items.empty() && !project->folders.empty() &&
           std::ranges::any_of(project->files, [source](const SourceFile& file) { return &file == source; });
}

/// The folders of the project, those within others indented, with a mark at the one of the selected file.
void MainWindow::FillMoveMenu(HMENU menu)
{
    while (GetMenuItemCount(menu) > 0) {
        DeleteMenu(menu, 0, MF_BYPOSITION);
    }
    moveTargets_.clear();
    const bool possible = CanMoveSelected();
    const std::wstring present = possible ? tree_.SelectedSource()->folder : std::wstring();
    AppendMenuW(menu, MF_STRING | (possible ? 0u : MF_GRAYED) | (possible && present.empty() ? MF_CHECKED : 0u),
                IDM_MOVE_OUT, L"(&none)");
    if (!possible) {
        return;
    }
    const auto append = [&](const auto& self, const std::vector<VirtualFolder>& folders, size_t depth) -> void {
        for (const VirtualFolder& folder : folders) {
            const UINT id = IDM_MOVE_FIRST + static_cast<UINT>(moveTargets_.size());
            if (id > IDM_MOVE_LAST) {
                return;
            }
            moveTargets_.push_back(folder.id);
            AppendMenuW(menu, MF_STRING | (EqualNoCase(folder.id, present) ? MF_CHECKED : 0u), id,
                        (std::wstring(depth * 4, L' ') + MenuText(folder.name)).c_str());
            self(self, folder.children, depth + 1);
        }
    };
    append(append, tree_.SelectedProject()->folders, 0);
}

/// Those of the project that the tools are for.
void MainWindow::FillActiveMenus()
{
    const Project* project = ToolProject();
    configurations_.clear();
    platforms_.clear();
    if (project) {
        const auto name = [](const std::wstring* own) { return *own; };
        std::ranges::transform(ConfigurationNames(*project), std::back_inserter(configurations_), name);
        std::ranges::transform(PlatformNames(*project), std::back_inserter(platforms_), name);
    }
    const auto fill = [](HMENU menu, UINT first, std::vector<std::wstring>& names, const std::wstring& active, auto textOf) {
        while (DeleteMenu(menu, 0, MF_BYPOSITION)) {
        }
        names.resize(std::min<size_t>(names.size(), IDM_PLATFORM_FIRST - IDM_CONFIGURATION_FIRST - 1));
        for (size_t i = 0; i < names.size(); ++i) {
            AppendMenuW(menu, MF_STRING, first + i, MenuText(textOf(names[i])).c_str());
            if (EqualNoCase(names[i], active)) {
                CheckMenuRadioItem(menu, first, first + static_cast<UINT>(i), first + static_cast<UINT>(i), MF_BYCOMMAND);
            }
        }
        if (names.empty()) {
            AppendMenuW(menu, MF_STRING | MF_GRAYED, first, L"(none)");
        }
    };
    fill(configurationMenu_, IDM_CONFIGURATION_FIRST, configurations_, project ? project->activeConfiguration : std::wstring(),
         [](const std::wstring& name) { return name; });
    fill(platformMenu_, IDM_PLATFORM_FIRST, platforms_, project ? project->activePlatform : std::wstring(), PlatformDisplayName);
}

/// Those in which the selected configuration or platform is not active yet: the one it belongs to, or of a group all
/// that have it.
std::vector<const Project*> MainWindow::ProjectsToActivate() const
{
    std::vector<const Project*> projects;
    if (view_.filesystem) {
        return projects;
    }
    const Project* selected = tree_.SelectedProject();
    const std::wstring* configuration = tree_.SelectedConfiguration();
    const std::wstring* platform = tree_.SelectedPlatform();
    for (const Project& project : tree_.Content().projects) {
        if ((!selected || selected == &project) &&
            ((configuration && !EqualNoCase(*configuration, project.activeConfiguration) &&
              FindName(ConfigurationNames(project), *configuration)) ||
             (platform && !EqualNoCase(*platform, project.activePlatform) && FindName(PlatformNames(project), *platform)))) {
            projects.push_back(&project);
        }
    }
    return projects;
}

/// The number of projects that do not have the configuration or the platform that is selected for the group; 0 if it is
/// that of a project.
size_t MainWindow::ProjectsWithoutSelectedLevel() const
{
    const std::wstring* configuration = tree_.SelectedConfiguration();
    const std::wstring* platform = tree_.SelectedPlatform();
    if (view_.filesystem || tree_.SelectedProject() || (!configuration && !platform)) {
        return 0;
    }
    return static_cast<size_t>(std::ranges::count_if(tree_.Content().projects, [&](const Project& project) {
        return project.error.empty() && !(configuration ? FindName(ConfigurationNames(project), *configuration)
                                                        : FindName(PlatformNames(project), *platform));
    }));
}

/// For a group it is possible as long as not all projects use the same, even if there is none left to switch.
void MainWindow::ActivateSelectedLevel()
{
    const std::vector<const Project*> projects = ProjectsToActivate();
    if (!projects.empty()) {
        Activate(projects, tree_.SelectedConfiguration(), tree_.SelectedPlatform());
    } else if (const size_t without = ProjectsWithoutSelectedLevel(); without > 0) {
        SetStatus(std::format(L"{} is active already in all projects that have it; missing in {}", tree_.SelectedText(), without));
    }
}

/// Changes what is active in projects for this program. The projects themselves stay as they are, since they are in the
/// version control: the choice is in the file next to each.
void MainWindow::Activate(const std::vector<const Project*>& projects, const std::wstring* configuration,
                          const std::wstring* platform)
{
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    const bool whole = !tree_.SelectedProject() && projects.size() > 1;
    const std::wstring target = configuration ? *configuration : PlatformDisplayName(*platform); // the names can be in the tree
    std::vector<std::filesystem::path> files;
    std::wstring unwritten;
    size_t failed = 0;
    for (const Project* project : projects) {
        // As the project writes it; the one that it names needs no entry.
        const auto chosen = [](const std::vector<const std::wstring*>& names, const std::wstring* name, const std::wstring& own) {
            const std::wstring* present = name ? FindName(names, *name) : nullptr;
            return present && !EqualNoCase(*present, own) ? *present : std::wstring();
        };
        const std::filesystem::path file = EditorFile(project->path);
        const std::wstring error = ChangeToolFile(file, [&](ToolFile& content) {
            if (configuration) {
                content.configuration = chosen(ConfigurationNames(*project), configuration, project->ownConfiguration);
            }
            if (platform) {
                content.platform = chosen(PlatformNames(*project), platform, project->ownPlatform);
            }
        });
        if (!error.empty()) {
            if (failed++ == 0) {
                unwritten = L"Cannot change " + file.wstring() + L"\n\n" + error;
            }
            continue;
        }
        files.push_back(project->path);
    }
    const ReadAgain read = ReadProjectsAgain(files); // the projects are other ones now
    std::wstring status  = read.error;
    if (read.count > 0 && status.empty()) {
        if (whole) {
            status = std::format(L"Switched {} projects to {}", read.count, target);
            if (const size_t without = ProjectsWithoutSelectedLevel(); without > 0) {
                status += std::format(L"; missing in {}", without);
            }
        } else {
            const auto changed = std::ranges::find_if(tree_.Content().projects, [&files](const Project& project) {
                return SamePath(project.path, files.front());
            });
            status = changed->path.filename().wstring() + L": " + changed->activeConfiguration + L", " +
                     PlatformDisplayName(changed->activePlatform) + L" is active for the tools and the options";
        }
    }
    SetCursor(previous);
    if (!status.empty()) {
        SetStatus(status);
    }
    if (failed > 0) {
        if (failed > 1) {
            unwritten += std::format(L"\n\nThe same goes for {} more.", failed - 1);
        }
        MessageBoxW(hwnd_, unwritten.c_str(), kTitle, MB_OK | MB_ICONERROR);
    }
}

// --- Tools ---

/// Reads the list each time, since another instance may have changed it.
/// Reads the tools for the present project, and shows them in the toolbar if they are others than before.
///
/// @param again  Also if the project is the same. Otherwise a change from outside shows when the menu opens.
void MainWindow::UpdateTools(bool again)
{
    const Project* project = ToolProject();
    std::wstring of = project ? project->path.native() + L"|" + project->activeConfiguration + L"|" + project->activePlatform : L"|";
    if (!again && of == toolsOf_) {
        return;
    }
    toolsOf_ = std::move(of);
    std::vector<Tool> tools = LoadTools(project);
    tools.resize(std::min(tools.size(), Settings::kMaxTools));
    std::optional<tools::Values> present; // most tools need none of them for the icon
    const tools::Values values = [&](const std::wstring& name) {
        if (!present) {
            present = ToolValues();
        }
        return (*present)(name);
    };
    std::vector<std::vector<std::wstring>> places;
    std::ranges::transform(tools, std::back_inserter(places), [&](const Tool& tool) { return tools::IconPlaces(tool, values); });
    if (tools == tools_ && places == toolIconPlaces_) {
        return;
    }
    tools_          = std::move(tools);
    toolIconPlaces_ = std::move(places);
    UpdateToolIcons();
    FillToolButtons();
}

/// For the current DPI.
void MainWindow::UpdateToolIcons()
{
    const int size  = Scale(16);
    const int count = static_cast<int>(tools_.size());
    const HIMAGELIST icons = ImageList_Create(size, size, ILC_COLOR32, std::max(count, 1), 0);
    std::vector<HBITMAP> bitmaps;
    for (int i = 0; i < count; ++i) {
        const HICON icon = LoadToolIcon(toolIconPlaces_[static_cast<size_t>(i)], size);
        ImageList_AddIcon(icons, icon);
        DestroyIcon(icon);
        bitmaps.push_back(CreateIconBitmap(icons, {static_cast<Icon>(i)}));
    }
    SetToolbarIcons(icons);
    if (toolIcons_) {
        ImageList_Destroy(toolIcons_);
    }
    toolIcons_ = icons;
    std::ranges::for_each(toolBitmaps_, DeleteObject); // a menu with them is filled again before it opens
    toolBitmaps_ = std::move(bitmaps);
}

void MainWindow::FillToolsMenu(HMENU menu)
{
    while (DeleteMenu(menu, 0, MF_BYPOSITION)) {
    }
    UpdateTools(true);
    for (size_t i = 0; i < tools_.size(); ++i) {
        if (i > 0 && tools_[i].ofProject && !tools_[i - 1].ofProject) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
        const std::wstring text = (i < 9 ? std::format(L"&{} ", i + 1) : i == 9 ? L"1&0 " : L"") + MenuText(tools_[i].name);
        AppendMenuW(menu, MF_STRING, IDM_TOOL_FIRST + i, text.c_str());
        SetMenuPicture(menu, static_cast<UINT>(IDM_TOOL_FIRST + i), toolBitmaps_[i]);
    }
    if (!tools_.empty()) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(menu, MF_STRING, IDM_TOOLS_CONFIGURE, L"&Configure Tools...");
}

void MainWindow::ConfigureTools()
{
    const HWND owner = GetLastActivePopup(hwnd_); // the settings page, if the command comes from there
    const Project* project = ToolProject();
    const std::filesystem::path path = project ? project->path : std::filesystem::path();
    const std::vector<Tool> present = LoadTools(project);
    const auto changed = EditTools(owner, present, path, ToolValues());
    if (!changed || *changed == present) {
        return;
    }
    std::vector<Tool> general;
    std::vector<Tool> own;
    for (const Tool& tool : *changed) {
        (tool.ofProject ? own : general).push_back(tool);
    }
    std::wstring error = Settings::SaveTools(general);
    if (error.empty() && !path.empty()) {
        error = ChangeToolFile(EditorFile(path), [&own](ToolFile& file) { file.tools = own; });
    }
    if (!error.empty()) {
        MessageBoxW(owner, (L"Cannot save the tools\n\n" + error).c_str(), kTitle, MB_OK | MB_ICONERROR);
    }
    UpdateTools(true);
}

void MainWindow::ConfigureOutputColors()
{
    const HWND owner = GetLastActivePopup(hwnd_); // the settings page, if the command comes from there
    const auto changed = EditOutputColors(owner, output_.Colors());
    if (!changed || *changed == output_.Colors()) {
        return;
    }
    output_.SetColors(*changed);
    if (const std::wstring error = Settings::SaveOutputColors(*changed); !error.empty()) {
        MessageBoxW(owner, (L"Cannot save the colors\n\n" + error).c_str(), kTitle, MB_OK | MB_ICONERROR);
    }
}

void MainWindow::RunTool(const Tool& tool)
{
    if (tool.saveFirst && (Typed() || !edited_.Modified().empty()) && !Save()) {
        return;
    }
    std::wstring error;
    try {
        error = tools::Start(hwnd_, tools::Prepare(tool, ToolValues()));
    } catch (const std::wstring& reason) {
        error = reason;
    }
    if (error.empty()) {
        SetStatus(L"Started " + tool.name);
    } else {
        MessageBoxW(hwnd_, (L"Cannot start \"" + tool.name + L"\"\n\n" + error).c_str(), kTitle, MB_OK | MB_ICONERROR);
    }
}

/// What the debugger of C++Builder would start, but without a debugger. Nothing is built or saved before; the options
/// count as they are shown.
void MainWindow::RunProject()
{
    const Project* project = StartProject();
    if (!project || project->program.empty()) {
        return;
    }
    std::wstring name = project->program.filename().wstring();
    std::wstring error;
    try {
        const tools::Call call = tools::PrepareRun(*project, EvaluatedProperties(*project));
        name  = std::filesystem::path(call.program).filename().wstring();
        HANDLE process = nullptr;
        error = tools::Start(hwnd_, call, &process);
        if (process) {
            programs_.Add(name, process);
            SetTimer(hwnd_, kProgramsTimer, kProgramsInterval, nullptr);
            UpdateEndCommand();
        }
        if (error.empty()) {
            SetStatus(L"Started " + name + (call.parameters.empty() ? L"" : L" " + call.parameters));
        }
    } catch (const std::wstring& reason) {
        error = reason;
    }
    if (!error.empty()) {
        MessageBoxW(hwnd_, (L"Cannot run \"" + name + L"\"\n\n" + error).c_str(), kTitle, MB_OK | MB_ICONERROR);
    }
}

/// The first time it asks the programs to close, the second time it ends them by force.
void MainWindow::EndPrograms()
{
    const StartedPrograms::Result result = programs_.End();
    std::wstring text;
    const auto add = [&text](const std::vector<std::wstring>& names, const wchar_t* what) {
        if (!names.empty()) {
            text += (text.empty() ? L"" : L". ") + JoinNames(names) + what;
        }
    };
    add(result.forced, L" ended by force");
    add(result.asked, L" asked to close");
    add(result.silent, L" cannot be asked to close, as there is no window that takes it");
    if (!result.asked.empty() || !result.silent.empty()) {
        text += L" (Ctrl+F2 again ends by force)";
    }
    if (!text.empty()) {
        SetStatus(text);
    }
    UpdateEndCommand();
    if (!result.error.empty()) {
        MessageBoxW(hwnd_, (L"Cannot end " + result.error).c_str(), kTitle, MB_OK | MB_ICONERROR);
    }
}

void MainWindow::CheckPrograms()
{
    const bool asked = !programs_.Asked().empty();
    const std::vector<std::wstring> ended = programs_.TakeEnded();
    if (asked && !ended.empty()) {
        SetStatus(JoinNames(ended) + (ended.size() == 1 ? L" has ended" : L" have ended"));
    }
    if (programs_.Running().empty()) {
        KillTimer(hwnd_, kProgramsTimer);
    }
    UpdateEndCommand();
}

/// The text tells what the command would do now, also as the tooltip of the button.
void MainWindow::UpdateEndCommand()
{
    const std::vector<std::wstring> running = programs_.Running();
    const std::vector<std::wstring> asked   = programs_.Asked();
    const std::vector<std::wstring>& names  = asked.empty() ? running : asked;
    std::wstring text = L"Close Started Programs";
    if (!names.empty()) {
        text = (asked.empty() ? L"Close " : L"End by Force ") +
               (names.size() == 1 ? L"\"" + MenuText(names.front()) + L"\"" : std::format(L"{} Started Programs", names.size()));
    }
    text += L"\tCtrl+F2";
    if (text == endText_) { // the timer comes here often
        return;
    }
    endText_ = text;
    SetMenuText(GetMenu(hwnd_), IDM_PROGRAMS_END, text.c_str());
    EnableMenuItem(GetMenu(hwnd_), IDM_PROGRAMS_END, MF_BYCOMMAND | (running.empty() ? MF_GRAYED : MF_ENABLED));
    EnableButton(IDM_PROGRAMS_END, !running.empty());
}

/// Run and the commands for building. Their texts name the file, as that can be one of the active project instead of the
/// selected one.
void MainWindow::UpdateRunCommands()
{
    const Project* started = StartProject();
    const bool possible = started && !started->program.empty();
    const std::wstring name = possible ? L" \"" + MenuText(started->program.filename().wstring()) + L"\"" : std::wstring();
    SetMenuText(GetMenu(hwnd_), IDM_PROJECT_RUN, (L"R&un" + name + L"\tF9").c_str());
    EnableMenuItem(GetMenu(hwnd_), IDM_PROJECT_RUN, MF_BYCOMMAND | (possible ? MF_ENABLED : MF_GRAYED));
    EnableButton(IDM_PROJECT_RUN, possible);
    UpdateEndCommand();
    UpdateDebugCommands();
    UpdateLists();
    UpdateTools(false);

    const bool busy = generator_.Running() || build_ || !building_.empty();
    const std::filesystem::path& group = tree_.Content().path;
    const std::filesystem::path& own = started ? started->path : group;
    const auto update = [&](int id, const wchar_t* action, bool ofGroup, const wchar_t* keys) {
        const Project* target = BuildProject(ofGroup);
        std::wstring text = action + std::wstring(ofGroup ? L" all Projects" : L" Project");
        if (target) {
            const std::wstring name = MenuText((ofGroup ? group : own).filename().wstring());
            text = std::format(L"{} ({}, {})", ofGroup ? text + L" from '" + name + L"'" : action + (L" \"" + name + L"\""),
                               MenuText(target->activeConfiguration), PlatformDisplayName(target->activePlatform));
        }
        SetMenuText(GetMenu(hwnd_), static_cast<UINT>(id), (text + keys).c_str());
        EnableMenuItem(GetMenu(hwnd_), static_cast<UINT>(id), MF_BYCOMMAND | (target && !busy ? MF_ENABLED : MF_GRAYED));
        EnableButton(id, target && !busy);
    };
    update(IDM_BUILD_GROUP, L"Build", true, L"\tCtrl+Shift+F9");
    update(IDM_REBUILD_GROUP, L"Rebuild", true, L"");
    update(IDM_CLEAN_GROUP, L"Clean", true, L"");
    update(IDM_BUILD_PROJECT, L"Build", false, L"\tCtrl+F9");
    update(IDM_REBUILD_PROJECT, L"Rebuild", false, L"\tShift+F9");
    update(IDM_CLEAN_PROJECT, L"Clean", false, L"");
    EnableMenuItem(GetMenu(hwnd_), IDM_BUILD_STOP, MF_BYCOMMAND | (building_.empty() ? MF_GRAYED : MF_ENABLED));
}

/// The one of the selected node, in the explorer that of the file shown. Otherwise the active one.
const Project* MainWindow::ToolProject() const
{
    const ProjectGroup& group = tree_.Content();
    if (!view_.filesystem) {
        return StartProject();
    }
    if (editor_->file.Visible()) {
        const auto shown = [this](const SourceFile& file) { return EqualNoCase(file.path, editor_->file.Path()); };
        for (const Project& project : group.projects) {
            if (EqualNoCase(project.path.native(), editor_->file.Path()) ||
                std::ranges::any_of(project.files, [&shown](const SourceFile& file) {
                    return shown(file) || std::ranges::any_of(file.members, shown);
                })) {
                return &project;
            }
        }
    }
    return ActiveProject();
}

/// None if the text has errors. The tree names the error.
std::vector<Property> MainWindow::EvaluatedProperties(const Project& project) const
{
    std::string text;
    try {
        if (ReadSource(project.path, text)) {
            return EvaluateProject(project, text, [this](const std::filesystem::path& path) { return edited_.Text(path); });
        }
    } catch (const xml::Error&) {
    }
    return {};
}

/// What the placeholders stand for now.
tools::Values MainWindow::ToolValues() const
{
    const ProjectGroup& group  = tree_.Content();
    const Project* project     = ToolProject();
    const std::filesystem::path file = editor_->file.Path();
    std::vector<Property> values;
    const auto add = [&values](const wchar_t* name, std::wstring value) { values.push_back({name, std::move(value)}); };
    const auto addPath = [&add](const std::wstring& name, const std::filesystem::path& path) {
        add(name.c_str(), path.wstring());
        add((name + L"Dir").c_str(), path.parent_path().wstring());
        add((name + L"Name").c_str(), path.stem().wstring());
    };
    addPath(L"Group", group.kind == ProjectGroup::Kind::File ? group.path : std::filesystem::path());
    addPath(L"Project", project ? project->path : std::filesystem::path());
    addPath(L"File", file);
    add(L"FileExt", file.extension().wstring());

    std::optional<std::pair<size_t, size_t>> place;
    if (Designing()) {
        if (const std::optional<TextPosition> position = editor_->designer.SelectedPosition()) {
            place = {position->line + 1, position->column + 1};
        }
    } else if (editor_->file.HasText()) {
        place = editor_->file.CaretPlace();
        add(L"Selection", editor_->file.SelectedText());
    }
    add(L"Selection", {}); // the first one of a name counts
    add(L"Line", file.empty() ? std::wstring() : std::to_wstring(place ? place->first : 1));
    add(L"Column", file.empty() ? std::wstring() : std::to_wstring(place ? place->second : 1));

    std::vector<Property> properties = project ? EvaluatedProperties(*project) : std::vector<Property>();
    const auto property = [&properties](const std::wstring& name) {
        const auto found = std::ranges::find_if(properties, [&name](const Property& other) { return EqualNoCase(other.name, name); });
        return found == properties.end() ? std::optional<std::wstring>() : found->value;
    };
    add(L"Config", project ? project->activeConfiguration : std::wstring());
    add(L"Platform", project ? property(L"Platform").value_or(project->activePlatform) : std::wstring());
    add(L"DebuggerArgs", DebuggerText(property(L"Debugger_RunParams").value_or(L"")));
    add(L"DebuggerHost", property(L"Debugger_HostApplication").value_or(L""));
    add(L"DebuggerDir", property(L"Debugger_CWD").value_or(L""));
    add(L"Target", project ? TargetPath(*project, properties).wstring() : std::wstring());

    std::ranges::move(properties, std::back_inserter(values));
    return [values = std::move(values)](const std::wstring& name) -> std::optional<std::wstring> {
        const auto found = std::ranges::find_if(values, [&name](const Property& value) { return EqualNoCase(value.name, name); });
        return found == values.end() ? std::nullopt : std::optional(found->value);
    };
}

/// The selected file, with an empty ID out of all folders. On the disk it stays where it is.
void MainWindow::MoveToFolder(const std::wstring& id)
{
    if (!CanMoveSelected()) {
        return;
    }
    const std::filesystem::path path = tree_.SelectedProject()->path;
    const SourceFile& source = *tree_.SelectedSource();
    const std::filesystem::path file = source.path;
    const std::vector<size_t> items = source.items; // C++Builder does not put the form in as well
    if (Edit(path, tree_.SelectedProject()->hash,
             [&](const std::string& text) { return ProjectEdit::MoveToFolder(text, items, id); })) {
        ShowEdited(path);
        tree_.SelectFile(file);
    }
}

// --- Dragging a file of the tree into a virtual folder ---

void MainWindow::StartDrop(const NMTREEVIEWW& drag)
{
    TreeView_SelectItem(tree_.Handle(), drag.itemNew.hItem);
    FinishEditing(); // may build the tree again
    if (CanMoveSelected()) {
        dropping_ = true;
        SendMessageW(TreeView_GetToolTips(tree_.Handle()), TTM_ACTIVATE, FALSE, 0);
        SetCapture(hwnd_);
        SetTimer(hwnd_, kDropTimer, kDropInterval, nullptr);
    }
}

/// The folder at a point of the window, unless the selected file is in it already.
std::optional<ProjectTree::DropPlace> MainWindow::DropPlaceAt(POINT point) const
{
    MapWindowPoints(hwnd_, tree_.Handle(), &point, 1);
    RECT client{};
    GetClientRect(tree_.Handle(), &client);
    if (!PtInRect(&client, point) || !CanMoveSelected()) {
        return std::nullopt;
    }
    auto place = tree_.DropPlaceAt(point);
    return place && !EqualNoCase(place->folder, tree_.SelectedSource()->folder) ? place : std::nullopt;
}

void MainWindow::DragFile(POINT point)
{
    const auto place = DropPlaceAt(point);
    tree_.ShowDropTarget(place ? place->item : nullptr);
    SetCursor(LoadCursorW(nullptr, place ? IDC_ARROW : IDC_NO));
}

/// Near the edges the tree scrolls, and a closed node opens after a while.
void MainWindow::ScrollTree()
{
    const HWND tree = tree_.Handle();
    POINT point{};
    GetCursorPos(&point);
    ScreenToClient(tree, &point);
    RECT client{};
    GetClientRect(tree, &client);
    const int edge = TreeView_GetItemHeight(tree) / 2; // the other half is for dropping on the first line
    if (point.x >= 0 && point.x < client.right) {
        if (point.y < edge) {
            SendMessageW(tree, WM_VSCROLL, SB_LINEUP, 0);
        } else if (point.y >= client.bottom - edge) {
            SendMessageW(tree, WM_VSCROLL, SB_LINEDOWN, 0);
        }
    }
    TVHITTESTINFO hit{point};
    const HTREEITEM item = TreeView_HitTest(tree, &hit);
    if (item != dropHover_) {
        dropHover_ = item;
        dropHoverStart_ = GetTickCount64();
    } else if (item && GetTickCount64() - dropHoverStart_ >= kDropExpandDelay &&
               !(TreeView_GetItemState(tree, item, TVIS_EXPANDED) & TVIS_EXPANDED)) {
        TreeView_Expand(tree, item, TVE_EXPAND);
        dropHoverStart_ = GetTickCount64();
    }
    MapWindowPoints(tree, hwnd_, &point, 1);
    DragFile(point); // another node may be there now
}

/// After the mouse is released or belongs to another window.
void MainWindow::FinishDrop()
{
    if (std::exchange(dropping_, false)) {
        KillTimer(hwnd_, kDropTimer);
        tree_.ShowDropTarget(nullptr);
        SendMessageW(TreeView_GetToolTips(tree_.Handle()), TTM_ACTIVATE, TRUE, 0);
        dropHover_ = nullptr;
    }
}

/// Empty if the project has none that can be read.
std::filesystem::path MainWindow::MainSource(const Project& project) const
{
    std::error_code error;
    for (const SourceFile& file : project.files) {
        if (file.mainSource && EqualNoCase(std::filesystem::path(file.path).extension().native(), L".cpp") &&
            std::filesystem::exists(file.path, error)) {
            return file.path;
        }
    }
    return {};
}

/// The change to the main source, if it changes at all.
std::vector<EditedFiles::Edit> MainWindow::EditMainSource(
    const std::filesystem::path& file, const std::function<std::string(const std::string&)>& change) const
{
    if (file.empty()) {
        return {};
    }
    std::string before = edited_.Open(file);
    std::string after  = change(before);
    if (after == before) {
        return {};
    }
    return {{file, std::move(before), std::move(after)}};
}

/// Reads a source file, also one that is not saved yet. Returns false if there is none.
bool MainWindow::ReadSource(const std::filesystem::path& file, std::string& bytes) const
{
    if (const std::string* text = edited_.Text(file)) {
        bytes = *text;
        return true;
    }
    std::error_code error;
    if (!std::filesystem::exists(file, error)) {
        return false;
    }
    if (const std::wstring problem = ReadFileBytes(file, bytes); !problem.empty()) {
        throw xml::Error(file.wstring() + L"\n" + problem);
    }
    return true;
}

bool MainWindow::CanCloneSelected() const
{
    const SourceFile* source = view_.filesystem || !tree_.SelectedProject() ? nullptr : tree_.SelectedSource();
    if (!source || source->items.empty() || source->mainSource || source->path.find(L"$(") != std::wstring::npos) {
        return false;
    }
    return EqualNoCase(std::filesystem::path(source->path).extension().native(), L".cpp");
}

/// Makes a copy of the selected unit with other names, in the same folder and project.
void MainWindow::CloneUnit()
{
    if (!CanCloneSelected()) {
        return;
    }
    const std::filesystem::path path = tree_.SelectedProject()->path;
    const std::filesystem::path source = tree_.SelectedSource()->path;
    const auto read = [this](const std::filesystem::path& file, std::string& bytes) { return ReadSource(file, bytes); };
    unit::Unit original;
    try {
        original = unit::Read(source, read);
    } catch (const xml::Error& error) {
        MessageBoxW(hwnd_, (L"Cannot clone " + source.wstring() + L"\n\n" + error.Message()).c_str(), kTitle,
                    MB_OK | MB_ICONERROR);
        return;
    }

    const TakenNames taken = NamesIn(*tree_.SelectedProject());
    const std::optional<unit::Names> names = AskForClone(hwnd_, original, [&](const unit::Names& wanted) -> std::wstring {
        if (taken.units.contains(Lower(wanted.unit))) {
            return L"The project already has a unit of this name.";
        }
        for (const unit::File& file : original.files) {
            const std::filesystem::path copy = source.parent_path() / (wanted.unit + file.path.extension().wstring());
            std::error_code error;
            if (edited_.Text(copy) || std::filesystem::exists(copy, error)) {
                return copy.filename().wstring() + L" already exists in this folder.";
            }
        }
        if (!original.form.empty() && taken.forms.contains(FromUtf8(wanted.Form()))) {
            return L"The project already has a form of this name.";
        }
        return {};
    });
    // The content may be another one after the dialog.
    const Project* project = tree_.SelectedProject();
    const SourceFile* selected = tree_.SelectedSource();
    if (!names || !project || !selected || !SamePath(project->path, path) || !SamePath(selected->path, source)) {
        return;
    }

    const std::filesystem::path copy = source.parent_path() / (names->unit + source.extension().wstring());
    const std::filesystem::path main = MainSource(*project);
    const bool changed = Edit(path, project->hash, [&](const std::string& text) {
        return ProjectEdit::CloneUnit(text, ItemsOf(*selected), original.name, names->unit, FromUtf8(names->Form()));
    }, [&] {
        std::vector<EditedFiles::Edit> edits;
        std::string header;
        for (unit::File& file : unit::Clone(original, *names)) {
            if (EqualNoCase(file.path.extension().native(), L".h")) {
                header = file.bytes;
            }
            edits.push_back({file.path, std::nullopt, std::move(file.bytes)});
        }
        if (!original.form.empty()) {
            if (main.empty()) {
                throw xml::Error(L"The main source of the project, which needs a USEFORM for the form, was not found.");
            }
            std::ranges::move(EditMainSource(main, [&](const std::string& text) {
                return unit::AddUseForm(text, path.parent_path(), copy, names->Form(),
                                        unit::DesignClass(header, names->className), source);
            }), std::back_inserter(edits));
        }
        return edits;
    });
    if (changed) {
        ShowEdited(path);
        tree_.SelectFile(copy);
        SetStatus(L"Cloned " + source.filename().wstring() + L" as " + copy.filename().wstring() +
                  L". Save (Ctrl+S) creates the files.");
    }
}

/// Adds them to the open .groupproj. Returns how many were there already.
size_t MainWindow::AddToGroup(ProjectGroup more)
{
    std::wstring unreadable;
    std::erase_if(more.projects, [&unreadable](const Project& project) {
        if (!project.error.empty()) {
            unreadable += L"\n" + project.path.wstring() + L"\n" + project.error + L"\n";
        }
        return !project.error.empty();
    });
    if (!unreadable.empty()) {
        MessageBoxW(hwnd_, (L"These files could not be read and are not added:\n" + unreadable).c_str(), kTitle,
                    MB_OK | MB_ICONWARNING);
    }
    std::vector<std::filesystem::path> paths;
    std::ranges::transform(more.projects, std::back_inserter(paths), &Project::path);
    const std::filesystem::path group = tree_.Content().path;
    const size_t before = tree_.Content().projects.size();
    if (!paths.empty() && Edit(group, tree_.Content().hash, [&](const std::string& text) {
            return ProjectEdit::AddProjects(text, group, paths);
        })) {
        ShowEdited(group, std::move(more.projects));
    }
    return paths.size() - (tree_.Content().projects.size() - before);
}

bool MainWindow::CanRemoveSelected() const
{
    if (view_.filesystem || !tree_.SelectedProject()) {
        return false;
    }
    if (tree_.FolderNodeSelected()) {
        return true;
    }
    if (const SourceFile* source = tree_.SelectedSource()) {
        if (tree_.SelectedKind() == ProjectTree::Kind::Reference && !tree_.SelectedProject()->package) {
            return true; // it is in the options for the linker
        }
        return !source->items.empty() && !source->mainSource;
    }
    return tree_.ProjectNodeSelected() && tree_.Content().kind != ProjectGroup::Kind::Single;
}

/// The selected file or virtual folder from its project, or the selected project from the group. No file is
/// deleted.
void MainWindow::RemoveSelected()
{
    if (!CanRemoveSelected()) {
        return;
    }
    const std::filesystem::path path = tree_.SelectedProject()->path;
    if (tree_.FolderNodeSelected()) {
        const std::wstring id = tree_.SelectedFolder()->id;
        const std::wstring name = tree_.SelectedFolder()->name;
        if (Edit(path, tree_.SelectedProject()->hash,
                 [&id](const std::string& text) { return ProjectEdit::RemoveFolder(text, id); })) {
            ShowEdited(path);
            SetStatus(L"The folder " + name + L" is removed (Ctrl+Z undoes it). Its files are still in the project.");
        }
        return;
    }
    if (const SourceFile* source = tree_.SelectedSource()) {
        if (tree_.SelectedKind() == ProjectTree::Kind::Reference && source->items.empty()) {
            const std::wstring name = source->name;
            const Project& project = *tree_.SelectedProject();
            if (Edit(path, project.hash, [&](const std::string& text) {
                    return references::Remove(text, project, std::filesystem::path(name).stem().wstring(),
                                              [this](const std::filesystem::path& file) { return edited_.Text(file); });
                })) {
                ShowEdited(path);
                SetStatus(path.filename().wstring() + L" no longer requires " + name + L" (Ctrl+Z undoes it)");
            }
            return;
        }
        const std::vector<size_t> items = ItemsOf(*source);
        const std::wstring name = source->name;
        const std::filesystem::path file = source->path;
        const std::filesystem::path main = MainSource(*tree_.SelectedProject());
        const auto change = [&](const std::string& text) { return ProjectEdit::RemoveElements(text, items); };
        if (Edit(path, tree_.SelectedProject()->hash, change, [&] {
                return EditMainSource(main, [&](const std::string& text) {
                    return unit::RemoveUseForm(text, path.parent_path(), file);
                });
            })) {
            ShowEdited(path);
            SetStatus(name + L" is no longer in the project (Ctrl+Z undoes it). The file itself is kept.");
        }
        return;
    }
    if (tree_.Content().kind == ProjectGroup::Kind::File) {
        const std::filesystem::path group = tree_.Content().path;
        if (Edit(group, tree_.Content().hash,
                 [&](const std::string& text) { return ProjectEdit::RemoveProject(text, group, path); })) {
            ShowEdited(group);
            SetStatus(path.filename().wstring() +
                      L" is no longer in the group (Ctrl+Z undoes it). The project itself is kept.");
        }
        return;
    }
    tree_.Update([&path](ProjectGroup& group) {
        const std::filesystem::path active =
            group.active < group.projects.size() ? group.projects[group.active].path : std::filesystem::path();
        std::erase_if(group.projects, [&path](const Project& project) { return SamePath(project.path, path); });
        const auto found = std::ranges::find_if(group.projects, [&active](const Project& project) { return SamePath(project.path, active); });
        group.active = found == group.projects.end() ? ProjectGroup::kNoActive : static_cast<size_t>(found - group.projects.begin());
        DescribeGroup(group);
    });
    // What a reload reads.
    open_.files.clear();
    std::ranges::transform(tree_.Content().projects, std::back_inserter(open_.files), &Project::path);
    if (open_.files.empty()) {
        CloseFile();
        return;
    }
    UpdateSummary();
    SetStatus(summary_);
    UpdateState();
}

bool MainWindow::CanActivateSelected() const
{
    const ProjectGroup& group = tree_.Content();
    const Project* project = view_.filesystem ? nullptr : tree_.SelectedProject();
    return project && group.kind == ProjectGroup::Kind::File &&
           (group.active >= group.projects.size() || project != &group.projects[group.active]);
}

/// Makes the project of the selected node the active one of the group. The group itself does not change, as C++Builder
/// keeps that in a file for the user.
void MainWindow::ActivateSelected()
{
    if (!CanActivateSelected()) {
        return;
    }
    if (ActivateProject(std::filesystem::path(tree_.SelectedProject()->path))) {
        SetFocus(tree_.Handle()); // where Ctrl+Z is for all files, not only for the one in the editor
    }
}

/// The place of the selected project in the order in which the group is built, from 0 on.
std::optional<size_t> MainWindow::SelectedBuildPlace() const
{
    const ProjectGroup& group = tree_.Content();
    const Project* project = view_.filesystem || !tree_.ProjectNodeSelected() ? nullptr : tree_.SelectedProject();
    if (!project || group.kind != ProjectGroup::Kind::File) {
        return std::nullopt;
    }
    const auto it = std::ranges::find_if(group.projects, [project](const Project& other) { return &other == project; });
    return static_cast<size_t>(it - group.projects.begin());
}

void MainWindow::MoveInBuildOrder(bool sooner)
{
    const std::optional<size_t> place = SelectedBuildPlace();
    std::vector<std::filesystem::path> order;
    std::ranges::transform(tree_.Content().projects, std::back_inserter(order), &Project::path);
    if (!place || (sooner ? *place == 0 : *place + 1 >= order.size())) {
        return;
    }
    const size_t target = sooner ? *place - 1 : *place + 1;
    std::swap(order[*place], order[target]);
    const std::filesystem::path group = tree_.Content().path;
    if (Edit(group, tree_.Content().hash,
             [&](const std::string& text) { return ProjectEdit::OrderProjects(text, group, order); })) {
        ShowEdited(group);
        SetFocus(tree_.Handle()); // where Ctrl+Z is for all files, not only for the one in the editor
        SetStatus(std::format(L"{} is number {} of {} in the build order now (Ctrl+Z undoes it)",
                              order[target].filename().wstring(), target + 1, order.size()));
    }
}

void MainWindow::ChangeBuildOrder()
{
    const std::filesystem::path group = tree_.Content().path;
    const size_t hash = tree_.Content().hash;
    if (view_.filesystem || tree_.Content().kind != ProjectGroup::Kind::File || tree_.Content().projects.size() < 2) {
        return;
    }
    std::vector<std::filesystem::path> present;
    std::vector<std::wstring> lines;
    for (const Project& project : tree_.Content().projects) {
        present.push_back(project.path);
        lines.push_back(ProjectEdit::RelativePath(project.path, group.parent_path()));
    }
    const std::optional<std::vector<size_t>> places =
        AskOrder(hwnd_, L"Build Order", L"The projects of the group, the first one is built first:", lines);
    // The content may be another one after the dialog.
    if (!places || !SamePath(tree_.Content().path, group)) {
        return;
    }
    std::vector<std::filesystem::path> order;
    std::ranges::transform(*places, std::back_inserter(order), [&present](size_t place) { return present[place]; });
    if (Edit(group, hash, [&](const std::string& text) { return ProjectEdit::OrderProjects(text, group, order); })) {
        ShowEdited(group);
        SetFocus(tree_.Handle()); // where Ctrl+Z is for all files, not only for the one in the editor
        SetStatus(L"The build order is changed (Ctrl+Z undoes it)");
    }
}

/// The file of the selected node; empty if it has none, or if only C++Builder knows where it is.
std::filesystem::path MainWindow::SelectedPath() const
{
    const std::filesystem::path path(view_.filesystem ? std::wstring() : tree_.SelectedFile());
    return path.is_absolute() && path.native().find(L"$(") == std::wstring::npos ? path : std::filesystem::path();
}

void MainWindow::ShowSelectedInExplorer()
{
    if (const std::filesystem::path path = SelectedPath(); !path.empty() && !ShowInFileExplorer(path)) {
        SetStatus(path.wstring() + L" is not on the disk");
        MessageBeep(MB_OK);
    }
}

/// Files are relative to their project, a project to its group.
void MainWindow::CopySelectedPath(int id)
{
    const std::filesystem::path path = SelectedPath();
    if (path.empty()) {
        return;
    }
    std::wstring text = id == IDM_COPY_FULL ? path.wstring() : path.filename().wstring();
    if (const Project* project = tree_.SelectedProject(); project && id == IDM_COPY_RELATIVE) {
        if (!tree_.ProjectNodeSelected()) {
            text = ProjectEdit::RelativePath(path, project->path.parent_path());
        } else if (tree_.Content().kind == ProjectGroup::Kind::File) {
            text = ProjectEdit::RelativePath(path, tree_.Content().path.parent_path());
        }
    }
    if (CopyToClipboard(hwnd_, text)) {
        SetStatus(L"Copied " + text);
    }
}

void MainWindow::AddProperty()
{
    std::optional<PropertyFile> owner = SelectedPropertyFile();
    if (!owner) {
        return;
    }
    std::vector<PropertySection> levels = tree_.SelectedSections();
    std::erase_if(levels, [](const PropertySection& section) { return !section.level; });
    if (levels.empty()) {
        return;
    }

    // What other levels and projects set is worth suggesting.
    std::set<std::wstring> names;
    const auto collect = [&names](const std::vector<PropertySection>& sections) {
        for (const PropertySection& section : sections) {
            if (section.level && !section.level->empty()) {
                std::ranges::transform(section.properties, std::inserter(names, names.end()), &Property::name);
            }
        }
    };
    const auto collectBelow = [&](const auto& self, const std::vector<BuildConfiguration>& configurations) -> void {
        for (const BuildConfiguration& configuration : configurations) {
            collect(configuration.sections);
            self(self, configuration.children);
        }
    };
    for (const Project& other : tree_.Content().projects) {
        collect(other.baseSections);
        collectBelow(collectBelow, other.configurations);
        ForEachOptionSet(other, [&names](const OptionSet& set) {
            for (const PropertySection& options : set.options) {
                std::ranges::transform(options.properties, std::inserter(names, names.end()), &Property::name);
            }
        });
    }

    const std::filesystem::path path = owner->path;
    const std::optional<NewProperty> property =
        AskForProperty(hwnd_, tree_.SelectedText(), levels, {names.begin(), names.end()});
    owner = SelectedPropertyFile(); // the content may be another one after the dialog
    if (!property || !owner || !SamePath(owner->path, path)) {
        return;
    }
    if (Edit(path, owner->hash, [this, &path, &property](const std::string& text) {
            return WithBuildEvents(path, text,
                                   ProjectEdit::SetProperty(text, property->level, property->name, property->value));
        })) {
        ShowEdited(path);
    }
    properties_.Select(property->level, property->name);
}

/// The build events of a project are in a second place as well, which has to follow a change on a level.
std::string MainWindow::WithBuildEvents(const std::filesystem::path& file, const std::string& before,
                                        std::string after) const
{
    if (!EqualNoCase(file.extension().native(), L".cbproj")) { // an option set
        return after;
    }
    return ProjectEdit::UpdateBuildEvents(
        file, before, after, [this](const std::filesystem::path& other) { return edited_.Text(other); });
}

/// The options of the selected project, on the level of the selected node if it has one, otherwise on that of the
/// active configuration and platform. "Requires" opens the page about the packages.
void MainWindow::ChangeOptions()
{
    FinishEditing();
    const Project* project = view_.filesystem ? nullptr : tree_.SelectedProject();
    if (!project || !project->error.empty()) {
        return;
    }
    const std::filesystem::path path = project->path;
    const size_t hash = project->hash;
    const auto unsaved = [this](const std::filesystem::path& file) { return edited_.Text(file); };
    const std::filesystem::path mainSource = MainSource(*project);
    const bool linkable = CanLinkWithPackages();
    const bool packages = tree_.SelectedKind() == ProjectTree::Kind::Requires;
    std::optional<options::Editor> editor;
    options::Editor::Level level;
    startcode::Start start;
    try {
        if (std::string source; !mainSource.empty() && ReadSource(mainSource, source)) {
            start = startcode::Read(source);
        }
        editor.emplace(path, edited_.Open(path, hash), unsaved);
        const auto& configurations = editor->Levels().configurations;
        if (configurations.empty()) {
            throw xml::Error(L"The project has no configurations.");
        }
        level = {configurations.front().key, project->activePlatform};
        for (const ProjectLevels::Configuration& configuration : configurations) {
            if (EqualNoCase(configuration.name, project->activeConfiguration)) {
                level.configuration = configuration.key;
            }
        }
        // The first section of a configuration is for all platforms, that of a platform for all configurations.
        if (!tree_.ProjectNodeSelected() && !packages) {
            for (const PropertySection& section : tree_.SelectedSections()) {
                const std::wstring key = section.level.value_or(std::wstring());
                const auto matches = [&](const std::wstring& configuration, const std::wstring& platform) {
                    const options::Editor::Level other{configuration, platform};
                    return !key.empty() && other.Key() == key ? (level = other, true) : false;
                };
                const bool found = std::ranges::any_of(configurations, [&](const auto& configuration) {
                    return matches(configuration.key, {}) ||
                           std::ranges::any_of(editor->Levels().platforms, [&](const auto& platform) {
                               return matches(configuration.key, platform.name);
                           });
                });
                if (found) {
                    break;
                }
            }
        }
    } catch (const xml::Error& error) {
        MessageBoxW(hwnd_, (L"Cannot change " + path.wstring() + L"\n\n" + error.Message()).c_str(), kTitle,
                    MB_OK | MB_ICONERROR);
        return;
    }
    Project built; // only what the evaluation needs
    built.path                = path;
    built.name                = project->name;
    built.package             = project->package;
    built.activeConfiguration = project->activeConfiguration;
    built.activePlatform      = project->activePlatform.empty() ? L"Win32" : project->activePlatform;
    const auto values = [&built, this](const std::wstring& configuration, const std::wstring& platform) {
        Project chosen = built;
        chosen.activeConfiguration = configuration.empty() ? built.activeConfiguration : configuration;
        chosen.activePlatform      = platform.empty() ? built.activePlatform : platform;
        return events::Values(chosen, EvaluatedProperties(chosen));
    };
    const std::optional<ProjectOptions> changed =
        EditOptions(hwnd_, path, mainSource, {std::move(*editor), start}, level, values,
                    packages && linkable ? OptionsPage::RuntimePackages : OptionsPage::First);
    if (!changed) {
        return;
    }
    const auto write = [&changed](const std::string& text) { return startcode::Write(text, changed->start); };
    const std::filesystem::path source = changed->start == start ? std::filesystem::path() : mainSource;
    if (changed->editor.Changed()) {
        if (!Edit(path, hash, [&](const std::string& text) {
                      options::Editor complete = changed->editor;
                      if (linkable) {
                          references::CompleteLists(complete, options::Editor(path, text, unsaved));
                      }
                      return complete.Apply(text, unsaved);
                  },
                  [&] { return EditMainSource(source, write); })) {
            return;
        }
        ShowEdited(path);
    } else if (!source.empty() && Edit(source, std::nullopt, write)) {
        MarkModified();
        UpdateState();
    } else {
        return;
    }
    SetFocus(tree_.Handle()); // where Ctrl+Z is for all files, not only for the one in the editor
    SetStatus(L"The options of " + path.filename().wstring() + L" are changed (Ctrl+Z undoes it)");
}

void MainWindow::RemoveProperty()
{
    const std::optional<PropertyFile> owner = SelectedPropertyFile();
    const Property* property = properties_.Removable();
    if (!owner || !property) {
        return;
    }
    const std::filesystem::path path = owner->path;
    const std::wstring name = property->name;
    if (Edit(path, owner->hash, [this, &path, position = property->position](const std::string& text) {
            return WithBuildEvents(path, text, ProjectEdit::RemoveElements(text, {position}));
        })) {
        ShowEdited(path);
        SetStatus(name + L" is no longer set on this level (Ctrl+Z undoes it)");
    }
}
