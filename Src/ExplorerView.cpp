#include "ExplorerView.h"

#include <windowsx.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <exception>
#include <format>
#include <iterator>
#include <mutex>
#include <stop_token>
#include <thread>
#include <utility>

#include "ClearButton.h"
#include "Clipboard.h"
#include "NamePattern.h"
#include "ShellMenu.h"
#include "Theme.h"
#include "TreeText.h"

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kClassName[]   = L"CbprojEditorExplorerView";
constexpr UINT_PTR kScanTimer    = 1;
constexpr UINT kScanDelay        = 250; // ms after the last key
constexpr UINT_PTR kSelectTimer  = 2;
constexpr UINT kSelectDelay      = 200; // ms, so that the arrow keys can run through the tree
constexpr UINT_PTR kShowTimer    = 3;
constexpr UINT kShowInterval     = USER_TIMER_MINIMUM; // from the end of one turn to the next
constexpr auto kShowTime         = std::chrono::milliseconds(12); // for the hits of one turn
constexpr size_t kMaxChildren    = 5000; // of a folder; the filter finds the rest
constexpr uint64_t kMaxCopySize  = 512ull * 1024 * 1024;

// Sizes at 96 DPI
constexpr int kPadding    = 4;
constexpr int kGap        = 2;
constexpr int kItemHeight = 20;

bool SkippedFolder(const wchar_t* name)
{
    return wcscmp(name, L".git") == 0 || wcscmp(name, L".svn") == 0 || wcscmp(name, L".hg") == 0;
}

/// The names from the root down to the path, none if they are the same; nothing if it is not below it.
std::optional<std::vector<std::wstring>> PartsBelow(const fs::path& root, const fs::path& path)
{
    const fs::path base = root.lexically_normal();
    const fs::path full = path.lexically_normal();
    auto at = full.begin();
    for (const fs::path& part : base) {
        if (part.empty()) { // after a separator at the end
            continue;
        }
        if (at == full.end() || !EqualNoCase(part.native(), at->native())) {
            return std::nullopt;
        }
        ++at;
    }
    std::vector<std::wstring> parts;
    std::copy_if(at, full.end(), std::back_inserter(parts), [](const fs::path& part) { return !part.empty(); });
    return parts;
}

std::wstring RootName(const fs::path& root)
{
    const std::wstring name = root.filename().wstring();
    return name.empty() ? root.wstring() : name; // a drive has no name
}

std::wstring Plural(size_t count, const wchar_t* noun)
{
    return std::format(L"{} {}{}", count, noun, count == 1 ? L"" : L"s");
}

std::wstring ErrorText(DWORD error)
{
    wchar_t text[512]{};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0, text,
                   ARRAYSIZE(text), nullptr);
    StrTrimW(text, L" \r\n");
    return *text ? text : std::format(L"Error {}", error);
}

std::wstring SizeText(uint64_t size)
{
    wchar_t text[64]{};
    StrFormatByteSizeW(static_cast<LONGLONG>(size), text, ARRAYSIZE(text));
    return size < 1024 ? text : std::format(L"{} ({} bytes)", text, size);
}

/// In the format of the user; the time is local already.
std::wstring TimeText(const SYSTEMTIME& time)
{
    wchar_t date[80]{};
    wchar_t clock[80]{};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &time, nullptr, date, ARRAYSIZE(date), nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &time, nullptr, clock, ARRAYSIZE(clock));
    return std::wstring(date) + L" " + clock;
}

bool IsProject(const fs::path& file)
{
    const std::wstring extension = file.extension().wstring();
    return EqualNoCase(extension, L".cbproj") || EqualNoCase(extension, L".groupproj");
}

/// The last part of a path, also of a folder in an archive, which ends with a separator.
std::wstring NameOf(std::wstring path)
{
    while (path.size() > 1 && path.ends_with(L'\\')) {
        path.pop_back();
    }
    const size_t separator = path.rfind(L'\\');
    return separator == std::wstring::npos || separator + 1 == path.size() ? path : path.substr(separator + 1);
}

} // namespace

/// Shared by the window and the thread of the scan. The window lets go of it to forget about the scan.
struct ExplorerView::Scan {
    std::stop_source stop;
    std::mutex mutex; ///< For all below.
    std::vector<ExplorerScan::Hit> hits;
    bool done = false;
    ExplorerScan::Summary summary;
};

bool ShowInFileExplorer(const fs::path& path)
{
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    // The call returns only after the window is there, which can take until its timeout of many seconds.
    std::thread([path] {
        if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
            return;
        }
        if (const PIDLIST_ABSOLUTE item = ILCreateFromPathW(path.c_str())) {
            SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
            ILFree(item);
        }
        CoUninitialize();
    }).detach();
    return true;
}

// --- ExplorerItem ---

std::wstring ExplorerItem::Title() const
{
    std::wstring title = file.wstring();
    if (!entry.empty()) {
        title += L'\\';
        title += entry;
        std::ranges::replace(title, L'/', L'\\');
    }
    return title;
}

fs::path ExplorerItem::OnDisk(uint64_t maxSize, std::wstring& problem) const
{
    return entry.empty() ? file : Zip::ExtractToTemp(file, entry, maxSize, {}, problem);
}

std::vector<PropertySection> ExplorerItem::Properties() const
{
    PropertySection section{folder ? L"Folder" : L"File", {}};
    std::vector<Property>& properties = section.properties;
    if (!entry.empty()) {
        std::wstring name = entry;
        if (name.back() == L'/') {
            name.pop_back();
        }
        properties = {{L"Name", name.substr(name.rfind(L'/') + 1)}, {L"Path", Title()}, {L"Archive", file.wstring()}};
        const Zip::Directory directory = Zip::ReadDirectory(file);
        const auto found = std::ranges::find(directory.entries, entry, &Zip::Entry::name);
        if (found != directory.entries.end() && !folder) {
            properties.push_back({L"Size", SizeText(found->size)});
            properties.push_back({L"Packed size", SizeText(found->packed)});
            FILETIME time{};
            SYSTEMTIME local{};
            if (DosDateTimeToFileTime(found->dosDate, found->dosTime, &time) && FileTimeToSystemTime(&time, &local)) {
                properties.push_back({L"Modified", TimeText(local)});
            }
        }
        return {section};
    }
    properties = {{L"Name", RootName(file)}, {L"Path", file.wstring()}};
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &data)) {
        properties.push_back({L"Error", ErrorText(GetLastError())});
        return {section};
    }
    if (!folder) {
        properties.push_back({L"Size", SizeText(static_cast<uint64_t>(data.nFileSizeHigh) << 32 | data.nFileSizeLow)});
    }
    for (const auto& [name, time] : {std::pair{L"Modified", data.ftLastWriteTime}, {L"Created", data.ftCreationTime}}) {
        SYSTEMTIME utc{};
        SYSTEMTIME local{};
        if (FileTimeToSystemTime(&time, &utc) && SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local)) {
            properties.push_back({name, TimeText(local)});
        }
    }
    if (data.dwFileAttributes & FILE_ATTRIBUTE_READONLY && !folder) { // on a folder it means something else
        properties.push_back({L"Read-only", L"Yes"});
    }
    return {section};
}

// --- The window ---

bool ExplorerView::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

bool ExplorerView::Create(HWND parent, int id, const Settings::Explorer& settings, Owner& owner)
{
    owner_  = &owner;
    roots_  = settings.roots;
    chosen_ = !roots_.empty();
    if (!CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, nullptr, WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), this)) {
        return false;
    }
    for (const auto& [option, on] : {std::pair{kFilterCase, settings.filterMatchCase},
                                     {kFilterRegex, settings.filterRegex},
                                     {kFlat, settings.flat},
                                     {kSearchCase, settings.matchCase},
                                     {kSearchWord, settings.wholeWord},
                                     {kSearchRegex, settings.searchRegex}}) {
        CheckDlgButton(hwnd_, option, on ? BST_CHECKED : BST_UNCHECKED);
    }
    return true;
}

LRESULT CALLBACK ExplorerView::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<ExplorerView*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<ExplorerView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT ExplorerView::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_CREATE:
        return CreateControls() ? 0 : -1;
    case WM_DESTROY:
        CancelScan();
        return 0;
    case WM_SIZE:
        Layout();
        return 0;
    case WM_SETFOCUS:
        SetFocus(tree_);
        return 0;
    case WM_TIMER:
        if (wParam == kScanTimer) {
            Rebuild();
        } else if (wParam == kShowTimer) {
            ShowHits();
        } else {
            NotifySelection(false);
        }
        return 0;
    case WM_COMMAND:
        OnCommand(LOWORD(wParam), HIWORD(wParam));
        return 0;
    case WM_NOTIFY:
        return OnNotify(*reinterpret_cast<NMHDR*>(lParam));
    case WM_CONTEXTMENU:
        if (reinterpret_cast<HWND>(wParam) == tree_) {
            OnContextMenu({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            return 0;
        }
        break;
    case WM_DROPFILES:
        OnDropFiles(reinterpret_cast<HDROP>(wParam));
        return 0;
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        const Palette& colors = Theme::Colors();
        const bool problem = problem_ && GetDlgCtrlID(reinterpret_cast<HWND>(lParam)) == kStatus;
        SetTextColor(reinterpret_cast<HDC>(wParam), problem ? colors.error : colors.faceText);
        SetBkColor(reinterpret_cast<HDC>(wParam), colors.face);
        return reinterpret_cast<LRESULT>(Theme::Brush(colors.face));
    }
    case WM_ERASEBKGND: {
        RECT client{};
        GetClientRect(hwnd_, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client, Theme::Brush(Theme::Colors().face));
        return TRUE;
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

bool ExplorerView::CreateControls()
{
    const auto control = [this](const wchar_t* className, const wchar_t* text, DWORD style, int id, DWORD exStyle = 0) {
        return CreateWindowExW(exStyle, className, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, hwnd_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    };
    tips_ = CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT,
                            CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hwnd_, nullptr, GetModuleHandleW(nullptr),
                            nullptr);
    if (!tips_) {
        return false;
    }
    SendMessageW(tips_, TTM_SETMAXTIPWIDTH, 0, 400);

    // In the order of the Tab key.
    constexpr DWORD option = WS_TABSTOP | BS_AUTOCHECKBOX | BS_PUSHLIKE;
    const struct {
        int id;
        const wchar_t* text; ///< Of a field, what it shows while it is empty.
        const wchar_t* tip;
    } controls[]{
        {kFilter, L"Filter names, e.g. *.cpp; *.h",
         L"Shows only the files and folders whose name matches, also in ZIP archives. * stands for any characters, ? "
         L"for one, and ; separates several patterns. Without wildcards, the name has to contain the text."},
        {kFilterCase, L"Aa", L"Match case in names (Alt+C)"},
        {kFilterRegex, L".*", L"The filter is a regular expression, ECMAScript syntax (Alt+R)"},
        {kFlat, L"\u2261", L"List the files without their folders (Alt+L)"},
        {kSearch, L"Search in files (Ctrl+Shift+F)",
         L"Lists the lines with this text, in the text files that the filter leaves, also in ZIP archives."},
        {kSearchCase, L"Aa", L"Match case (Alt+C)"},
        {kSearchWord, L"W", L"Whole word (Alt+W)"},
        {kSearchRegex, L".*", L"Regular expression, ECMAScript syntax (Alt+R)"},
    };
    for (const auto& [id, text, tip] : controls) {
        const bool field = id == kFilter || id == kSearch;
        const HWND created = field ? control(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, id, WS_EX_CLIENTEDGE)
                                   : control(WC_BUTTONW, text, option, id);
        if (!created) {
            return false;
        }
        if (field) {
            SendMessageW(created, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(text));
            SetWindowSubclass(created, EditProc, 0, reinterpret_cast<DWORD_PTR>(this));
            AddClearButton(created);
        }
        TTTOOLINFOW info{};
        info.cbSize   = sizeof(info);
        info.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
        info.hwnd     = hwnd_;
        info.uId      = reinterpret_cast<UINT_PTR>(created);
        info.lpszText = const_cast<LPWSTR>(tip);
        SendMessageW(tips_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
    }
    const HWND status =
        control(WC_STATICW, L"", SS_LEFTNOWORDWRAP | SS_CENTERIMAGE | SS_NOPREFIX | SS_ENDELLIPSIS, kStatus);
    tree_ = control(WC_TREEVIEWW, L"Filesystem",
                    WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS | TVS_FULLROWSELECT |
                        TVS_INFOTIP | TVS_DISABLEDRAGDROP,
                    kTree);
    if (!status || !tree_) {
        return false;
    }
    TreeView_SetExtendedStyle(tree_, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    SetWindowSubclass(tree_, TreeProc, 0, reinterpret_cast<DWORD_PTR>(this));
    DragAcceptFiles(hwnd_, TRUE);
    return true;
}

LRESULT CALLBACK ExplorerView::EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<ExplorerView*>(data);
    const bool filter = GetDlgCtrlID(hwnd) == kFilter;
    switch (msg) {
    case WM_GETDLGCODE:
        // Otherwise IsDialogMessageW takes Enter for a default button. Escape stays with the main window.
        if (const auto* message = reinterpret_cast<const MSG*>(lParam); message && message->wParam == VK_RETURN) {
            return DLGC_WANTMESSAGE;
        }
        break;
    case WM_KEYDOWN:
        if (wParam == VK_RETURN) {
            self.Rebuild();
            return 0;
        }
        if (wParam == VK_DOWN) {
            filter ? self.FocusSearch() : static_cast<void>(SetFocus(self.tree_));
            return 0;
        }
        if (wParam == VK_UP && !filter) {
            self.FocusFilter();
            return 0;
        }
        break;
    case WM_CHAR:
        if (wParam == L'\r') { // done above; the control would beep
            return 0;
        }
        break;
    case WM_SYSKEYDOWN: {
        const int option = wParam == 'C'              ? (filter ? kFilterCase : kSearchCase)
                           : wParam == 'R'            ? (filter ? kFilterRegex : kSearchRegex)
                           : wParam == 'W' && !filter ? kSearchWord
                           : wParam == 'L'            ? kFlat
                                                      : 0;
        if (option) {
            // Its character would look for a menu and beep.
            MSG character{};
            PeekMessageW(&character, hwnd, WM_SYSCHAR, WM_SYSCHAR, PM_REMOVE);
            CheckDlgButton(self.hwnd_, option, self.Checked(option) ? BST_UNCHECKED : BST_CHECKED);
            self.OnCommand(option, BN_CLICKED);
            return 0;
        }
        break;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, EditProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK ExplorerView::TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<ExplorerView*>(data);
    switch (msg) {
    case WM_GETDLGCODE:
        if (const auto* message = reinterpret_cast<const MSG*>(lParam); message && message->wParam == VK_RETURN) {
            return DLGC_WANTMESSAGE; // for NM_RETURN
        }
        break;
    case WM_LBUTTONDOWN:
        if (self.OnTreeClick({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}, wParam)) {
            return 0;
        }
        break;
    case WM_KEYDOWN:
        if ((wParam == 'C' || wParam == VK_INSERT) && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_SHIFT) >= 0) {
            self.CopySelection();
            return 0;
        }
        break;
    case WM_CHAR:
        if (wParam == 3 || wParam == L'\r') { // Ctrl+C and Enter; the tree would look for an item and beep
            return 0;
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, TreeProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void ExplorerView::OnCommand(int id, int code)
{
    switch (id) {
    case kFilter:
    case kSearch:
        if (code == EN_CHANGE) {
            OnFieldChanged(id);
        } else if (code == EN_SETFOCUS) {
            owner_->OnExplorerFocus();
        }
        break;
    case kFilterCase:
    case kFilterRegex:
        SaveSettings();
        if (!Text(kFilter).empty()) {
            Rebuild();
        }
        break;
    case kSearchCase:
    case kSearchWord:
    case kSearchRegex:
        SaveSettings();
        if (!Text(kSearch).empty()) {
            Rebuild();
        }
        break;
    case kFlat:
        SaveSettings();
        if (scanMode_) {
            Rebuild();
        }
        break;
    default:
        break;
    }
}

/// The scan for the text before is of no use any more. The next one starts when the user stops typing.
void ExplorerView::OnFieldChanged(int id)
{
    CancelScan();
    stopped_ = false;
    if (!Text(kFilter).empty() || !Text(kSearch).empty()) {
        SetStatus(L"Searching...", false);
    }
    SetTimer(hwnd_, kScanTimer, Text(id).empty() ? USER_TIMER_MINIMUM : kScanDelay, nullptr);
}

void ExplorerView::Show(bool show)
{
    ShowWindow(hwnd_, show ? SW_SHOWNA : SW_HIDE);
    if (show && outdated_) {
        Rebuild();
    }
}

void ExplorerView::Move(const RECT& area)
{
    MoveWindow(hwnd_, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top),
               TRUE);
}

void ExplorerView::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    for (int id = kFilter; id <= kTree; ++id) {
        SendDlgItemMessageW(hwnd_, id, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    TreeView_SetItemHeight(tree_, Scale(kItemHeight));
    // The icons of Windows, in the size for the DPI of the system.
    SHFILEINFOW info{};
    const DWORD_PTR icons = SHGetFileInfoW(L"folder", FILE_ATTRIBUTE_DIRECTORY, &info, sizeof(info),
                                           SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES);
    TreeView_SetImageList(tree_, reinterpret_cast<HIMAGELIST>(icons), TVSIL_NORMAL);
    Layout();
}

void ExplorerView::ApplyTheme()
{
    for (int id = kFilter; id <= kTree; ++id) {
        Theme::ApplyToControl(GetDlgItem(hwnd_, id));
    }
    Theme::ApplyToControl(tips_);
    InvalidateRect(hwnd_, nullptr, TRUE);
}

/// Two rows of a field with its options, the status and the tree.
void ExplorerView::Layout()
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    TEXTMETRICW metrics{};
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);

    const int pad    = Scale(kPadding);
    const int gap    = Scale(kGap);
    const int height = metrics.tmHeight + Scale(8); // the buttons are square
    const auto move = [this](int id, int x, int y, int w, int h) {
        MoveWindow(GetDlgItem(hwnd_, id), x, y, std::max(0, w), std::max(0, h), TRUE);
    };
    int y = pad;
    for (const int field : {kFilter, kSearch}) {
        const int buttons = client.right - pad - 3 * height - 2 * gap;
        move(field, pad, y, buttons - gap - pad, height);
        for (int i = 0; i < 3; ++i) {
            move(field + 1 + i, buttons + i * (height + gap), y, height, height);
        }
        y += height + pad;
    }
    move(kStatus, pad, y, client.right - 2 * pad, metrics.tmHeight);
    y += metrics.tmHeight + pad;
    move(kTree, 0, y, client.right, client.bottom - y);
}

std::wstring ExplorerView::Text(int id) const
{
    const HWND field = GetDlgItem(hwnd_, id);
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(field)) + 1, L'\0');
    text.resize(static_cast<size_t>(GetWindowTextW(field, text.data(), static_cast<int>(text.size()))));
    return text;
}

void ExplorerView::FocusFilter() const
{
    SetFocus(GetDlgItem(hwnd_, kFilter));
    SendDlgItemMessageW(hwnd_, kFilter, EM_SETSEL, 0, -1);
}

void ExplorerView::FocusSearch() const
{
    SetFocus(GetDlgItem(hwnd_, kSearch));
    SendDlgItemMessageW(hwnd_, kSearch, EM_SETSEL, 0, -1);
}

void ExplorerView::OnEscape()
{
    if (!scan_ && ClearField()) {
        return;
    }
    const bool waiting = KillTimer(hwnd_, kScanTimer);
    if (scan_ || waiting) {
        CancelScan();
        stopped_ = true;
        UpdateStatus();
    }
}

/// The one with the focus. Returns false if there was nothing to clear.
bool ExplorerView::ClearField()
{
    const int id = GetDlgCtrlID(GetFocus());
    if ((id != kFilter && id != kSearch) || Text(id).empty()) {
        return false;
    }
    SetDlgItemTextW(hwnd_, id, L"");
    Rebuild();
    return true;
}

std::optional<SearchParameters> ExplorerView::Search() const
{
    SearchParameters search;
    search.names   = Text(kFilter);
    search.content = Text(kSearch);
    if (search.Empty()) {
        return std::nullopt;
    }
    // The options of an empty field make no difference, so that the same search is found again without them.
    if (!search.names.empty()) {
        search.namesMatchCase = Checked(kFilterCase);
        search.namesRegex     = Checked(kFilterRegex);
    }
    if (!search.content.empty()) {
        search.matchCase    = Checked(kSearchCase);
        search.wholeWord    = Checked(kSearchWord);
        search.contentRegex = Checked(kSearchRegex);
    }
    search.flat = Checked(kFlat);
    if (chosen_) {
        search.folders = roots_;
    }
    return search;
}

void ExplorerView::SetSearch(const SearchParameters& search)
{
    if (!search.folders.empty()) {
        roots_  = search.folders;
        chosen_ = true;
    } else if (!projectFolders_.empty()) { // without a project, those that are there are better than none
        roots_  = projectFolders_;
        chosen_ = false;
    }
    archives_.clear();
    for (const auto& [option, on] : {std::pair{kFilterCase, search.namesMatchCase},
                                     {kFilterRegex, search.namesRegex},
                                     {kFlat, search.flat},
                                     {kSearchCase, search.matchCase},
                                     {kSearchWord, search.wholeWord},
                                     {kSearchRegex, search.contentRegex}}) {
        CheckDlgButton(hwnd_, option, on ? BST_CHECKED : BST_UNCHECKED);
    }
    SetDlgItemTextW(hwnd_, kFilter, search.names.c_str());
    SetDlgItemTextW(hwnd_, kSearch, search.content.c_str());
    SaveSettings();
    Rebuild();
}

void ExplorerView::SaveSettings() const
{
    Settings::Explorer settings;
    if (chosen_) {
        settings.roots = roots_;
    }
    settings.filterMatchCase = Checked(kFilterCase);
    settings.filterRegex     = Checked(kFilterRegex);
    settings.flat            = Checked(kFlat);
    settings.matchCase       = Checked(kSearchCase);
    settings.wholeWord       = Checked(kSearchWord);
    settings.searchRegex     = Checked(kSearchRegex);
    Settings::SaveExplorer(settings);
}

// --- The tree ---

void ExplorerView::SetRoots(std::vector<fs::path> roots, bool chosen)
{
    roots_  = std::move(roots);
    chosen_ = chosen;
    archives_.clear();
    if (GetWindowLongPtrW(hwnd_, GWL_STYLE) & WS_VISIBLE) { // also while the main window is not shown
        Rebuild();
    } else {
        outdated_ = true;
    }
}

void ExplorerView::SetProjectFolders(std::vector<fs::path> folders)
{
    projectFolders_ = std::move(folders);
    if (!chosen_ && roots_ != projectFolders_) {
        SetRoots(projectFolders_, false);
    }
}

void ExplorerView::Refresh()
{
    const std::optional<ExplorerItem> selected = ItemOf(TreeView_GetSelection(tree_));
    archives_.clear();
    Rebuild();
    if (selected && selected->entry.empty()) {
        Select(selected->file);
    }
}

void ExplorerView::CollapseAll()
{
    for (HTREEITEM root = TreeView_GetRoot(tree_); root; root = TreeView_GetNextSibling(tree_, root)) {
        TreeView_Expand(tree_, root, TVE_COLLAPSE);
    }
}

/// Everything, or what matches if there is a filter or a search.
void ExplorerView::Rebuild()
{
    KillTimer(hwnd_, kScanTimer);
    outdated_ = false;
    stopped_  = false;
    CancelScan();
    owner_->OnExplorerSearch();
    if (Text(kFilter).empty() && Text(kSearch).empty()) {
        ShowRoots();
        return;
    }
    std::wregex names;
    std::wregex content;
    if (std::wstring error; !ExplorerScan::Prepare(MakeQuery(), names, content, error)) {
        SetStatus(error, true); // the tree stays as it is
        return;
    }
    StartScan();
}

void ExplorerView::DeleteItems()
{
    KillTimer(hwnd_, kSelectTimer);
    selecting_ = true;
    TreeView_DeleteAllItems(tree_);
    selecting_ = false;
    nodes_.clear();
    extra_.clear();
    scanItems_.clear();
    anchor_ = nullptr;
}

void ExplorerView::ShowRoots()
{
    SendMessageW(tree_, WM_SETREDRAW, FALSE, 0);
    DeleteItems();
    scanMode_ = false;
    for (const fs::path& root : roots_) {
        std::error_code error;
        const bool folder = fs::is_directory(root, error);
        const bool exists = folder || fs::exists(root, error);
        const Kind kind   = !exists                          ? Kind::Note
                            : folder                         ? Kind::Folder
                            : Zip::HasArchiveExtension(root) ? Kind::Archive
                                                             : Kind::File;
        const std::wstring text = exists ? RootName(root) : root.wstring() + L" (not found)";
        const HTREEITEM item    = Insert(TVI_ROOT, kind, text, root, {});
        NodeOf(item)->root = true;
    }
    if (roots_.size() == 1) {
        TreeView_Expand(tree_, TreeView_GetRoot(tree_), TVE_EXPAND);
    }
    SendMessageW(tree_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(tree_, nullptr, TRUE);
    UpdateStatus();
}

ExplorerView::Node* ExplorerView::NodeOf(HTREEITEM item) const
{
    TVITEMW data{};
    data.mask  = TVIF_PARAM;
    data.hItem = item;
    return item && TreeView_GetItem(tree_, &data) ? reinterpret_cast<Node*>(data.lParam) : nullptr;
}

int ExplorerView::IconOf(Kind kind, const std::wstring& name, bool open)
{
    if (kind == Kind::Match || kind == Kind::Note) {
        return I_IMAGENONE;
    }
    const bool folder = kind == Kind::Folder || kind == Kind::ArchiveFolder;
    const std::wstring key = folder ? (open ? L"<open>" : L"<folder>") : ToLower(fs::path(name).extension().native());
    if (const auto found = icons_.find(key); found != icons_.end()) {
        return found->second;
    }
    SHFILEINFOW info{};
    SHGetFileInfoW((folder ? L"folder" : L"file" + key).c_str(),
                   folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &info, sizeof(info),
                   SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES | (open ? SHGFI_OPENICON : 0u));
    icons_.emplace(key, info.iIcon);
    return info.iIcon;
}

HTREEITEM ExplorerView::Insert(HTREEITEM parent, Kind kind, const std::wstring& text, fs::path file, std::wstring entry,
                               bool expanded)
{
    nodes_.push_back(std::make_unique<Node>());
    Node& node = *nodes_.back();
    node.kind  = kind;
    node.file  = std::move(file);
    node.entry = std::move(entry);

    Node* above = parent == TVI_ROOT ? nullptr : NodeOf(parent);
    TVINSERTSTRUCTW insert{};
    insert.hParent      = parent;
    insert.hInsertAfter = above && above->last ? above->last : TVI_LAST; // which goes through all children
    TVITEMEXW& item     = insert.itemex;
    item.mask           = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_EXPANDEDIMAGE | TVIF_STATE |
                TVIF_CHILDREN;
    item.pszText        = const_cast<wchar_t*>(text.c_str());
    item.lParam         = reinterpret_cast<LPARAM>(&node);
    item.iImage         = IconOf(kind, text, false);
    item.iSelectedImage = item.iImage;
    item.iExpandedImage = IconOf(kind, text, true);
    item.stateMask      = TVIS_EXPANDED;
    item.state          = expanded ? TVIS_EXPANDED : 0;
    // A folder gets its button before it is read.
    item.cChildren = expanded || kind == Kind::Folder || kind == Kind::Archive || kind == Kind::ArchiveFolder;
    const HTREEITEM inserted = TreeView_InsertItem(tree_, &insert);
    if (above && inserted) {
        above->last = inserted;
    }
    return inserted;
}

const ExplorerView::Archive& ExplorerView::ArchiveOf(const fs::path& file)
{
    const auto [found, added] = archives_.try_emplace(file);
    if (added) {
        found->second.directory = Zip::ReadDirectory(file);
        found->second.tree      = Zip::BuildTree(found->second.directory);
    }
    return found->second;
}

void ExplorerView::Populate(HTREEITEM item)
{
    Node* node = NodeOf(item);
    if (!node || node->populated) {
        return;
    }
    node->populated = true;
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    if (node->kind == Kind::Folder) {
        PopulateFolder(item, node->file);
    } else if (node->kind == Kind::Archive || node->kind == Kind::ArchiveFolder) {
        PopulateArchive(item, *node);
    }
    SetCursor(previous);
    if (!TreeView_GetChild(tree_, item)) { // needs no button
        TVITEMW data{};
        data.mask  = TVIF_CHILDREN;
        data.hItem = item;
        TreeView_SetItem(tree_, &data);
    }
}

void ExplorerView::PopulateFolder(HTREEITEM item, const fs::path& folder)
{
    struct Child {
        std::wstring name;
        bool folder;
    };
    std::vector<Child> children;
    WIN32_FIND_DATAW data{};
    const HANDLE find = FindFirstFileExW((folder / L"*").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr,
                                         FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE) {
        if (const DWORD error = GetLastError(); error != ERROR_FILE_NOT_FOUND) {
            InsertNote(item, ErrorText(error));
        }
        return;
    }
    do {
        const bool isFolder = data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
        if (wcscmp(data.cFileName, L".") != 0 && wcscmp(data.cFileName, L"..") != 0 &&
            !(isFolder && SkippedFolder(data.cFileName))) {
            children.push_back({data.cFileName, isFolder});
        }
    } while (FindNextFileW(find, &data));
    FindClose(find);

    // Folders first, then as in Explorer, which compares digits as numbers.
    std::ranges::sort(children, [](const Child& a, const Child& b) {
        return a.folder != b.folder ? a.folder : StrCmpLogicalW(a.name.c_str(), b.name.c_str()) < 0;
    });
    for (size_t i = 0; i < std::min(children.size(), kMaxChildren); ++i) {
        const Child& child = children[i];
        const Kind kind    = child.folder                           ? Kind::Folder
                             : Zip::HasArchiveExtension(child.name) ? Kind::Archive
                                                                    : Kind::File;
        Insert(item, kind, child.name, folder / child.name, {});
    }
    if (children.size() > kMaxChildren) {
        InsertNote(item, std::format(L"{} more; the filter finds them", children.size() - kMaxChildren));
    }
}

void ExplorerView::PopulateArchive(HTREEITEM item, const Node& node)
{
    const Archive& archive = ArchiveOf(node.file);
    const std::wstring& problem = archive.directory.problem;
    if (archive.directory.entries.empty()) {
        InsertNote(item, problem.empty() ? L"The archive is empty." : problem);
        return;
    }
    const int index = archive.tree.Find(node.entry); // the archive itself for an empty path
    if (index < 0) {
        return;
    }
    const std::vector<int>& children = archive.tree.nodes[static_cast<size_t>(index)].children;
    for (size_t i = 0; i < std::min(children.size(), kMaxChildren); ++i) {
        const Zip::Tree::Node& child = archive.tree.nodes[static_cast<size_t>(children[i])];
        Insert(item, child.folder ? Kind::ArchiveFolder : Kind::ArchiveFile, child.name, node.file, child.path);
    }
    if (children.size() > kMaxChildren) {
        InsertNote(item, std::format(L"{} more; the filter finds them", children.size() - kMaxChildren));
    }
    if (node.kind == Kind::Archive && !problem.empty()) {
        InsertNote(item, problem);
    }
}

bool ExplorerView::Select(const fs::path& path)
{
    if (scanMode_ || path.empty()) {
        return false;
    }
    for (HTREEITEM root = TreeView_GetRoot(tree_); root; root = TreeView_GetNextSibling(tree_, root)) {
        const Node& node = *NodeOf(root);
        const auto parts = PartsBelow(node.file, path);
        if (!parts || (!parts->empty() && node.kind != Kind::Folder)) {
            continue;
        }
        HTREEITEM item = root;
        for (const std::wstring& part : *parts) {
            Populate(item);
            HTREEITEM child = TreeView_GetChild(tree_, item);
            while (child && !EqualNoCase(NodeOf(child)->file.filename().native(), part)) {
                child = TreeView_GetNextSibling(tree_, child);
            }
            if (!child) {
                return false; // gone, or in one of the folders that are left out
            }
            TreeView_Expand(tree_, item, TVE_EXPAND);
            item = child;
        }
        selecting_ = true;
        ClearExtraSelection();
        TreeView_SelectItem(tree_, item);
        TreeView_EnsureVisible(tree_, item);
        selecting_ = false;
        anchor_ = item;
        return true;
    }
    return false;
}

// --- Filter and search ---

ExplorerScan::Query ExplorerView::MakeQuery() const
{
    ExplorerScan::Query query;
    query.roots          = roots_;
    query.names          = Text(kFilter);
    query.namesRegex     = Checked(kFilterRegex);
    query.namesMatchCase = Checked(kFilterCase);
    query.content        = Text(kSearch);
    query.contentRegex   = Checked(kSearchRegex);
    query.matchCase      = Checked(kSearchCase);
    query.wholeWord      = Checked(kSearchWord);
    return query;
}

/// Does not wait for the thread, which may hang on a network drive.
void ExplorerView::CancelScan()
{
    KillTimer(hwnd_, kShowTimer);
    if (scan_) {
        scan_->stop.request_stop();
        scan_.reset();
    }
    hits_.clear();
    hitItem_ = nullptr;
}

void ExplorerView::StartScan()
{
    SendMessageW(tree_, WM_SETREDRAW, FALSE, 0);
    DeleteItems();
    SendMessageW(tree_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(tree_, nullptr, TRUE);
    scan_         = std::make_shared<Scan>();
    scanMode_     = true;
    summary_      = {};
    shownFiles_   = 0;
    shownFolders_ = 0;
    shownMatches_ = 0;
    measured_     = false;
    UpdateStatus();

    // Detached, since a network drive that does not answer must not block the window.
    std::thread([scan = scan_, query = MakeQuery()] {
        ExplorerScan::Summary summary;
        try {
            summary = ExplorerScan::Run(query, scan->stop.get_token(), [&scan](std::vector<ExplorerScan::Hit>&& hits) {
                const std::lock_guard lock(scan->mutex);
                std::ranges::move(hits, std::back_inserter(scan->hits));
            });
        } catch (const std::exception&) { // such as no memory; it must not end the process
            summary.limited = true;
        }
        const std::lock_guard lock(scan->mutex);
        scan->summary = summary;
        scan->done    = true;
    }).detach();
    SetTimer(hwnd_, kShowTimer, kShowInterval, nullptr);
}

/// Adds what the scan has found to the tree, for a few milliseconds each time. Windows hands out a timer only when
/// there is no key or click waiting. Messages from the thread would come before these and keep them waiting.
///
/// The tree goes on drawing meanwhile: after every WM_SETREDRAW it would measure the texts of all items, which takes
/// seconds with thousands of them.
void ExplorerView::ShowHits()
{
    if (!scan_) {
        return;
    }
    bool all = false; // nothing comes after hits_
    {
        const std::lock_guard lock(scan_->mutex);
        if (hits_.empty()) {
            std::ranges::move(scan_->hits, std::back_inserter(hits_));
            scan_->hits.clear();
        }
        all      = scan_->done && scan_->hits.empty();
        summary_ = scan_->summary;
    }
    if (!hits_.empty()) {
        const auto end = std::chrono::steady_clock::now() + kShowTime;
        do {
            const ExplorerScan::Hit& hit = hits_.front();
            if (!hitItem_) {
                hitItem_    = AddHit(hit);
                hitMatches_ = 0;
            } else { // one by one, as a file can have many
                AddMatch(hitItem_, hit.matches[hitMatches_++]);
            }
            if (hitMatches_ == hit.matches.size()) {
                hits_.pop_front();
                hitItem_ = nullptr;
            }
        } while (!hits_.empty() && std::chrono::steady_clock::now() < end);
        // Without this the scroll bar would end one line too early. It is cheap while there are only a few items.
        if (!measured_ && TreeView_GetCount(tree_) > TreeView_GetVisibleCount(tree_)) {
            measured_ = true;
            SendMessageW(tree_, WM_SETREDRAW, FALSE, 0);
            SendMessageW(tree_, WM_SETREDRAW, TRUE, 0);
            InvalidateRect(tree_, nullptr, TRUE);
        }
    }
    if (all && hits_.empty()) {
        KillTimer(hwnd_, kShowTimer);
        scan_.reset();
    } else { // counts from now, so that the other timers get their turn
        SetTimer(hwnd_, kShowTimer, kShowInterval, nullptr);
    }
    UpdateStatus();
}

/// Adds the item with the folders that lead to it, unless they are there already, but without its matches.
HTREEITEM ExplorerView::AddHit(const ExplorerScan::Hit& hit)
{
    const fs::path& root = roots_[hit.root];
    std::wstring key = std::to_wstring(hit.root) + L"|";
    HTREEITEM& rootItem = scanItems_[key];
    if (!rootItem) {
        std::error_code error;
        const Kind kind = fs::is_directory(root, error)    ? Kind::Folder
                          : Zip::HasArchiveExtension(root) ? Kind::Archive
                                                           : Kind::File;
        rootItem = Insert(TVI_ROOT, kind, RootName(root), root, {}, true);
        NodeOf(rootItem)->root      = true;
        NodeOf(rootItem)->populated = true;
    }
    HTREEITEM parent = rootItem;

    const bool inArchive = !hit.entry.empty();
    const Kind kind      = hit.archive  ? Kind::Archive
                           : hit.folder ? (inArchive ? Kind::ArchiveFolder : Kind::Folder)
                                        : (inArchive ? Kind::ArchiveFile : Kind::File);
    if (Checked(kFlat) && !hit.parts.empty()) {
        std::wstring folder;
        for (size_t i = 0; i + 1 < hit.parts.size(); ++i) {
            folder += (folder.empty() ? L"" : L"\\") + hit.parts[i];
        }
        const std::wstring& name = hit.parts.back();
        parent = Insert(parent, kind, folder.empty() ? name : name + L"  " + folder, hit.file, hit.entry,
                        !hit.matches.empty());
        NodeOf(parent)->detail = folder.empty() ? 0 : name.size();
    } else {
        fs::path path = root;
        std::wstring entry;
        for (size_t i = 0; i < hit.parts.size(); ++i) {
            const bool last   = i + 1 == hit.parts.size();
            const bool inside = inArchive && (hit.archivePart == ExplorerScan::Hit::kNone || i > hit.archivePart);
            key += hit.parts[i] + L"/";
            if (inside) {
                entry += hit.parts[i] + L"/";
            } else {
                path /= hit.parts[i];
            }
            HTREEITEM& item = scanItems_[key];
            if (item && !last) {
                // Its name matched before; now it leads to another item, so it opens and shows only that.
                if (Node* node = NodeOf(item); !node->populated) {
                    node->populated = true;
                    TreeView_Expand(tree_, item, TVE_EXPAND);
                }
            } else if (!item) {
                const Kind between = inside                              ? Kind::ArchiveFolder
                                     : inArchive && i == hit.archivePart ? Kind::Archive
                                                                         : Kind::Folder;
                item = Insert(parent, last ? kind : between, hit.parts[i], last ? hit.file : path,
                              last ? hit.entry : entry, !last || !hit.matches.empty());
                NodeOf(item)->populated = !last; // a folder whose name matches opens with everything in it
            }
            parent = item;
        }
    }

    ++(hit.folder ? shownFolders_ : shownFiles_);
    return parent;
}

void ExplorerView::AddMatch(HTREEITEM file, const ExplorerScan::Match& match)
{
    const HTREEITEM item = Insert(file, Kind::Match, std::to_wstring(match.line + 1) + L": " + match.preview, {}, {});
    NodeOf(item)->match = match;
    ++shownMatches_;
}

void ExplorerView::SetStatus(const std::wstring& text, bool problem)
{
    if (text != Text(kStatus) || problem != problem_) { // it would flicker during a scan
        problem_ = problem;
        SetDlgItemTextW(hwnd_, kStatus, text.c_str());
    }
}

void ExplorerView::UpdateStatus()
{
    if (!scanMode_) {
        SetStatus(stopped_ ? L"Stopped" : roots_.empty() ? L"Open a project or drop a folder here" : L"", false);
        return;
    }
    const bool searching = !Text(kSearch).empty();
    const size_t found   = searching ? shownMatches_ : shownFiles_ + shownFolders_;
    std::wstring status;
    if (found > 0 || scan_) {
        status = searching ? Plural(shownMatches_, L"line") + L" in " + Plural(shownFiles_, L"file")
                           : Plural(shownFiles_, L"file");
        if (!searching && shownFolders_ > 0) {
            status += L" and " + Plural(shownFolders_, L"folder");
        }
    } else {
        status = L"No results";
    }
    status += scan_ ? L", searching..." : stopped_ ? L", stopped" : summary_.limited ? L" (there are more)" : L"";
    SetStatus(status, found == 0 && !scan_ && !stopped_);
}

// --- Selection ---

std::vector<HTREEITEM> ExplorerView::SelectedItems() const
{
    std::vector<HTREEITEM> items;
    if (const HTREEITEM caret = TreeView_GetSelection(tree_)) {
        items.push_back(caret);
    }
    std::ranges::copy_if(extra_, std::back_inserter(items),
                         [caret = TreeView_GetSelection(tree_)](HTREEITEM item) { return item != caret; });
    return items;
}

void ExplorerView::ClearExtraSelection()
{
    const HTREEITEM caret = TreeView_GetSelection(tree_);
    for (const HTREEITEM item : extra_) {
        if (item != caret) {
            TreeView_SetItemState(tree_, item, 0, TVIS_SELECTED);
        }
    }
    extra_.clear();
}

void ExplorerView::ToggleExtra(HTREEITEM item)
{
    if (item == TreeView_GetSelection(tree_)) {
        return;
    }
    const bool selected = std::erase(extra_, item) > 0;
    if (!selected) {
        extra_.push_back(item);
    }
    TreeView_SetItemState(tree_, item, selected ? 0u : TVIS_SELECTED, TVIS_SELECTED);
}

/// From the anchor to the item, with all visible ones between them.
void ExplorerView::SelectRange(HTREEITEM to)
{
    const HTREEITEM from = anchor_ ? anchor_ : TreeView_GetSelection(tree_);
    ClearExtraSelection();
    if (!from) {
        return;
    }
    int ends = from == to ? 1 : 0;
    for (HTREEITEM item = TreeView_GetRoot(tree_); item && ends < 2; item = TreeView_GetNextVisible(tree_, item)) {
        const bool end = item == from || item == to;
        if (end) {
            ++ends;
        }
        if (end || (ends == 1 && from != to)) {
            extra_.push_back(item);
            TreeView_SetItemState(tree_, item, TVIS_SELECTED, TVIS_SELECTED);
        }
    }
}

/// With Ctrl or Shift, the caret stays where it is and this returns true.
bool ExplorerView::OnTreeClick(POINT point, WPARAM keys)
{
    TVHITTESTINFO hit{};
    hit.pt = point;
    const HTREEITEM item = TreeView_HitTest(tree_, &hit);
    if (!item || !(hit.flags & TVHT_ONITEM)) {
        return false;
    }
    if (keys & (MK_CONTROL | MK_SHIFT)) {
        SetFocus(tree_);
        if (keys & MK_CONTROL) {
            ToggleExtra(item);
            anchor_ = item;
        } else {
            SelectRange(item);
        }
        SetTimer(hwnd_, kSelectTimer, kSelectDelay, nullptr);
        return true;
    }
    // A click on the caret changes no selection, so nothing else would tell that the others are gone.
    if (!extra_.empty() && item == TreeView_GetSelection(tree_)) {
        SetTimer(hwnd_, kSelectTimer, kSelectDelay, nullptr);
    }
    ClearExtraSelection();
    anchor_ = item;
    return false;
}

std::optional<ExplorerItem> ExplorerView::ItemOf(HTREEITEM item) const
{
    const Node* node = NodeOf(item);
    if (!node || node->kind == Kind::Note) {
        return std::nullopt;
    }
    if (node->kind == Kind::Match) {
        return ItemOf(TreeView_GetParent(tree_, item));
    }
    return ExplorerItem{node->file, node->entry, node->kind == Kind::Folder || node->kind == Kind::ArchiveFolder};
}

std::vector<ExplorerItem> ExplorerView::Selection() const
{
    std::vector<ExplorerItem> selection;
    for (const HTREEITEM item : SelectedItems()) {
        std::optional<ExplorerItem> chosen = ItemOf(item);
        // Several lines of a file count once.
        if (chosen && std::ranges::none_of(selection, [&chosen](const ExplorerItem& other) {
                return other.file == chosen->file && other.entry == chosen->entry;
            })) {
            selection.push_back(std::move(*chosen));
        }
    }
    return selection;
}

std::optional<TextPosition> ExplorerView::SelectedPosition() const
{
    const Node* node = NodeOf(TreeView_GetSelection(tree_));
    if (!node || node->kind != Kind::Match) {
        return std::nullopt;
    }
    return TextPosition{node->match.line, node->match.column, node->match.length};
}

void ExplorerView::NotifySelection(bool focus)
{
    KillTimer(hwnd_, kSelectTimer);
    owner_->OnExplorerSelection(focus);
}

void ExplorerView::CopySelection() const
{
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    std::vector<fs::path> files;
    std::wstring problem;
    for (const ExplorerItem& item : Selection()) {
        if (fs::path path = item.OnDisk(kMaxCopySize, problem); !path.empty()) {
            // Without the separator that the path of a folder in an archive ends with.
            files.push_back(path.has_filename() ? std::move(path) : path.parent_path());
        }
    }
    SetCursor(previous);
    if (!problem.empty()) {
        MessageBoxW(GetAncestor(hwnd_, GA_ROOT), problem.c_str(), L"Copy", MB_OK | MB_ICONWARNING);
    } else if (!files.empty()) {
        CopyFilesToClipboard(hwnd_, files);
    }
}

/// Below the folder in this view that holds the item; its name if the item is such a folder itself.
std::wstring ExplorerView::RelativePath(const ExplorerItem& item) const
{
    const std::wstring title = item.Title();
    std::wstring relative = NameOf(title);
    for (const fs::path& root : roots_) { // the nearest one if they are nested in each other
        std::wstring above = root.wstring();
        if (!above.ends_with(L'\\')) {
            above += L'\\';
        }
        if (title.size() > above.size() && EqualNoCase(title.substr(0, above.size()), above) &&
            (relative.size() > title.size() - above.size() || relative == NameOf(title))) {
            relative = title.substr(above.size());
        }
    }
    return relative;
}

void ExplorerView::CopyPaths(PathKind kind) const
{
    std::wstring text;
    for (const ExplorerItem& item : Selection()) {
        text += (text.empty() ? L"" : L"\r\n") + (kind == PathKind::Name       ? NameOf(item.Title())
                                                 : kind == PathKind::Relative ? RelativePath(item)
                                                                              : item.Title());
    }
    CopyToClipboard(hwnd_, text);
}

void ExplorerView::ShowSelectionInFileExplorer() const
{
    const std::vector<ExplorerItem> selection = Selection();
    if (!selection.empty()) {
        ::ShowInFileExplorer(selection.front().file);
    }
}

/// Takes the selected items out of the tree that a command has deleted or moved. The others stay as
/// they are, with their open folders.
void ExplorerView::RemoveMissing()
{
    if (scanMode_) { // the scan refers to its items
        return;
    }
    std::vector<HTREEITEM> missing;
    for (const HTREEITEM item : SelectedItems()) {
        const Node* node = NodeOf(item);
        if (node && !node->root &&
            (node->kind == Kind::Folder || node->kind == Kind::File || node->kind == Kind::Archive) &&
            GetFileAttributesW(node->file.c_str()) == INVALID_FILE_ATTRIBUTES &&
            (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND)) {
            missing.push_back(item);
        }
    }
    // Those below another one go with it.
    std::erase_if(missing, [this, all = missing](HTREEITEM item) {
        while ((item = TreeView_GetParent(tree_, item)) != nullptr) {
            if (std::ranges::find(all, item) != all.end()) {
                return true;
            }
        }
        return false;
    });
    if (missing.empty()) {
        return;
    }
    ClearExtraSelection();
    anchor_ = nullptr;
    for (const HTREEITEM item : missing) {
        const HTREEITEM parent = TreeView_GetParent(tree_, item);
        if (Node* above = NodeOf(parent); above && above->last == item) {
            above->last = TreeView_GetPrevSibling(tree_, item);
        }
        TreeView_DeleteItem(tree_, item); // which selects another one if it was the caret
        if (parent && !TreeView_GetChild(tree_, parent)) { // needs no button
            TVITEMW data{};
            data.mask  = TVIF_CHILDREN;
            data.hItem = parent;
            TreeView_SetItem(tree_, &data);
        }
    }
}

void ExplorerView::AskForFolders()
{
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        return;
    }
    FILEOPENDIALOGOPTIONS options{};
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_ALLOWMULTISELECT);
    dialog->SetTitle(L"Open Folder");
    ComPtr<IShellItemArray> items;
    DWORD count = 0;
    if (dialog->Show(GetAncestor(hwnd_, GA_ROOT)) != S_OK || FAILED(dialog->GetResults(&items)) ||
        FAILED(items->GetCount(&count))) {
        return;
    }
    std::vector<fs::path> roots;
    for (DWORD i = 0; i < count; ++i) {
        ComPtr<IShellItem> item;
        wchar_t* path = nullptr;
        if (SUCCEEDED(items->GetItemAt(i, &item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            roots.emplace_back(path);
            CoTaskMemFree(path);
        }
    }
    if (!roots.empty()) {
        SetRoots(std::move(roots), true);
        SaveSettings();
    }
}

void ExplorerView::OnDropFiles(HDROP drop)
{
    std::vector<fs::path> roots;
    const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < count; ++i) {
        std::wstring path(DragQueryFileW(drop, i, nullptr, 0) + size_t{1}, L'\0');
        path.resize(DragQueryFileW(drop, i, path.data(), static_cast<UINT>(path.size())));
        roots.emplace_back(std::move(path));
    }
    DragFinish(drop);
    if (!roots.empty()) {
        SetRoots(std::move(roots), true);
        SaveSettings();
    }
}

// --- Notifications ---

void ExplorerView::OnContextMenu(POINT point)
{
    HTREEITEM item = TreeView_GetSelection(tree_);
    if (point.x == -1 && point.y == -1) { // opened with the keyboard
        RECT area{};
        if (item) {
            TreeView_GetItemRect(tree_, item, &area, TRUE);
        }
        point = {area.left, area.bottom};
        ClientToScreen(tree_, &point);
    } else {
        TVHITTESTINFO hit{};
        hit.pt = point;
        ScreenToClient(tree_, &hit.pt);
        item = TreeView_HitTest(tree_, &hit);
        const std::vector<HTREEITEM> selected = SelectedItems();
        if (item && std::ranges::find(selected, item) == selected.end()) {
            ClearExtraSelection();
            anchor_ = item;
            TreeView_SelectItem(tree_, item);
            NotifySelection(false);
        }
    }

    const Node* node = NodeOf(item);
    std::vector<fs::path> projects;
    std::vector<fs::path> onDisk;
    bool inArchive = false;
    for (const ExplorerItem& chosen : item ? Selection() : std::vector<ExplorerItem>()) {
        if (chosen.entry.empty()) {
            onDisk.push_back(chosen.file);
        } else {
            inArchive = true; // unknown to Windows
        }
        if (chosen.entry.empty() && !chosen.folder && IsProject(chosen.file)) {
            projects.push_back(chosen.file);
        }
    }
    enum : UINT {
        kOpen = 1,
        kAdd,
        kCopy,
        kCopyName,
        kCopyRelative,
        kCopyFull,
        kShow,
        kOpenFolder,
        kUseAsRoot,
        kRemoveRoot,
        kProjectFolder,
        kSaveSearch,
        kRefresh,
        kCollapse,
        kFirstShellCommand = 1000 // up to ShellMenu::kLastId
    };
    HMENU menu = CreatePopupMenu();
    const auto add = [menu](UINT id, const wchar_t* text, bool enabled = true) {
        AppendMenuW(menu, MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED), id, text);
    };
    const auto separator = [menu] { AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); };
    const bool usable = node && node->kind != Kind::Note;
    const fs::path file = node ? node->file : fs::path(); // the node may be gone after the menu
    if (!projects.empty()) {
        add(kOpen, projects.size() == 1 ? L"&Open Project" : L"&Open Projects");
        add(kAdd, L"&Add to Open Projects");
        separator();
    }
    add(kCopy, L"&Copy\tCtrl+C", usable);
    const HMENU paths = CreatePopupMenu(); // goes with the menu
    AppendMenuW(paths, MF_STRING, kCopyName, L"File &Name");
    AppendMenuW(paths, MF_STRING, kCopyRelative, L"&Relative Path");
    AppendMenuW(paths, MF_STRING, kCopyFull, L"&Full Path");
    AppendMenuW(menu, MF_POPUP | (usable ? MF_ENABLED : MF_GRAYED), reinterpret_cast<UINT_PTR>(paths), L"Copy &Path");
    add(kShow, L"Show in File &Explorer", usable);
    separator();
    add(kOpenFolder, L"Open &Folder...");
    add(kUseAsRoot, L"&Show Only This Folder", usable && !node->root && node->kind == Kind::Folder);
    add(kRemoveRoot, L"Re&move from This View", node && node->root);
    add(kProjectFolder, L"Show Folder of the Pro&ject", chosen_ && !projectFolders_.empty());
    separator();
    add(kSaveSearch, L"Save &This Search...", Search().has_value());
    add(kRefresh, L"&Refresh\tF5");
    add(kCollapse, L"Co&llapse All");
    separator();
    const bool hasShellMenu = !onDisk.empty() && !inArchive;
    ShellMenu shellMenu(hwnd_, std::move(onDisk), kFirstShellCommand);
    AppendMenuW(menu, MF_POPUP | (hasShellMenu ? MF_ENABLED : MF_GRAYED),
                reinterpret_cast<UINT_PTR>(shellMenu.Handle()), L"E&xplorer");
    const auto command = static_cast<UINT>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr));
    const bool shellCommand = shellMenu.Invoke(command, point);
    DestroyMenu(menu);
    if (shellCommand) {
        RemoveMissing();
        return;
    }
    switch (command) {
    case kOpen:
    case kAdd:
        owner_->OnOpenProjects(std::move(projects), command == kAdd);
        break;
    case kCopy:
        CopySelection();
        break;
    case kCopyName:
    case kCopyRelative:
    case kCopyFull:
        CopyPaths(static_cast<PathKind>(command - kCopyName));
        break;
    case kShow:
        ShowSelectionInFileExplorer();
        break;
    case kOpenFolder:
        AskForFolders();
        break;
    case kUseAsRoot:
        SetRoots({file}, true);
        SaveSettings();
        break;
    case kRemoveRoot: {
        std::vector<fs::path> roots = roots_;
        std::erase(roots, file);
        SetRoots(std::move(roots), true);
        SaveSettings();
        break;
    }
    case kProjectFolder:
        SetRoots(projectFolders_, false);
        SaveSettings();
        break;
    case kSaveSearch:
        owner_->OnSaveSearch();
        break;
    case kRefresh:
        Refresh();
        break;
    case kCollapse:
        CollapseAll();
        break;
    default:
        break;
    }
}

LRESULT ExplorerView::OnNotify(NMHDR& header)
{
    if (header.hwndFrom != tree_) {
        return 0;
    }
    switch (header.code) {
    case TVN_ITEMEXPANDINGW:
        if (const auto& change = reinterpret_cast<const NMTREEVIEWW&>(header); change.action & TVE_EXPAND) {
            Populate(change.itemNew.hItem);
        }
        return FALSE; // allows it
    case TVN_SELCHANGEDW:
        if (!selecting_) {
            ClearExtraSelection();
            anchor_ = reinterpret_cast<const NMTREEVIEWW&>(header).itemNew.hItem;
            SetTimer(hwnd_, kSelectTimer, kSelectDelay, nullptr);
        }
        return 0;
    case TVN_GETINFOTIPW:
        OnGetInfoTip(reinterpret_cast<NMTVGETINFOTIPW&>(header));
        return 0;
    case NM_CUSTOMDRAW:
        return OnCustomDraw(reinterpret_cast<NMTVCUSTOMDRAW&>(header));
    case NM_SETFOCUS:
        owner_->OnExplorerFocus();
        return 0;
    case NM_CLICK: { // on the item that is selected already, as another file may be shown by now
        TVHITTESTINFO hit{{GET_X_LPARAM(GetMessagePos()), GET_Y_LPARAM(GetMessagePos())}};
        ScreenToClient(tree_, &hit.pt);
        if (TreeView_HitTest(tree_, &hit) && (hit.flags & TVHT_ONITEM) && hit.hItem == TreeView_GetSelection(tree_)) {
            SetTimer(hwnd_, kSelectTimer, kSelectDelay, nullptr);
        }
        return 0;
    }
    case NM_DBLCLK:
    case NM_RETURN: {
        const std::vector<ExplorerItem> selection = Selection();
        if (selection.size() != 1 || selection.front().folder) {
            return 0;
        }
        const ExplorerItem& item = selection.front();
        if (item.entry.empty() && IsProject(item.file) && !SelectedPosition()) {
            KillTimer(hwnd_, kSelectTimer);
            owner_->OnOpenProjects({item.file}, false);
        } else {
            NotifySelection(true);
            return TRUE; // no sound, and the tree does not take the focus back
        }
        return header.code == NM_RETURN;
    }
    default:
        return 0;
    }
}

void ExplorerView::OnGetInfoTip(NMTVGETINFOTIPW& tip) const
{
    const auto& node = *reinterpret_cast<const Node*>(tip.lParam);
    if (node.kind != Kind::Match && node.kind != Kind::Note && tip.cchTextMax > 0) {
        wcsncpy_s(tip.pszText, static_cast<size_t>(tip.cchTextMax),
                  ExplorerItem{node.file, node.entry}.Title().c_str(), _TRUNCATE);
    }
}

/// Notes are gray, and so are the folders in the flat list and the line numbers of the search,
/// whose matches are marked.
LRESULT ExplorerView::OnCustomDraw(NMTVCUSTOMDRAW& draw) const
{
    const Palette& colors = Theme::Colors();
    const auto* node = reinterpret_cast<const Node*>(draw.nmcd.lItemlParam);
    switch (draw.nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT:
        if (node && node->kind == Kind::Note) {
            draw.clrText = colors.grayText;
            return CDRF_NEWFONT;
        }
        return node && (node->kind == Kind::Match || node->detail) ? CDRF_NOTIFYPOSTPAINT : CDRF_DODEFAULT;
    case CDDS_ITEMPOSTPAINT: {
        RECT area{};
        const auto item = reinterpret_cast<HTREEITEM>(draw.nmcd.dwItemSpec);
        if (!node || !TreeView_GetItemRect(tree_, item, &area, TRUE)) {
            break;
        }
        // The text is drawn anew, unless it lies on the color of the selection or of the mouse.
        const bool plain = !(TreeView_GetItemState(tree_, item, TVIS_SELECTED) & TVIS_SELECTED) &&
                           !(draw.nmcd.uItemState & CDIS_HOT);
        const COLORREF text = plain ? colors.text : CLR_NONE;
        const COLORREF gray = plain ? colors.grayText : CLR_NONE;
        if (plain) {
            FillRect(draw.nmcd.hdc, &area, Theme::Brush(colors.window));
        }
        if (node->kind == Kind::Match) {
            const std::wstring number = std::to_wstring(node->match.line + 1) + L": ";
            const std::wstring_view preview = node->match.preview;
            const std::wstring_view before  = preview.substr(0, node->match.previewStart);
            const std::wstring_view match   = preview.substr(before.size(), node->match.length);
            const std::wstring_view after   = preview.substr(before.size() + match.size());
            DrawTreeText(draw, {{number, gray}, {before, text}, {match, RGB(0, 0, 0), true}, {after, text}});
        } else {
            wchar_t buffer[2 * MAX_PATH]{};
            TVITEMW data{};
            data.mask       = TVIF_TEXT;
            data.hItem      = item;
            data.pszText    = buffer;
            data.cchTextMax = ARRAYSIZE(buffer);
            TreeView_GetItem(tree_, &data);
            const std::wstring_view all(buffer);
            const std::wstring_view name = all.substr(0, node->detail);
            DrawTreeText(draw, {{name, text}, {all.substr(name.size()), gray}});
        }
        break;
    }
    default:
        break;
    }
    return CDRF_DODEFAULT;
}
