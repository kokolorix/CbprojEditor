#include "MainWindow.h"

#include <windowsx.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <string>
#include <utility>

#include "resource.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorMainWindow";
constexpr wchar_t kTitle[]     = L"CbprojEditor";
constexpr int kToolbarId       = 100;
constexpr int kTreeId          = 101;
constexpr int kPropertiesId    = 102;
constexpr int kValueId         = 103;
constexpr int kStatusId        = 104;
constexpr int kFileId          = 105;
constexpr UINT kLoadedMessage  = WM_APP + 1;
constexpr UINT_PTR kProgressTimer = 1;
constexpr UINT kProgressInterval  = 100; // ms; a file that loads faster shows no progress at all
constexpr int kSplitterWidth   = 5;   // at 96 DPI
constexpr int kMinTreeWidth    = 120; // at 96 DPI
constexpr int kMinFileWidth    = 200; // at 96 DPI
constexpr int kMinPropertiesWidth = 200; // at 96 DPI
constexpr int kProgressWidth   = 240; // at 96 DPI

// Not LR_SHARED: its cache ignores the size, so the small icon could come back as the large one.
// The window class keeps both icons until the process ends.
HICON LoadAppIcon(HINSTANCE hInstance, int cxMetric, int cyMetric)
{
    return static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                         GetSystemMetrics(cxMetric), GetSystemMetrics(cyMetric),
                                         LR_DEFAULTCOLOR));
}

} // namespace

MainWindow::~MainWindow()
{
    if (icons_) {
        ImageList_Destroy(icons_);
    }
    if (font_) {
        DeleteObject(font_);
    }
}

bool MainWindow::Create(HINSTANCE instance)
{
    instance_ = instance;

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hIcon         = LoadAppIcon(instance, SM_CXICON, SM_CYICON);
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszMenuName  = MAKEINTRESOURCEW(IDR_MAIN);
    wc.lpszClassName = kClassName;
    wc.hIconSm       = LoadAppIcon(instance, SM_CXSMICON, SM_CYSMICON);
    if (!RegisterClassExW(&wc)) {
        return false;
    }

    return CreateWindowExW(0, kClassName, kTitle, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT,
                           CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, instance,
                           this) != nullptr;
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
    switch (msg) {
    case WM_CREATE:
        if (!CreateControls()) {
            return -1;
        }
        dpi_ = GetDpiForWindow(hwnd_);
        ApplyDpi();
        ShowProperties(true);
        UpdateState();
        return 0;
    case WM_DPICHANGED: {
        dpi_ = LOWORD(wParam);
        ApplyDpi();
        const auto* r = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left,
                     r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout();
        return 0;
    }
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) {
            Layout();
        }
        return 0;
    case kLoadedMessage:
        OnLoaded(wParam);
        return 0;
    case WM_TIMER:
        if (wParam == kProgressTimer) {
            ShowProgress();
            return 0;
        }
        break;
    case WM_SETFOCUS:
        SetFocus(tree_.Handle());
        return 0;
    case WM_COMMAND:
        OnCommand(LOWORD(wParam));
        return 0;
    case WM_NOTIFY: {
        auto* header = reinterpret_cast<NMHDR*>(lParam);
        if (header->hwndFrom == tree_.Handle() && header->code == TVN_GETINFOTIPW) {
            tree_.OnGetInfoTip(*reinterpret_cast<NMTVGETINFOTIPW*>(lParam));
            return 0;
        }
        if (header->hwndFrom == tree_.Handle() && header->code == TVN_SELCHANGEDW && !tree_.Updating()) {
            ShowSelection();
            return 0;
        }
        if (header->hwndFrom == tree_.Handle() && header->code == TVN_ITEMEXPANDINGW) {
            tree_.OnItemExpanding(*reinterpret_cast<NMTREEVIEWW*>(lParam));
            return FALSE; // allows it
        }
        if (header->hwndFrom == file_.Handle()) {
            file_.OnNotify(*header);
            return 0;
        }
        if (header->hwndFrom == properties_.ListHandle()) {
            properties_.OnNotify(*header);
            return 0;
        }
        break;
    }
    case WM_CTLCOLORSTATIC: // the read-only value and the message of the file view; gray would look disabled
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
    case WM_CONTEXTMENU:
        if (reinterpret_cast<HWND>(wParam) == properties_.ListHandle()) {
            ShowPropertyMenu({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            return 0;
        }
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd_, &ps);
        for (const RECT& splitter : {TreeSplitterRect(), PropertiesSplitterRect()}) {
            FillRect(dc, &splitter, GetSysColorBrush(COLOR_BTNFACE));
        }
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_SETCURSOR: {
        POINT point{};
        GetCursorPos(&point);
        ScreenToClient(hwnd_, &point);
        const RECT treeSplitter = TreeSplitterRect();
        const RECT propertiesSplitter = PropertiesSplitterRect();
        if (LOWORD(lParam) == HTCLIENT && (PtInRect(&treeSplitter, point) || PtInRect(&propertiesSplitter, point))) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return TRUE;
        }
        break;
    }
    case WM_LBUTTONDOWN:
        StartDragging({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_MOUSEMOVE:
        Drag({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_LBUTTONUP:
        if (dragging_ != Splitter::None) {
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        dragging_ = Splitter::None;
        return 0;
    case WM_CLOSE:
        // Windows takes seconds to delete the nodes of a large group that is fully expanded.
        ShowWindow(hwnd_, SW_HIDE);
        DestroyWindow(hwnd_);
        return 0;
    case WM_DESTROY:
        loader_.Cancel();
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

bool MainWindow::CreateControls()
{
    toolbar_ = CreateWindowExW(0, TOOLBARCLASSNAMEW, nullptr,
                               WS_CHILD | WS_VISIBLE | TBSTYLE_FLAT | TBSTYLE_LIST | TBSTYLE_TOOLTIPS, 0, 0, 0, 0,
                               hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kToolbarId)), instance_, nullptr);
    if (!toolbar_ || !tree_.Create(hwnd_, kTreeId) || !file_.Create(hwnd_, kFileId) ||
        !properties_.Create(hwnd_, kPropertiesId, kValueId)) {
        return false;
    }
    status_ = CreateWindowExW(0, STATUSCLASSNAMEW, nullptr, WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0,
                              hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kStatusId)), instance_, nullptr);
    if (!status_) {
        return false;
    }
    progress_ = CreateWindowExW(0, PROGRESS_CLASSW, nullptr, WS_CHILD, 0, 0, 0, 0, status_, nullptr, instance_,
                                nullptr);
    if (!progress_) {
        return false;
    }

    SendMessageW(toolbar_, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    // Buttons without BTNS_SHOWTEXT show their text as a tooltip instead.
    SendMessageW(toolbar_, TB_SETEXTENDEDSTYLE, 0, TBSTYLE_EX_MIXEDBUTTONS);

    const auto button = [](Icon icon, int id, BYTE style, const wchar_t* text) {
        TBBUTTON b{};
        b.iBitmap   = static_cast<int>(icon);
        b.idCommand = id;
        b.fsState   = TBSTATE_ENABLED;
        b.fsStyle   = static_cast<BYTE>(BTNS_AUTOSIZE | style);
        b.iString   = reinterpret_cast<INT_PTR>(text);
        return b;
    };
    TBBUTTON separator{};
    separator.fsStyle = BTNS_SEP;
    const TBBUTTON buttons[]{
        button(Icon::Open, IDM_FILE_OPEN, BTNS_SHOWTEXT, L"Open"),
        button(Icon::Add, IDM_FILE_ADD, BTNS_SHOWTEXT, L"Add"),
        button(Icon::Reload, IDM_FILE_RELOAD, 0, L"Reload (F5)"),
        separator,
        button(Icon::ExpandAll, IDM_VIEW_EXPAND_ALL, 0, L"Expand all"),
        button(Icon::CollapseAll, IDM_VIEW_COLLAPSE_ALL, 0, L"Collapse all"),
        separator,
        button(Icon::Properties, IDM_VIEW_PROPERTIES, BTNS_CHECK, L"Show properties (F4)"),
        button(Icon::CopyJson, IDM_EDIT_COPY_JSON, 0, L"Copy all properties as JSON (Ctrl+Shift+C)"),
    };
    return SendMessageW(toolbar_, TB_ADDBUTTONSW, ARRAYSIZE(buttons), reinterpret_cast<LPARAM>(buttons)) != FALSE;
}

/// Font and icons for the current DPI. The controls get the new ones before the old ones go.
void MainWindow::ApplyDpi()
{
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi_);
    HFONT font = CreateFontIndirectW(&metrics.lfMessageFont);
    HIMAGELIST icons = CreateIcons(Scale(16));

    SendMessageW(toolbar_, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
    SendMessageW(toolbar_, TB_SETIMAGELIST, 0, reinterpret_cast<LPARAM>(icons));
    SendMessageW(toolbar_, TB_SETPADDING, 0, MAKELPARAM(Scale(8), Scale(8)));
    SendMessageW(toolbar_, TB_AUTOSIZE, 0, 0);

    SendMessageW(tree_.Handle(), WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    TreeView_SetImageList(tree_.Handle(), icons, TVSIL_NORMAL);
    TreeView_SetItemHeight(tree_.Handle(), Scale(20));
    file_.SetFont(font, dpi_);
    properties_.SetFont(font, dpi_);
    SendMessageW(status_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);

    if (icons_) {
        ImageList_Destroy(icons_);
    }
    if (font_) {
        DeleteObject(font_);
    }
    icons_ = icons;
    font_  = font;
}

RECT MainWindow::TreeSplitterRect() const
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    RECT toolbar{};
    GetWindowRect(toolbar_, &toolbar);
    RECT status{};
    GetWindowRect(status_, &status);
    const int left = Scale(treeWidth_);
    return {left, toolbar.bottom - toolbar.top, left + Scale(kSplitterWidth),
            client.bottom - (status.bottom - status.top)};
}

/// Between the file and the properties; empty while these are hidden.
RECT MainWindow::PropertiesSplitterRect() const
{
    if (!showProperties_) {
        return {};
    }
    RECT client{};
    GetClientRect(hwnd_, &client);
    const RECT tree = TreeSplitterRect();
    const int width = Scale(kSplitterWidth);
    // In a narrow window the properties give way to the file, but not completely.
    const int widest = std::max<int>(client.right - tree.right - width - Scale(kMinFileWidth),
                                     Scale(kMinPropertiesWidth));
    const int left   = std::max<int>(client.right - std::min(Scale(propertiesWidth_), widest) - width, tree.right);
    return {left, tree.top, left + width, tree.bottom};
}

void MainWindow::StartDragging(POINT point)
{
    const RECT treeSplitter = TreeSplitterRect();
    const RECT propertiesSplitter = PropertiesSplitterRect();
    if (PtInRect(&treeSplitter, point)) {
        SetCapture(hwnd_);
        dragging_   = Splitter::Tree;
        dragOffset_ = point.x - treeSplitter.left;
    } else if (PtInRect(&propertiesSplitter, point)) {
        SetCapture(hwnd_);
        dragging_   = Splitter::Properties;
        dragOffset_ = point.x - propertiesSplitter.left;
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
        const int right = showProperties_ ? kSplitterWidth + propertiesWidth_ : 0;
        const int limit = unscale(client.right) - kSplitterWidth - kMinFileWidth - right;
        treeWidth_ = std::max(kMinTreeWidth, std::min(unscale(point.x - dragOffset_), limit));
        Layout();
    } else if (dragging_ == Splitter::Properties) {
        RECT client{};
        GetClientRect(hwnd_, &client);
        const int limit = unscale(client.right - TreeSplitterRect().right) - kSplitterWidth - kMinFileWidth;
        const int width = unscale(client.right - (point.x - dragOffset_)) - kSplitterWidth;
        propertiesWidth_ = std::max(kMinPropertiesWidth, std::min(width, limit));
        Layout();
    }
}

void MainWindow::Layout()
{
    SendMessageW(toolbar_, TB_AUTOSIZE, 0, 0); // also moves it to the top at full width
    SendMessageW(status_, WM_SIZE, 0, 0);      // likewise to the bottom
    const RECT splitter = TreeSplitterRect();
    MoveWindow(tree_.Handle(), 0, splitter.top, splitter.left,
               std::max(0L, splitter.bottom - splitter.top), TRUE);
    RECT client{};
    GetClientRect(hwnd_, &client);
    const RECT right = PropertiesSplitterRect();
    file_.Move({splitter.right, splitter.top, showProperties_ ? right.left : client.right, splitter.bottom});
    if (showProperties_) {
        properties_.Move({right.right, splitter.top, client.right, splitter.bottom});
    }

    // The description of the file has a part of its own, left of the size grip. While loading, the
    // progress bar covers it.
    const int grip = GetSystemMetricsForDpi(SM_CXVSCROLL, dpi_);
    const int parts[]{std::max(0L, client.right - Scale(kProgressWidth) - grip), -1};
    SendMessageW(status_, SB_SETPARTS, ARRAYSIZE(parts), reinterpret_cast<LPARAM>(parts));
    RECT part{};
    SendMessageW(status_, SB_GETRECT, 1, reinterpret_cast<LPARAM>(&part));
    InflateRect(&part, -Scale(2), -Scale(3));
    MoveWindow(progress_, part.left, part.top, std::max(0L, part.right - part.left - grip),
               std::max(0L, part.bottom - part.top), TRUE);
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void MainWindow::OnCommand(int id)
{
    switch (id) {
    case IDM_FILE_OPEN:
        Open(AskForFiles(L"Open"));
        break;
    case IDM_FILE_ADD:
        Add(AskForFiles(L"Add Projects"));
        break;
    case IDM_FILE_RELOAD:
        if (!open_.files.empty()) {
            Load(open_);
        }
        break;
    case IDM_FILE_CLOSE:
        CloseFile();
        break;
    case IDCANCEL: // IsDialogMessageW makes it from Escape
        CancelLoading();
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
        ShowProperties(!showProperties_);
        break;
    case IDM_VIEW_EXPAND_ALL:
        tree_.ExpandAll(true);
        break;
    case IDM_VIEW_COLLAPSE_ALL:
        tree_.ExpandAll(false);
        break;
    default:
        break;
    }
}

/// The Edit menu as a context menu of the property list.
void MainWindow::ShowPropertyMenu(POINT point)
{
    if (point.x == -1 && point.y == -1) { // opened with the keyboard
        point = {Scale(20), Scale(20)};
        ClientToScreen(properties_.ListHandle(), &point);
    }
    TrackPopupMenu(GetSubMenu(GetMenu(hwnd_), 1), TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr);
}

/// Returns the selected files, none if the dialog was canceled.
std::vector<std::filesystem::path> MainWindow::AskForFiles(const wchar_t* title)
{
    std::vector<std::filesystem::path> files;
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        return files;
    }
    constexpr COMDLG_FILTERSPEC filters[]{
        {L"C++Builder projects and groups (*.cbproj;*.groupproj)", L"*.cbproj;*.groupproj"},
        {L"C++Builder projects (*.cbproj)", L"*.cbproj"},
        {L"Project groups (*.groupproj)", L"*.groupproj"},
    };
    dialog->SetFileTypes(ARRAYSIZE(filters), filters);
    dialog->SetTitle(title);
    FILEOPENDIALOGOPTIONS options{};
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM);
    ComPtr<IShellItemArray> items;
    DWORD count = 0;
    if (dialog->Show(hwnd_) != S_OK || FAILED(dialog->GetResults(&items)) || FAILED(items->GetCount(&count))) {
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

void MainWindow::Open(std::vector<std::filesystem::path> files)
{
    const bool temporary = files.size() > 1;
    Load({std::move(files), temporary, false});
}

void MainWindow::Add(std::vector<std::filesystem::path> files)
{
    if (files.empty()) {
        return;
    }
    LoadRequest request{{}, true, true};
    if (loader_.Running()) { // starting again drops what is being read, so ask for that as well
        request = loader_.Request();
        request.temporary = true;
    }
    std::ranges::move(files, std::back_inserter(request.files));
    Load(std::move(request));
}

void MainWindow::Load(LoadRequest request)
{
    if (request.files.empty()) {
        return;
    }
    for (std::filesystem::path& file : request.files) {
        std::error_code error;
        if (std::filesystem::path full = std::filesystem::absolute(file, error); !error) {
            file = std::move(full);
        }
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
    LoadRequest& request = result->request;
    if (!result->error.empty()) {
        const std::wstring what = request.files.size() == 1 ? request.files.front().wstring() : L"the files";
        const std::wstring message = L"Cannot open " + what + L"\n\n" + result->error;
        MessageBoxW(hwnd_, message.c_str(), kTitle, MB_OK | MB_ICONERROR);
        return;
    }

    size_t known = 0; // projects to add that were there already
    if (request.add) {
        const size_t count = result->group.projects.size();
        known = count - tree_.Add(std::move(result->group));
        std::ranges::move(request.files, std::back_inserter(open_.files));
        open_.temporary = true;
    } else {
        file_.Clear(); // so that a reload reads the file again, although it is the same one
        tree_.Show(std::move(result->group));
        open_ = std::move(request);
    }

    summary_.clear();
    if (const ProjectGroup& group = tree_.Content(); group.kind != ProjectGroup::Kind::Single) {
        summary_ = std::format(L"{} project{}", group.projects.size(), group.projects.size() == 1 ? L"" : L"s");
        if (const size_t failed = FailedProjects(group); failed > 0) {
            summary_ += std::format(L", {} could not be read", failed);
        }
    }
    SetStatus(known > 0 ? summary_ + std::format(L" ({} already in the group)", known) : summary_);
    UpdateState();
}

/// Keeps what was shown before.
void MainWindow::CancelLoading()
{
    if (loader_.Running()) {
        loader_.Cancel();
        HideProgress();
    }
}

void MainWindow::ShowProgress()
{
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
    KillTimer(hwnd_, kProgressTimer);
    ShowWindow(progress_, SW_HIDE);
    SetStatus(summary_);
}

void MainWindow::SetStatus(const std::wstring& text)
{
    SendMessageW(status_, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(text.c_str()));
}

void MainWindow::CloseFile()
{
    CancelLoading();
    tree_.Clear();
    open_ = {};
    summary_.clear();
    SetStatus(summary_);
    UpdateState();
}

/// Title, enabled commands and properties after a file was opened or closed.
void MainWindow::UpdateState()
{
    ShowSelection();
    const bool open = !open_.files.empty();
    const std::wstring name =
        open_.temporary ? tree_.Content().name : open ? open_.files.front().filename().wstring() : L"";
    const std::wstring title = open ? name + L" - " + kTitle : std::wstring(kTitle);
    SetWindowTextW(hwnd_, title.c_str());
    for (const int id : {IDM_FILE_RELOAD, IDM_FILE_CLOSE, IDM_EDIT_COPY_VALUE, IDM_EDIT_COPY_JSON,
                         IDM_VIEW_EXPAND_ALL, IDM_VIEW_COLLAPSE_ALL}) {
        EnableMenuItem(GetMenu(hwnd_), static_cast<UINT>(id), MF_BYCOMMAND | (open ? MF_ENABLED : MF_GRAYED));
        SendMessageW(toolbar_, TB_ENABLEBUTTON, static_cast<WPARAM>(id), MAKELPARAM(open, 0));
    }
}

/// The properties of the selected node and the content of its file, if it has one.
void MainWindow::ShowSelection()
{
    properties_.Show(tree_.SelectedSections());
    if (const std::wstring& path = tree_.SelectedFile(); path.empty()) {
        file_.Clear();
    } else {
        file_.Show(path);
    }
    SendMessageW(status_, SB_SETTEXTW, 1, reinterpret_cast<LPARAM>(file_.Description().c_str()));
}

void MainWindow::ShowProperties(bool show)
{
    showProperties_ = show;
    properties_.SetVisible(show);
    CheckMenuItem(GetMenu(hwnd_), IDM_VIEW_PROPERTIES, MF_BYCOMMAND | (show ? MF_CHECKED : MF_UNCHECKED));
    SendMessageW(toolbar_, TB_CHECKBUTTON, IDM_VIEW_PROPERTIES, MAKELPARAM(show, 0));
    Layout();
}
