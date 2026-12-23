#include "MainWindow.h"

#include <windowsx.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <string>

#include "Xml.h"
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
constexpr int kSplitterWidth   = 5;   // at 96 DPI
constexpr int kMinTreeWidth    = 120; // at 96 DPI
constexpr int kMinPanelWidth   = 200; // at 96 DPI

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
            properties_.Show(tree_.SelectedSections());
            return 0;
        }
        if (header->hwndFrom == properties_.ListHandle()) {
            properties_.OnNotify(*header);
            return 0;
        }
        break;
    }
    case WM_CTLCOLORSTATIC: // the read-only value below the list; gray would look disabled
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
        const RECT splitter = SplitterRect();
        FillRect(dc, &splitter, GetSysColorBrush(COLOR_BTNFACE));
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_SETCURSOR: {
        POINT point{};
        GetCursorPos(&point);
        ScreenToClient(hwnd_, &point);
        const RECT splitter = SplitterRect();
        if (LOWORD(lParam) == HTCLIENT && PtInRect(&splitter, point)) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return TRUE;
        }
        break;
    }
    case WM_LBUTTONDOWN: {
        const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        const RECT splitter = SplitterRect();
        if (PtInRect(&splitter, point)) {
            dragOffset_ = point.x - splitter.left;
            SetCapture(hwnd_);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (GetCapture() == hwnd_) {
            treeWidth_ = MulDiv(GET_X_LPARAM(lParam) - dragOffset_, USER_DEFAULT_SCREEN_DPI,
                                static_cast<int>(dpi_));
            RECT client{};
            GetClientRect(hwnd_, &client);
            const int limit = MulDiv(client.right, USER_DEFAULT_SCREEN_DPI, static_cast<int>(dpi_)) - kSplitterWidth -
                              kMinPanelWidth;
            treeWidth_ = std::max(kMinTreeWidth, std::min(treeWidth_, limit));
            Layout();
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd_) {
            ReleaseCapture();
        }
        return 0;
    case WM_DESTROY:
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
    if (!toolbar_ || !tree_.Create(hwnd_, kTreeId) ||
        !properties_.Create(hwnd_, kPropertiesId, kValueId)) {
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
        button(Icon::Reload, IDM_FILE_RELOAD, 0, L"Reload (F5)"),
        separator,
        button(Icon::ExpandAll, IDM_VIEW_EXPAND_ALL, 0, L"Expand all"),
        button(Icon::CollapseAll, IDM_VIEW_COLLAPSE_ALL, 0, L"Collapse all"),
        separator,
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
    properties_.SetFont(font, dpi_);

    if (icons_) {
        ImageList_Destroy(icons_);
    }
    if (font_) {
        DeleteObject(font_);
    }
    icons_ = icons;
    font_  = font;
}

RECT MainWindow::SplitterRect() const
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    RECT toolbar{};
    GetWindowRect(toolbar_, &toolbar);
    const int left = Scale(treeWidth_);
    return {left, toolbar.bottom - toolbar.top, left + Scale(kSplitterWidth), client.bottom};
}

void MainWindow::Layout()
{
    SendMessageW(toolbar_, TB_AUTOSIZE, 0, 0); // also moves it to the top at full width
    const RECT splitter = SplitterRect();
    MoveWindow(tree_.Handle(), 0, splitter.top, splitter.left,
               std::max(0L, splitter.bottom - splitter.top), TRUE);
    RECT client{};
    GetClientRect(hwnd_, &client);
    properties_.Move({splitter.right, splitter.top, client.right, client.bottom});
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void MainWindow::OnCommand(int id)
{
    switch (id) {
    case IDM_FILE_OPEN:
        OpenWithDialog();
        break;
    case IDM_FILE_RELOAD:
        if (!file_.empty()) {
            Open(std::filesystem::path(file_)); // a copy: Open() assigns file_
        }
        break;
    case IDM_FILE_CLOSE:
        CloseFile();
        break;
    case IDM_FILE_EXIT:
        DestroyWindow(hwnd_);
        break;
    case IDM_EDIT_COPY_VALUE:
        properties_.CopyValue();
        break;
    case IDM_EDIT_COPY_JSON:
        properties_.CopyAllAsJson();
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

void MainWindow::OpenWithDialog()
{
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        return;
    }
    constexpr COMDLG_FILTERSPEC filters[]{
        {L"C++Builder projects and groups (*.cbproj;*.groupproj)", L"*.cbproj;*.groupproj"},
        {L"C++Builder projects (*.cbproj)", L"*.cbproj"},
        {L"Project groups (*.groupproj)", L"*.groupproj"},
    };
    dialog->SetFileTypes(ARRAYSIZE(filters), filters);
    if (dialog->Show(hwnd_) != S_OK) { // canceled
        return;
    }
    ComPtr<IShellItem> item;
    wchar_t* path = nullptr;
    if (SUCCEEDED(dialog->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        const std::filesystem::path file(path);
        CoTaskMemFree(path);
        Open(file);
    }
}

void MainWindow::Open(const std::filesystem::path& file)
{
    std::error_code ignored;
    std::filesystem::path full = std::filesystem::absolute(file, ignored);
    if (full.empty()) {
        full = file;
    }
    try {
        if (EqualNoCase(full.extension().wstring(), L".groupproj")) {
            tree_.Show(LoadProjectGroup(full));
        } else {
            tree_.Show(LoadProject(full));
        }
    } catch (const xml::Error& error) {
        const std::wstring message = L"Cannot open " + full.wstring() + L"\n\n" + error.Message();
        MessageBoxW(hwnd_, message.c_str(), kTitle, MB_OK | MB_ICONERROR);
        return;
    }
    file_ = std::move(full);
    UpdateState();
}

void MainWindow::CloseFile()
{
    tree_.Clear();
    file_.clear();
    UpdateState();
}

/// Title, enabled commands and properties after a file was opened or closed.
void MainWindow::UpdateState()
{
    properties_.Show(tree_.SelectedSections());
    const bool open = !file_.empty();
    const std::wstring title = open ? file_.filename().wstring() + L" - " + kTitle : std::wstring(kTitle);
    SetWindowTextW(hwnd_, title.c_str());
    for (const int id : {IDM_FILE_RELOAD, IDM_FILE_CLOSE, IDM_EDIT_COPY_VALUE, IDM_EDIT_COPY_JSON,
                         IDM_VIEW_EXPAND_ALL, IDM_VIEW_COLLAPSE_ALL}) {
        EnableMenuItem(GetMenu(hwnd_), static_cast<UINT>(id), MF_BYCOMMAND | (open ? MF_ENABLED : MF_GRAYED));
        SendMessageW(toolbar_, TB_ENABLEBUTTON, static_cast<WPARAM>(id), MAKELPARAM(open, 0));
    }
}
