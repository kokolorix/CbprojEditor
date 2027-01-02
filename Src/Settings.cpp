#include "Settings.h"

#include <shlobj.h>

#include <algorithm>
#include <cstdlib>
#include <cwchar>
#include <sstream>
#include <string>
#include <utility>

#include "ClaudeClient.h"
#include "FileView.h"
#include "FormDesigner.h"
#include "Project.h"
#include "ToolFile.h"
#include "Xml.h"

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")

namespace {

constexpr wchar_t kWindow[] = L"Window";
constexpr wchar_t kView[]   = L"View";
constexpr wchar_t kRecent[] = L"Recent";
constexpr wchar_t kFloatingFiles[] = L"FloatingFiles";
constexpr wchar_t kWorkingFolders[] = L"WorkingFolders"; ///< Each entry is the folder, "|" and the group.
constexpr wchar_t kExplorer[] = L"Explorer";
constexpr wchar_t kClaude[] = L"Claude";
constexpr wchar_t kBackup[] = L"Backup";
constexpr wchar_t kBackupFolder[] = L"P:\\Sachen\\Settings\\CbprojEditor"; ///< Beside that of WinAlign.
constexpr size_t kMaxRoots      = 50;
constexpr int kMinWindowWidth  = 200;
constexpr int kMinWindowHeight = 150;
constexpr int kMaxPaneWidth    = 5000;

std::wstring Read(const wchar_t* section, const wchar_t* key)
{
    std::wstring value(512, L'\0');
    for (;;) {
        const DWORD length = GetPrivateProfileStringW(section, key, L"", value.data(),
                                                      static_cast<DWORD>(value.size()), Settings::File().c_str());
        if (length + 1 < value.size() || value.size() > 0xFFFF) {
            value.resize(length);
            return value;
        }
        value.resize(value.size() * 2);
    }
}

int ReadInt(const wchar_t* section, const wchar_t* key, int fallback, int low, int high)
{
    const std::wstring text = Read(section, key);
    wchar_t* end = nullptr;
    const long value = std::wcstol(text.c_str(), &end, 10);
    return end == text.c_str() || value < low || value > high ? fallback : static_cast<int>(value);
}

/// Creates the file as UTF-16. Without its byte order mark, Windows would write ANSI, which cannot
/// hold every path.
void Prepare()
{
    const std::filesystem::path path = Settings::File();
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        constexpr wchar_t mark = 0xFEFF;
        DWORD written = 0;
        WriteFile(file, &mark, sizeof(mark), &written, nullptr);
        CloseHandle(file);
    }
}

void Write(const wchar_t* section, const wchar_t* key, const std::wstring& value)
{
    WritePrivateProfileStringW(section, key, value.c_str(), Settings::File().c_str());
}

void WriteInt(const wchar_t* section, const wchar_t* key, int value)
{
    Write(section, key, std::to_wstring(value));
}

void WriteRecent(const std::vector<std::filesystem::path>& files)
{
    Prepare();
    std::wstring lines;
    for (size_t i = 0; i < files.size(); ++i) {
        lines += L"File" + std::to_wstring(i + 1) + L"=" + files[i].native();
        lines += L'\0';
    }
    lines += L'\0';
    WritePrivateProfileSectionW(kRecent, lines.c_str(), Settings::File().c_str());
}

std::wstring ToolSection(size_t index)
{
    return L"Tool" + std::to_wstring(index + 1);
}

void Remove(std::vector<std::filesystem::path>& files, const std::filesystem::path& file)
{
    std::erase_if(files, [&file](const std::filesystem::path& present) {
        return EqualNoCase(present.native(), file.native());
    });
}

} // namespace

namespace Settings {

std::filesystem::path File()
{
    static const std::filesystem::path file = [] {
        std::filesystem::path path;
        PWSTR folder = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &folder))) {
            path = std::filesystem::path(folder) / L"CbprojEditor" / L"CbprojEditor.ini";
        }
        CoTaskMemFree(folder);
        return path;
    }();
    return file;
}

std::wstring ChatUrl()
{
    const std::wstring url = Read(L"Chat", L"Url");
    return url.empty() ? L"https://claude.ai/new" : url;
}

std::filesystem::path ChatFolder()
{
    return File().parent_path() / L"WebView2";
}

Window LoadWindow()
{
    constexpr int kLimit = 100000;
    Window window;
    window.maximized = ReadInt(kWindow, L"Maximized", 0, 0, 1) != 0;
    const int x      = ReadInt(kWindow, L"X", kLimit, -kLimit, kLimit);
    const int y      = ReadInt(kWindow, L"Y", kLimit, -kLimit, kLimit);
    const int width  = ReadInt(kWindow, L"Width", 0, kMinWindowWidth, kLimit);
    const int height = ReadInt(kWindow, L"Height", 0, kMinWindowHeight, kLimit);
    if (x == kLimit || y == kLimit || width == 0 || height == 0) {
        return window;
    }

    window.bounds = OntoMonitor({x, y, x + width, y + height});
    return window;
}

RECT OntoMonitor(const RECT& bounds)
{
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(MonitorFromRect(&bounds, MONITOR_DEFAULTTONEAREST), &info)) {
        return bounds;
    }
    const RECT& work = info.rcWork;
    const LONG width  = std::min(bounds.right - bounds.left, work.right - work.left);
    const LONG height = std::min(bounds.bottom - bounds.top, work.bottom - work.top);
    const LONG left   = std::clamp(bounds.left, work.left, work.right - width);
    const LONG top    = std::clamp(bounds.top, work.top, work.bottom - height);
    return {left, top, left + width, top + height};
}

RECT NormalBounds(HWND hwnd)
{
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    if (!GetWindowPlacement(hwnd, &placement)) {
        return {};
    }
    // The placement is relative to the work area, the window is created in screen coordinates.
    RECT bounds = placement.rcNormalPosition;
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &info)) {
        OffsetRect(&bounds, info.rcWork.left - info.rcMonitor.left, info.rcWork.top - info.rcMonitor.top);
    }
    return bounds;
}

void SaveWindow(HWND hwnd)
{
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    if (!GetWindowPlacement(hwnd, &placement)) {
        return;
    }
    // A minimized window counts as what it was before.
    const bool maximized = IsZoomed(hwnd) || (IsIconic(hwnd) && placement.flags & WPF_RESTORETOMAXIMIZED);
    const RECT bounds    = NormalBounds(hwnd);
    Prepare();
    WriteInt(kWindow, L"X", bounds.left);
    WriteInt(kWindow, L"Y", bounds.top);
    WriteInt(kWindow, L"Width", bounds.right - bounds.left);
    WriteInt(kWindow, L"Height", bounds.bottom - bounds.top);
    WriteInt(kWindow, L"Maximized", maximized);
}

static const wchar_t* PanelName(Panel panel)
{
    constexpr const wchar_t* kNames[kPanels]{L"Projects", L"WorkingFiles", L"Changes", L"Filesystem",
                                             L"Searches", L"Properties",   L"Chat",    L"Outline",
                                             L"Output",   L"References",   L"Debug",   L"ParallelStacks"};
    return kNames[static_cast<size_t>(panel)];
}

static const wchar_t* PageName(Page page)
{
    return PanelName(PanelOf(page));
}

/// Whether a name is in a list with commas.
static bool Listed(const std::wstring& names, const std::wstring& name)
{
    return (L"," + names + L",").find(L"," + name + L",") != std::wstring::npos;
}

static RECT ReadBounds(std::wistream& values)
{
    constexpr long kLimit = 100000;
    long x = 0;
    long y = 0;
    long width  = 0;
    long height = 0;
    wchar_t comma = 0;
    if (!(values >> x >> comma >> y >> comma >> width >> comma >> height) || std::abs(x) > kLimit || std::abs(y) > kLimit ||
        width <= 0 || width > kLimit || height <= 0 || height > kLimit) {
        return {};
    }
    return {x, y, x + width, y + height};
}

static std::wstring BoundsText(const RECT& bounds)
{
    return std::to_wstring(bounds.left) + L"," + std::to_wstring(bounds.top) + L"," +
           std::to_wstring(bounds.right - bounds.left) + L"," + std::to_wstring(bounds.bottom - bounds.top);
}

/// @param filesystem  What was on the left before there was a right side.
static SidePages LoadPages(bool filesystem)
{
    SidePages pages;
    const auto listed = [](const std::wstring& names, Page page) { return Listed(names, PageName(page)); };
    const std::wstring right = Read(kView, L"PagesOnRight");
    const bool properties = listed(right, Page::Properties) || listed(Read(kView, L"PagesOnLeft"), Page::Properties);
    if (!right.empty()) { // otherwise the defaults
        for (const Page page : {Page::WorkingFiles, Page::Filesystem, Page::Searches}) {
            pages.Move(page, listed(right, page));
        }
        pages.Move(Page::Properties, !properties || listed(right, Page::Properties));
        pages.Move(Page::Changes, !listed(Read(kView, L"PagesOnLeft"), Page::Changes)); // also from a version without it
        for (const Page page : {Page::Chat, Page::Outline}) {
            if (!listed(right, page)) {
                // From a version without it: a right side that has no other page does not appear because of it.
                pages.Move(page, !listed(Read(kView, L"PagesOnLeft"), page) && right != L"None");
            }
        }
    }
    const std::wstring left  = Read(kView, L"LeftPage");
    const std::wstring above = Read(kView, L"RightPage");
    for (size_t i = 0; i < kPages; ++i) {
        const Page page = static_cast<Page>(i);
        if ((pages.OnRight(page) ? above : left) == PageName(page)) {
            pages.Show(page);
        }
    }
    if (left.empty()) { // from a version without a right side
        pages.Show(ReadInt(kView, L"Searches", 0, 0, 1) != 0 ? Page::Searches
                   : filesystem                              ? Page::Filesystem
                                                             : Page::Projects);
    }
    bool visible = ReadInt(kView, L"RightSide", 1, 0, 1) != 0;
    if (!properties) { // from a version where they had a pane of their own: they stay as they were
        if (ReadInt(kView, L"Properties", 1, 0, 1) != 0) {
            pages.Show(Page::Properties);
            visible = true;
        } else if (pages.Active(true) == Page::Properties) {
            const Page first = pages.On(true).front();
            pages.Show(first);
            visible = visible && first != Page::Properties;
        }
    }
    pages.ShowSide(true, visible);
    pages.ShowSide(false, ReadInt(kView, L"LeftSide", 1, 0, 1) != 0);
    const std::wstring floating = Read(kView, L"Floating");
    const std::wstring open     = Read(kView, L"FloatingOpen");
    for (size_t i = 0; i < kPages; ++i) {
        if (const Page page = static_cast<Page>(i); listed(floating, page)) {
            pages.Float(page, listed(open, page));
        }
    }
    return pages;
}

View LoadView()
{
    View view;
    view.theme           = Theme::ModeFromName(Read(kView, L"Theme"));
    view.treeWidth       = ReadInt(kView, L"TreeWidth", view.treeWidth, 1, kMaxPaneWidth);
    view.output          = ReadInt(kView, L"Output", view.output, 0, 1) != 0;
    view.outputHeight    = ReadInt(kView, L"OutputHeight", view.outputHeight, 1, kMaxPaneWidth);
    view.outputFind      = ReadInt(kView, L"OutputFind", view.outputFind, 0, 1) != 0;
    view.monitor         = ReadInt(kView, L"Monitor", view.monitor, 0, 1) != 0;
    view.monitorShare    = ReadInt(kView, L"MonitorShare", view.monitorShare, 5, 95);
    // From a version with a smaller font: a size that the user has chosen stays.
    const int zoom       = ReadInt(kView, L"Zoom", 0, FileView::kMinZoom, FileView::kMaxZoom);
    view.zoom            = zoom == 0 ? 0 : std::max(zoom - FileView::kLarger, FileView::kMinZoom);
    view.zoom            = ReadInt(kView, L"TextZoom", view.zoom, FileView::kMinZoom, FileView::kMaxZoom);
    view.miniMap         = ReadInt(kView, L"MiniMap", view.miniMap, 0, 1) != 0;
    view.miniMapWidth    = ReadInt(kView, L"MiniMapWidth", view.miniMapWidth, FileView::kMinMiniMapWidth,
                                   FileView::kMaxMiniMapWidth);
    TextOptions& text = view.text;
    text.wordWrap         = ReadInt(kView, L"WordWrap", text.wordWrap, 0, 1) != 0;
    text.tabWidth         = ReadInt(kView, L"TabWidth", text.tabWidth, 1, 8);
    text.showSpaceTab     = ReadInt(kView, L"ShowSpaceTab", text.showSpaceTab, 0, 1) != 0;
    text.showLineEnds     = ReadInt(kView, L"ShowLineEnds", text.showLineEnds, 0, 1) != 0;
    text.showIndentGuides = ReadInt(kView, L"ShowIndentGuides", text.showIndentGuides, 0, 1) != 0;
    view.designer        = ReadInt(kView, L"Designer", view.designer, 0, 1) != 0;
    view.structureHeight = ReadInt(kView, L"StructureHeight", view.structureHeight, FormDesigner::kMinStructure,
                                   FormDesigner::kMaxStructure);
    view.formGrid       = ReadInt(kView, L"FormGrid", view.formGrid, 0, 1) != 0;
    view.formGuidelines = ReadInt(kView, L"FormGuidelines", view.formGuidelines, 0, 1) != 0;
    view.lockControls   = ReadInt(kView, L"LockControls", view.lockControls, 0, 1) != 0;
    view.suggestions    = ReadInt(kView, L"Suggestions", view.suggestions, 0, 1) != 0;
    view.quickInfo      = ReadInt(kView, L"QuickInfo", view.quickInfo, 0, 1) != 0;
    view.closeBrackets  = ReadInt(kView, L"CloseBrackets", view.closeBrackets, 0, 1) != 0;
    view.outlineComments = ReadInt(kView, L"OutlineComments", view.outlineComments, 0, 1) != 0;
    view.claudeContinues = ReadInt(kView, L"ClaudeContinues", view.claudeContinues, 0, 1) != 0;
    view.claudeSuggestsEdits = ReadInt(kView, L"ClaudeSuggestsEdits", view.claudeSuggestsEdits, 0, 1) != 0;
    view.filesystem     = ReadInt(kView, L"Filesystem", view.filesystem, 0, 1) != 0;
    view.rightWidth     = ReadInt(kView, L"RightWidth", view.rightWidth, 1, kMaxPaneWidth);
    view.pages          = LoadPages(view.filesystem);
    view.outputFloats    = Listed(Read(kView, L"Floating"), PanelName(Panel::Output));
    view.referencesFloat = Listed(Read(kView, L"Floating"), PanelName(Panel::References));
    view.debugFloats     = Listed(Read(kView, L"Floating"), PanelName(Panel::Debug));
    view.stacksFloat     = Listed(Read(kView, L"Floating"), PanelName(Panel::Stacks));
    view.parallelStacks  = ReadInt(kView, L"ParallelStacks", view.parallelStacks, 0, 1) != 0;
    view.stopAtExceptions = ReadInt(kView, L"StopAtExceptions", view.stopAtExceptions, 0, 1) != 0;
    view.externalCode     = ReadInt(kView, L"ExternalCode", view.externalCode, 0, 1) != 0;
    for (size_t i = 0; i < kPanels; ++i) {
        std::wistringstream bounds(Read(kView, (L"Float" + std::wstring(PanelName(static_cast<Panel>(i)))).c_str()));
        view.floatBounds[i] = ReadBounds(bounds);
    }
    if (Read(kView, L"PagesOnLeft").empty() && view.pages.Visible(Page::Properties)) { // likewise
        view.rightWidth = std::max(view.rightWidth, ReadInt(kView, L"PropertiesWidth", 1, 1, kMaxPaneWidth));
    }
    view.projectsByName = ReadInt(kView, L"ProjectsByName", view.projectsByName, 0, 1) != 0;
    view.searchContents = ReadInt(kView, L"SearchContents", view.searchContents, 0, 1) != 0;
    view.unversioned    = ReadInt(kView, L"UnversionedFiles", view.unversioned, 0, 1) != 0;
    view.ignored        = ReadInt(kView, L"IgnoredFiles", view.ignored, 0, 1) != 0;
    view.searchRequires = ReadInt(kView, L"SearchRequires", view.searchRequires, 0, 1) != 0;
    view.unitsOfGroup    = ReadInt(kView, L"UnitsOfGroup", view.unitsOfGroup, 0, 1) != 0;
    view.symbols.projects = ReadInt(kView, L"SymbolsOfProjects", view.symbols.projects, 0, 1) != 0;
    view.symbols.fuzzy    = ReadInt(kView, L"SymbolsFuzzy", view.symbols.fuzzy, 0, 1) != 0;
    view.symbols.classes  = ReadInt(kView, L"SymbolsClasses", view.symbols.classes, 0, 1) != 0;
    view.references.uncertain = ReadInt(kView, L"ReferencesUncertain", view.references.uncertain, 0, 1) != 0;
    view.references.texts     = ReadInt(kView, L"ReferencesTexts", view.references.texts, 0, 1) != 0;
    view.checkForUpdates = ReadInt(kView, L"CheckForUpdates", view.checkForUpdates, 0, 1) != 0;
    view.historyLength   = ReadInt(kView, L"HistoryLength", view.historyLength, NavigationHistory::kMinLength,
                                   NavigationHistory::kMaxLength);
    return view;
}

void SaveView(const View& view)
{
    Prepare();
    Write(kView, L"Theme", Theme::ModeName(view.theme));
    WriteInt(kView, L"TreeWidth", view.treeWidth);
    WriteInt(kView, L"Output", view.output);
    WriteInt(kView, L"OutputHeight", view.outputHeight);
    WriteInt(kView, L"OutputFind", view.outputFind);
    WriteInt(kView, L"Monitor", view.monitor);
    WriteInt(kView, L"MonitorShare", view.monitorShare);
    WriteInt(kView, L"TextZoom", view.zoom);
    WriteInt(kView, L"MiniMap", view.miniMap);
    WriteInt(kView, L"MiniMapWidth", view.miniMapWidth);
    WriteInt(kView, L"Designer", view.designer);
    WriteInt(kView, L"StructureHeight", view.structureHeight);
    WriteInt(kView, L"FormGrid", view.formGrid);
    WriteInt(kView, L"FormGuidelines", view.formGuidelines);
    WriteInt(kView, L"LockControls", view.lockControls);
    WriteInt(kView, L"Suggestions", view.suggestions);
    WriteInt(kView, L"QuickInfo", view.quickInfo);
    WriteInt(kView, L"CloseBrackets", view.closeBrackets);
    WriteInt(kView, L"ClaudeContinues", view.claudeContinues);
    WriteInt(kView, L"ClaudeSuggestsEdits", view.claudeSuggestsEdits);
    WriteInt(kView, L"OutlineComments", view.outlineComments);
    WriteInt(kView, L"WordWrap", view.text.wordWrap);
    WriteInt(kView, L"TabWidth", view.text.tabWidth);
    WriteInt(kView, L"ShowSpaceTab", view.text.showSpaceTab);
    WriteInt(kView, L"ShowLineEnds", view.text.showLineEnds);
    WriteInt(kView, L"ShowIndentGuides", view.text.showIndentGuides);
    WriteInt(kView, L"Filesystem", view.filesystem);
    WriteInt(kView, L"RightWidth", view.rightWidth);
    for (const bool right : {false, true}) {
        std::wstring names;
        for (size_t i = 0; i < kPages; ++i) {
            if (const Page page = static_cast<Page>(i); view.pages.OnRight(page) == right) {
                names += (names.empty() ? L"" : L",") + std::wstring(PageName(page));
            }
        }
        Write(kView, right ? L"PagesOnRight" : L"PagesOnLeft", names.empty() ? L"None" : names);
    }
    Write(kView, L"LeftPage", PageName(view.pages.Active(false)));
    Write(kView, L"RightPage", PageName(view.pages.Active(true)));
    WriteInt(kView, L"LeftSide", view.pages.SideWanted(false));
    WriteInt(kView, L"RightSide", view.pages.SideWanted(true));
    std::wstring floating;
    std::wstring open;
    for (size_t i = 0; i < kPanels; ++i) {
        const Panel panel = static_cast<Panel>(i);
        const std::wstring name = PanelName(panel);
        if (IsPage(panel)                ? view.pages.Floating(static_cast<Page>(i))
            : panel == Panel::Output     ? view.outputFloats
            : panel == Panel::References ? view.referencesFloat
            : panel == Panel::Debug      ? view.debugFloats
                                         : view.stacksFloat) {
            floating += (floating.empty() ? L"" : L",") + name;
        }
        if (IsPage(panel) && view.pages.FloatOpen(static_cast<Page>(i))) {
            open += (open.empty() ? L"" : L",") + name;
        }
        if (const RECT& bounds = view.floatBounds[i]; !IsRectEmpty(&bounds)) {
            Write(kView, (L"Float" + name).c_str(), BoundsText(bounds));
        }
    }
    Write(kView, L"Floating", floating);
    Write(kView, L"FloatingOpen", open);
    WriteInt(kView, L"StopAtExceptions", view.stopAtExceptions);
    WriteInt(kView, L"ExternalCode", view.externalCode);
    WriteInt(kView, L"ParallelStacks", view.parallelStacks);
    WriteInt(kView, L"ProjectsByName", view.projectsByName);
    WriteInt(kView, L"SearchContents", view.searchContents);
    WriteInt(kView, L"SearchRequires", view.searchRequires);
    WriteInt(kView, L"UnversionedFiles", view.unversioned);
    WriteInt(kView, L"IgnoredFiles", view.ignored);
    WriteInt(kView, L"UnitsOfGroup", view.unitsOfGroup);
    WriteInt(kView, L"SymbolsOfProjects", view.symbols.projects);
    WriteInt(kView, L"SymbolsFuzzy", view.symbols.fuzzy);
    WriteInt(kView, L"SymbolsClasses", view.symbols.classes);
    WriteInt(kView, L"ReferencesUncertain", view.references.uncertain);
    WriteInt(kView, L"ReferencesTexts", view.references.texts);
    WriteInt(kView, L"CheckForUpdates", view.checkForUpdates);
    WriteInt(kView, L"HistoryLength", view.historyLength);
}

static std::vector<std::wstring> Split(const std::wstring& text, wchar_t separator)
{
    std::vector<std::wstring> parts;
    std::wistringstream rest(text);
    for (std::wstring part; std::getline(rest, part, separator);) {
        if (!part.empty()) {
            parts.push_back(part);
        }
    }
    return parts;
}

static std::wstring Join(const std::vector<std::wstring>& parts, const wchar_t* separator)
{
    std::wstring text;
    for (const std::wstring& part : parts) {
        text += (text.empty() ? L"" : separator) + part;
    }
    return text;
}

static void WriteToolbars(const std::wstring& section, const Toolbars& toolbars)
{
    std::vector<std::wstring> rows;
    for (const std::vector<std::wstring>& row : toolbars.rows) {
        rows.push_back(Join(row, L","));
    }
    Write(section.c_str(), L"Toolbars", Join(rows, L";"));
    Write(section.c_str(), L"HiddenToolbars", Join(toolbars.hidden, L","));
    Write(section.c_str(), L"HiddenButtons", Join(toolbars.hiddenButtons, L","));
}

static std::wstring ToolbarSection(const std::wstring& screen)
{
    return L"Toolbars " + screen;
}

Toolbars LoadToolbars(const std::wstring& screen)
{
    const std::wstring own = ToolbarSection(screen);
    const bool known = !Read(own.c_str(), L"Toolbars").empty();
    const wchar_t* section = known ? own.c_str() : kView;
    Toolbars toolbars;
    for (const std::wstring& row : Split(Read(section, L"Toolbars"), L';')) {
        toolbars.rows.push_back(Split(row, L','));
    }
    toolbars.hidden        = Split(Read(section, L"HiddenToolbars"), L',');
    toolbars.hiddenButtons = Split(Read(section, L"HiddenButtons"), L',');
    return toolbars;
}

void SaveToolbars(const std::wstring& screen, const Toolbars& toolbars)
{
    Prepare();
    WriteToolbars(ToolbarSection(screen), toolbars);
    WriteToolbars(kView, toolbars);
}

Explorer LoadExplorer()
{
    Explorer explorer;
    for (size_t i = 1; i <= kMaxRoots; ++i) {
        std::wstring root = Read(kExplorer, (L"Root" + std::to_wstring(i)).c_str());
        if (root.empty()) {
            break;
        }
        explorer.roots.emplace_back(std::move(root));
    }
    explorer.filterMatchCase = ReadInt(kExplorer, L"FilterMatchCase", 0, 0, 1) != 0;
    explorer.filterRegex     = ReadInt(kExplorer, L"FilterRegex", 0, 0, 1) != 0;
    explorer.flat            = ReadInt(kExplorer, L"Flat", 0, 0, 1) != 0;
    explorer.matchCase       = ReadInt(kExplorer, L"MatchCase", 0, 0, 1) != 0;
    explorer.wholeWord       = ReadInt(kExplorer, L"WholeWord", 0, 0, 1) != 0;
    explorer.searchRegex     = ReadInt(kExplorer, L"SearchRegex", 0, 0, 1) != 0;
    return explorer;
}

void SaveExplorer(const Explorer& explorer)
{
    Prepare();
    for (size_t i = 0; i < kMaxRoots; ++i) {
        const std::wstring key = L"Root" + std::to_wstring(i + 1);
        if (i < explorer.roots.size()) {
            Write(kExplorer, key.c_str(), explorer.roots[i].native());
        } else if (Read(kExplorer, key.c_str()).empty()) {
            break;
        } else { // left over from a longer list
            WritePrivateProfileStringW(kExplorer, key.c_str(), nullptr, File().c_str());
        }
    }
    WriteInt(kExplorer, L"FilterMatchCase", explorer.filterMatchCase);
    WriteInt(kExplorer, L"FilterRegex", explorer.filterRegex);
    WriteInt(kExplorer, L"Flat", explorer.flat);
    WriteInt(kExplorer, L"MatchCase", explorer.matchCase);
    WriteInt(kExplorer, L"WholeWord", explorer.wholeWord);
    WriteInt(kExplorer, L"SearchRegex", explorer.searchRegex);
}

std::vector<std::filesystem::path> LoadRecent()
{
    std::vector<std::filesystem::path> files;
    for (size_t i = 1; i <= kMaxRecent; ++i) {
        if (std::wstring file = Read(kRecent, (L"File" + std::to_wstring(i)).c_str()); !file.empty()) {
            files.emplace_back(std::move(file));
        }
    }
    return files;
}

void AddRecent(const std::vector<std::filesystem::path>& files)
{
    std::vector<std::filesystem::path> recent = LoadRecent();
    for (auto file = files.rbegin(); file != files.rend(); ++file) {
        Remove(recent, *file);
        recent.insert(recent.begin(), *file);
    }
    recent.resize(std::min(recent.size(), kMaxRecent));
    WriteRecent(recent);
}

void RemoveRecent(const std::filesystem::path& file)
{
    std::vector<std::filesystem::path> recent = LoadRecent();
    Remove(recent, file);
    WriteRecent(recent);
}

void ClearRecent()
{
    WriteRecent({});
}

std::vector<FloatingFile> LoadFloatingFiles()
{
    std::vector<FloatingFile> files;
    for (size_t i = 1; i <= kMaxFloatingFiles; ++i) {
        std::wistringstream line(Read(kFloatingFiles, (L"File" + std::to_wstring(i)).c_str()));
        int floating  = 0;
        wchar_t comma = 0;
        if (!(line >> floating)) {
            break;
        }
        line >> comma;
        const RECT bounds = ReadBounds(line);
        if (std::wstring path; line >> comma && std::getline(line, path) && !path.empty() && !IsRectEmpty(&bounds)) {
            files.push_back({std::move(path), bounds, floating != 0});
        }
    }
    return files;
}

void SaveFloatingFile(const FloatingFile& file)
{
    std::vector<FloatingFile> files = LoadFloatingFiles();
    const auto present = std::ranges::find_if(files, [&file](const FloatingFile& other) {
        return EqualNoCase(other.path.native(), file.path.native());
    });
    if (present != files.end()) {
        *present = file;
    } else {
        files.insert(files.begin(), file);
        files.resize(std::min(files.size(), kMaxFloatingFiles));
    }
    Prepare();
    std::wstring lines;
    for (size_t i = 0; i < files.size(); ++i) {
        lines += L"File" + std::to_wstring(i + 1) + (files[i].floating ? L"=1," : L"=0,") + BoundsText(files[i].bounds) + L"," +
                 files[i].path.native();
        lines += L'\0';
    }
    lines += L'\0';
    WritePrivateProfileSectionW(kFloatingFiles, lines.c_str(), File().c_str());
}

/// The latest first, as the folder and the group.
static std::vector<std::pair<std::filesystem::path, std::filesystem::path>> LoadWorkingFolders()
{
    std::vector<std::pair<std::filesystem::path, std::filesystem::path>> folders;
    for (size_t i = 1; i <= kMaxWorkingFolders; ++i) {
        const std::wstring entry = Read(kWorkingFolders, (L"Folder" + std::to_wstring(i)).c_str());
        const size_t bar         = entry.find(L'|'); // no path has one
        if (bar == std::wstring::npos) {
            break;
        }
        folders.emplace_back(entry.substr(0, bar), entry.substr(bar + 1));
    }
    return folders;
}

std::filesystem::path LoadWorkingFolder(const std::filesystem::path& group)
{
    for (const auto& [folder, present] : LoadWorkingFolders()) {
        if (EqualNoCase(present.native(), group.native())) {
            return folder;
        }
    }
    return {};
}

void SaveWorkingFolder(const std::filesystem::path& group, const std::filesystem::path& folder)
{
    auto folders = LoadWorkingFolders();
    std::erase_if(folders, [&group](const auto& entry) { return EqualNoCase(entry.second.native(), group.native()); });
    if (!folder.empty()) {
        folders.emplace(folders.begin(), folder, group);
    }
    folders.resize(std::min(folders.size(), kMaxWorkingFolders));
    Prepare();
    std::wstring lines;
    for (size_t i = 0; i < folders.size(); ++i) {
        lines += L"Folder" + std::to_wstring(i + 1) + L"=" + folders[i].first.native() + L"|" + folders[i].second.native();
        lines += L'\0';
    }
    lines += L'\0';
    WritePrivateProfileSectionW(kWorkingFolders, lines.c_str(), File().c_str());
}

std::filesystem::path SearchesFile()
{
    return File().replace_extension(L".searches");
}

std::filesystem::path StartsFile()
{
    return File().replace_extension(L".starts");
}

std::filesystem::path ToolsFile()
{
    return File().replace_extension(L".tools");
}

std::vector<Tool> LoadTools()
{
    std::error_code error;
    if (std::filesystem::exists(ToolsFile(), error)) {
        try {
            return ReadToolFile(ToolsFile()).tools;
        } catch (const xml::Error&) { // saving will tell
            return {};
        }
    }
    // Where they were before; each one had a command of one line.
    std::vector<Tool> tools;
    while (tools.size() < kMaxTools) {
        const std::wstring section = ToolSection(tools.size());
        const auto read = [&section](const wchar_t* key) { return Read(section.c_str(), key); };
        Tool tool;
        tool.name = read(L"Name");
        if (tool.name.empty()) {
            break;
        }
        const std::wstring kind   = read(L"Kind");
        const std::wstring window = read(L"Window");
        tool.kind      = kind == L"powershell" ? Tool::Kind::PowerShell : kind == L"cmd" ? Tool::Kind::Cmd : Tool::Kind::Program;
        tool.window    = window == L"open"     ? Tool::Window::KeepOpen
                         : window == L"hidden" ? Tool::Window::Hidden
                                               : Tool::Window::Normal;
        tool.command   = read(L"Command");
        tool.arguments = read(L"Arguments");
        tool.folder    = read(L"Folder");
        tool.saveFirst = ReadInt(section.c_str(), L"SaveFirst", tool.saveFirst, 0, 1) != 0;
        tools.push_back(std::move(tool));
    }
    return tools;
}

std::wstring SaveTools(const std::vector<Tool>& tools)
{
    std::wstring error = ChangeToolFile(ToolsFile(), [&tools](ToolFile& content) { content.tools = tools; });
    for (size_t i = 0; error.empty() && i < kMaxTools; ++i) {
        const std::wstring section = ToolSection(i);
        if (Read(section.c_str(), L"Name").empty()) {
            break;
        }
        WritePrivateProfileStringW(section.c_str(), nullptr, nullptr, File().c_str());
    }
    return error;
}

std::filesystem::path OutputColorsFile()
{
    return File().replace_extension(L".colors");
}

OutputColors LoadOutputColors()
{
    try {
        return ReadOutputColors(OutputColorsFile());
    } catch (const xml::Error&) {
        return DefaultOutputColors();
    }
}

std::wstring SaveOutputColors(const OutputColors& colors)
{
    return WriteOutputColors(OutputColorsFile(), colors);
}

SIZE LoadScriptSize()
{
    return {ReadInt(kWindow, L"ScriptWidth", 0, kMinWindowWidth, 100000),
            ReadInt(kWindow, L"ScriptHeight", 0, kMinWindowHeight, 100000)};
}

void SaveScriptSize(SIZE size)
{
    Prepare();
    WriteInt(kWindow, L"ScriptWidth", size.cx);
    WriteInt(kWindow, L"ScriptHeight", size.cy);
}

SIZE LoadClaudeSize()
{
    return {ReadInt(kWindow, L"ClaudeWidth", 0, kMinWindowWidth, 100000),
            ReadInt(kWindow, L"ClaudeHeight", 0, kMinWindowHeight, 100000)};
}

void SaveClaudeSize(SIZE size)
{
    Prepare();
    WriteInt(kWindow, L"ClaudeWidth", size.cx);
    WriteInt(kWindow, L"ClaudeHeight", size.cy);
}

size_t LoadClaudeModel()
{
    return claude::FindModel(Read(kClaude, L"Model")).value_or(0);
}

void SaveClaudeModel(size_t model)
{
    Prepare();
    Write(kClaude, L"Model", claude::kModels[model].id);
}

std::wstring LoadClaudeUrl()
{
    std::wstring url = Read(kClaude, L"Url");
    url.erase(url.find_last_not_of(L'/') + 1);
    // The key must not travel in the clear, except within this computer.
    const bool safe = url.starts_with(L"https://") || url.starts_with(L"http://localhost:") || url.starts_with(L"http://127.0.0.1:");
    return safe ? url : L"https://api.anthropic.com";
}

std::filesystem::path LoadBackupFolder()
{
    std::wstring folder = Read(kBackup, L"Folder");
    return folder.empty() ? kBackupFolder : std::move(folder);
}

void SaveBackupFolder(const std::filesystem::path& folder)
{
    Prepare();
    const bool usual = EqualNoCase(folder.native(), kBackupFolder);
    WritePrivateProfileStringW(kBackup, L"Folder", usual ? nullptr : folder.c_str(), File().c_str());
}

std::filesystem::path LoadBdsLib()
{
    return Read(L"Environment", L"BDSLIB");
}

} // namespace Settings
