#include "ToolsDialog.h"

#include <windowsx.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <string>
#include <utility>

#include "DialogText.h"
#include "ScriptDialog.h"
#include "Settings.h"
#include "Theme.h"
#include "ToolIcon.h"
#include "resource.h"

#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

namespace {

struct Dialog {
    std::vector<Tool> tools;
    const std::filesystem::path& project; ///< Empty if there is none.
    const tools::Values& values;
    int shown = -1;       ///< The tool in the fields.
    bool setting = false; ///< The fields change without the user.
    HICON icon = nullptr; ///< Of the tool in the fields.
};

constexpr UINT_PTR kIconTimer = 1;   // the icon is read when the user pauses typing, as its file can be far away
constexpr UINT kIconDelay     = 300; // ms

HWND ListOf(HWND hwnd)
{
    return GetDlgItem(hwnd, IDC_TOOLS_LIST);
}

/// With the line ends of an edit control.
std::wstring FieldText(const std::wstring& text)
{
    std::wstring result;
    for (const wchar_t c : text) {
        result += c == L'\n' ? L"\r\n" : std::wstring(1, c);
    }
    return result;
}

std::wstring ListText(const Tool& tool)
{
    return tool.ofProject ? tool.name + L"  (project)" : tool.name;
}

const wchar_t* NoteOf(Tool::Kind kind)
{
    switch (kind) {
    case Tool::Kind::PowerShell:
        return L"A script: its path, or its text with one line or more. The button $ inserts a value, such as "
               L"$(File). It is one argument, also with spaces, and works within \"...\", but not within '...'.";
    case Tool::Kind::Cmd:
        return L"A batch file: its path, or its text with one line or more. The button $ inserts a value, such as $(File). It gets quotation marks if it needs them.";
    default:
        return L"A program or a document. The button $ inserts a value, such as $(File). It gets quotation marks if it "
               L"needs them. Properties of the project work as well, such as $(FinalOutputDir).";
    }
}

void EnableControls(HWND hwnd, const Dialog& dialog)
{
    const bool any = dialog.shown >= 0;
    const int count = static_cast<int>(dialog.tools.size());
    for (int id = IDC_TOOLS_NAME; id <= IDC_TOOLS_INSERT_ICON; ++id) {
        EnableWindow(GetDlgItem(hwnd, id), any);
    }
    if (!any || dialog.tools[static_cast<size_t>(dialog.shown)].kind == Tool::Kind::Program) {
        EnableWindow(GetDlgItem(hwnd, IDC_TOOLS_SCRIPT), FALSE);
    }
    for (const auto& [id, possible] : {std::pair{IDC_TOOLS_ADD, count < static_cast<int>(Settings::kMaxTools)},
                                       {IDC_TOOLS_REMOVE, any},
                                       {IDC_TOOLS_UP, dialog.shown > 0},
                                       {IDC_TOOLS_DOWN, any && dialog.shown + 1 < count}}) {
        const HWND button = GetDlgItem(hwnd, id);
        if (!possible && GetFocus() == button) {
            SetFocus(any ? ListOf(hwnd) : GetDlgItem(hwnd, IDC_TOOLS_ADD));
        }
        EnableWindow(button, possible);
    }
}

/// Only a console can stay open after the end.
void FillWindows(HWND hwnd, const Tool& tool)
{
    const HWND combo = GetDlgItem(hwnd, IDC_TOOLS_WINDOW);
    ComboBox_ResetContent(combo);
    for (const auto& [text, window] : {std::pair{L"Normal", Tool::Window::Normal},
                                       {L"Console stays open", Tool::Window::KeepOpen},
                                       {L"Hidden", Tool::Window::Hidden}}) {
        if (window == Tool::Window::KeepOpen && tool.kind == Tool::Kind::Program) {
            continue;
        }
        const int index = ComboBox_AddString(combo, text);
        ComboBox_SetItemData(combo, index, static_cast<LPARAM>(window));
        if (window == tool.window) {
            ComboBox_SetCurSel(combo, index);
        }
    }
    if (ComboBox_GetCurSel(combo) < 0) {
        ComboBox_SetCurSel(combo, 0);
    }
}

int IconSize(HWND hwnd)
{
    return MulDiv(16, static_cast<int>(GetDpiForWindow(hwnd)), USER_DEFAULT_SCREEN_DPI);
}

/// What the menu and the toolbar will show. Without a tool there is none.
void ShowIcon(HWND hwnd, Dialog& dialog)
{
    KillTimer(hwnd, kIconTimer);
    const HICON before = dialog.icon;
    dialog.icon = dialog.shown < 0 ? nullptr
                                   : LoadToolIcon(tools::IconPlaces(dialog.tools[static_cast<size_t>(dialog.shown)], dialog.values),
                                                  IconSize(hwnd));
    InvalidateRect(GetDlgItem(hwnd, IDC_TOOLS_PICTURE), nullptr, TRUE);
    if (before) {
        DestroyIcon(before);
    }
}

/// The icon in the middle of its control.
void DrawIcon(const DRAWITEMSTRUCT& draw, HICON icon, int size)
{
    FillRect(draw.hDC, &draw.rcItem, Theme::Brush(Theme::Colors().window));
    if (icon) {
        DrawIconEx(draw.hDC, (draw.rcItem.left + draw.rcItem.right - size) / 2, (draw.rcItem.top + draw.rcItem.bottom - size) / 2,
                   icon, size, size, 0, nullptr, DI_NORMAL);
    }
}

/// What an empty field for the icon stands for.
void ShowIconHint(HWND hwnd, Tool::Kind kind)
{
    Edit_SetCueBannerText(GetDlgItem(hwnd, IDC_TOOLS_ICON), kind == Tool::Kind::PowerShell ? L"Icon of PowerShell"
                                                            : kind == Tool::Kind::Cmd      ? L"Icon of Cmd"
                                                                                           : L"Icon of the program");
}

/// Shows the tool that is selected in the list.
void ShowTool(HWND hwnd, Dialog& dialog)
{
    dialog.shown = ListBox_GetCurSel(ListOf(hwnd));
    const Tool tool = dialog.shown >= 0 ? dialog.tools[static_cast<size_t>(dialog.shown)] : Tool{};
    dialog.setting = true;
    SetDlgItemTextW(hwnd, IDC_TOOLS_NAME, tool.name.c_str());
    ComboBox_SetCurSel(GetDlgItem(hwnd, IDC_TOOLS_KIND), static_cast<int>(tool.kind));
    SetDlgItemTextW(hwnd, IDC_TOOLS_COMMAND, FieldText(tool.command).c_str());
    SetDlgItemTextW(hwnd, IDC_TOOLS_ARGUMENTS, tool.arguments.c_str());
    SetDlgItemTextW(hwnd, IDC_TOOLS_FOLDER, tool.folder.c_str());
    SetDlgItemTextW(hwnd, IDC_TOOLS_ICON, tool.icon.c_str());
    ShowIconHint(hwnd, tool.kind);
    ComboBox_SetCurSel(GetDlgItem(hwnd, IDC_TOOLS_OWNER), tool.ofProject ? 1 : 0);
    FillWindows(hwnd, tool);
    CheckDlgButton(hwnd, IDC_TOOLS_SAVE, tool.saveFirst ? BST_CHECKED : BST_UNCHECKED);
    SetDlgItemTextW(hwnd, IDC_TOOLS_NOTE, NoteOf(tool.kind));
    dialog.setting = false;
    EnableControls(hwnd, dialog);
    ShowIcon(hwnd, dialog);
}

/// Fills the list again and selects a line.
void FillList(HWND hwnd, Dialog& dialog, int selected)
{
    const HWND list = ListOf(hwnd);
    SetWindowRedraw(list, FALSE);
    ListBox_ResetContent(list);
    for (const Tool& tool : dialog.tools) {
        ListBox_AddString(list, ListText(tool).c_str());
    }
    ListBox_SetCurSel(list, std::min(selected, static_cast<int>(dialog.tools.size()) - 1));
    SetWindowRedraw(list, TRUE);
    InvalidateRect(list, nullptr, TRUE);
    ShowTool(hwnd, dialog);
}

/// Takes over what is in the fields.
void ReadFields(HWND hwnd, Dialog& dialog)
{
    if (dialog.setting || dialog.shown < 0) {
        return;
    }
    Tool& tool = dialog.tools[static_cast<size_t>(dialog.shown)];
    const std::wstring name = TrimmedText(GetDlgItem(hwnd, IDC_TOOLS_NAME));
    const bool ofProject    = ComboBox_GetCurSel(GetDlgItem(hwnd, IDC_TOOLS_OWNER)) == 1;
    const bool renamed      = name != tool.name || ofProject != tool.ofProject;
    tool.name      = name;
    tool.ofProject = ofProject;
    tool.command   = TrimmedText(GetDlgItem(hwnd, IDC_TOOLS_COMMAND));
    std::erase(tool.command, L'\r');
    tool.arguments = TrimmedText(GetDlgItem(hwnd, IDC_TOOLS_ARGUMENTS));
    tool.folder    = TrimmedText(GetDlgItem(hwnd, IDC_TOOLS_FOLDER));
    tool.icon      = TrimmedText(GetDlgItem(hwnd, IDC_TOOLS_ICON));
    tool.saveFirst = IsDlgButtonChecked(hwnd, IDC_TOOLS_SAVE) == BST_CHECKED;
    const HWND window = GetDlgItem(hwnd, IDC_TOOLS_WINDOW);
    tool.window = static_cast<Tool::Window>(ComboBox_GetItemData(window, ComboBox_GetCurSel(window)));
    const auto kind = static_cast<Tool::Kind>(ComboBox_GetCurSel(GetDlgItem(hwnd, IDC_TOOLS_KIND)));
    if (kind != tool.kind) {
        tool.kind = kind;
        FillWindows(hwnd, tool);
        tool.window = static_cast<Tool::Window>(ComboBox_GetItemData(window, ComboBox_GetCurSel(window)));
        SetDlgItemTextW(hwnd, IDC_TOOLS_NOTE, NoteOf(kind));
        ShowIconHint(hwnd, kind);
        EnableControls(hwnd, dialog);
    }
    if (renamed) {
        const HWND list = ListOf(hwnd);
        ListBox_DeleteString(list, dialog.shown);
        ListBox_InsertString(list, dialog.shown, ListText(tool).c_str());
        ListBox_SetCurSel(list, dialog.shown);
    }
    SetTimer(hwnd, kIconTimer, kIconDelay, nullptr);
}

void Move(HWND hwnd, Dialog& dialog, int step)
{
    const int from = dialog.shown;
    const int to   = from + step;
    if (from < 0 || to < 0 || to >= static_cast<int>(dialog.tools.size())) {
        return;
    }
    std::swap(dialog.tools[static_cast<size_t>(from)], dialog.tools[static_cast<size_t>(to)]);
    FillList(hwnd, dialog, to);
}

/// In place of what is selected in the field.
void InsertText(HWND hwnd, int field, const std::wstring& text)
{
    const HWND edit = GetDlgItem(hwnd, field);
    SetFocus(edit);
    Edit_ReplaceSel(edit, text.c_str());
}

void InsertPlaceholder(HWND hwnd, const Dialog& dialog, int button, int field)
{
    const std::wstring name = ChoosePlaceholder(hwnd, GetDlgItem(hwnd, button), tools::Placeholders(), dialog.values);
    if (!name.empty()) {
        InsertText(hwnd, field, name);
    }
}

/// The command in a window of its own, where it can be tried out.
void OpenScript(HWND hwnd, Dialog& dialog)
{
    if (dialog.shown < 0) {
        return;
    }
    Tool tool = dialog.tools[static_cast<size_t>(dialog.shown)];
    if (tool.kind == Tool::Kind::Program) {
        return;
    }
    tool.window = Tool::Window::Hidden; // the dialog shows what it writes
    const auto with = [&tool](const std::wstring& text) {
        Tool changed = tool;
        changed.command = text;
        return changed;
    };
    const Script script{L"Script of " + (tool.name.empty() ? std::wstring(L"a tool") : tool.name),
                        tool.kind == Tool::Kind::Cmd ? Language::Batch : Language::PowerShell,
                        tool.command,
                        tools::Placeholders(),
                        dialog.values,
                        [&](const std::wstring& text) { return tools::Resolve(with(text), dialog.values); },
                        [&](const std::wstring& text) { return tools::Prepare(with(text), dialog.values); }};
    if (const std::optional<std::wstring> text = EditScript(hwnd, script)) {
        SetDlgItemTextW(hwnd, IDC_TOOLS_COMMAND, FieldText(*text).c_str());
        ReadFields(hwnd, dialog); // a field with several lines does not tell that it was set
    }
    SetFocus(GetDlgItem(hwnd, IDC_TOOLS_COMMAND));
}

/// Asks for a file or a folder.
void Browse(HWND hwnd, int field, bool folder)
{
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        return;
    }
    if (!folder) {
        const COMDLG_FILTERSPEC filters[]{{L"Programs and scripts (*.exe;*.com;*.cmd;*.bat;*.ps1)", L"*.exe;*.com;*.cmd;*.bat;*.ps1"},
                                          {L"All files (*.*)", L"*.*"}};
        dialog->SetFileTypes(ARRAYSIZE(filters), filters);
    }
    FILEOPENDIALOGOPTIONS options{};
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : FILEOPENDIALOGOPTIONS{}));
    ComPtr<IShellItem> item;
    wchar_t* path = nullptr;
    if (dialog->Show(hwnd) == S_OK && SUCCEEDED(dialog->GetResult(&item)) &&
        SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        SetDlgItemTextW(hwnd, field, path);
        CoTaskMemFree(path);
    }
}

/// Starts with the icon that is shown now.
void BrowseIcon(HWND hwnd, const Dialog& dialog)
{
    if (dialog.shown < 0) {
        return;
    }
    const std::vector<std::wstring> places = tools::IconPlaces(dialog.tools[static_cast<size_t>(dialog.shown)], dialog.values);
    IconPlace place = places.empty() ? IconPlace() : IconPlace::FromText(places.front());
    if (ChooseIcon(hwnd, place)) {
        SetDlgItemTextW(hwnd, IDC_TOOLS_ICON, place.Text().c_str());
    }
}

/// Selects the first tool that lacks something, with the focus there. Returns whether all are complete.
bool Check(HWND hwnd, Dialog& dialog)
{
    for (size_t i = 0; i < dialog.tools.size(); ++i) {
        const Tool& tool = dialog.tools[i];
        const bool lines = tool.kind == Tool::Kind::Program && tool.command.find(L'\n') != std::wstring::npos;
        if (!tool.name.empty() && !tool.command.empty() && !lines) {
            continue;
        }
        const bool name = tool.name.empty();
        ListBox_SetCurSel(ListOf(hwnd), static_cast<int>(i));
        ShowTool(hwnd, dialog);
        SetDlgItemTextW(hwnd, IDC_TOOLS_NOTE, name    ? L"This tool needs a name."
                                              : lines ? L"The command of a program has only one line."
                                                      : L"This tool needs a command.");
        SetFocus(GetDlgItem(hwnd, name ? IDC_TOOLS_NAME : IDC_TOOLS_COMMAND));
        MessageBeep(MB_ICONWARNING);
        return false;
    }
    return true;
}

void OnInit(HWND hwnd, Dialog& dialog)
{
    for (const wchar_t* text : {L"Program", L"PowerShell", L"Cmd"}) { // by the values of Tool::Kind
        ComboBox_AddString(GetDlgItem(hwnd, IDC_TOOLS_KIND), text);
    }
    ComboBox_AddString(GetDlgItem(hwnd, IDC_TOOLS_OWNER), L"All projects");
    if (!dialog.project.empty()) {
        ComboBox_AddString(GetDlgItem(hwnd, IDC_TOOLS_OWNER), (L"Only " + dialog.project.filename().wstring()).c_str());
    }
    for (const int id : {IDC_TOOLS_COMMAND, IDC_TOOLS_ARGUMENTS, IDC_TOOLS_FOLDER, IDC_TOOLS_ICON}) {
        Edit_LimitText(GetDlgItem(hwnd, id), id == IDC_TOOLS_COMMAND ? 0 : 8000);
    }
    ListBox_SetItemHeight(ListOf(hwnd), 0, MulDiv(18, static_cast<int>(GetDpiForWindow(hwnd)), USER_DEFAULT_SCREEN_DPI));
    FillList(hwnd, dialog, 0);
    Theme::ApplyToDialog(hwnd);
    SetFocus(dialog.tools.empty() ? GetDlgItem(hwnd, IDC_TOOLS_ADD) : ListOf(hwnd));
}

void OnCommand(HWND hwnd, Dialog& dialog, int id, int code)
{
    switch (id) {
    case IDC_TOOLS_LIST:
        if (code == LBN_SELCHANGE) {
            ShowTool(hwnd, dialog);
        }
        break;
    case IDC_TOOLS_ADD:
        dialog.tools.emplace_back().name = L"New tool";
        FillList(hwnd, dialog, static_cast<int>(dialog.tools.size()) - 1);
        SetFocus(GetDlgItem(hwnd, IDC_TOOLS_NAME));
        Edit_SetSel(GetDlgItem(hwnd, IDC_TOOLS_NAME), 0, -1);
        break;
    case IDC_TOOLS_REMOVE:
        if (dialog.shown >= 0) {
            dialog.tools.erase(dialog.tools.begin() + dialog.shown);
            FillList(hwnd, dialog, dialog.shown);
        }
        break;
    case IDC_TOOLS_UP:
    case IDC_TOOLS_DOWN:
        Move(hwnd, dialog, id == IDC_TOOLS_UP ? -1 : 1);
        break;
    case IDC_TOOLS_NAME:
    case IDC_TOOLS_COMMAND:
    case IDC_TOOLS_ARGUMENTS:
    case IDC_TOOLS_FOLDER:
    case IDC_TOOLS_ICON:
        if (code == EN_CHANGE) {
            ReadFields(hwnd, dialog);
        }
        break;
    case IDC_TOOLS_KIND:
    case IDC_TOOLS_WINDOW:
    case IDC_TOOLS_OWNER:
        if (code == CBN_SELCHANGE) {
            ReadFields(hwnd, dialog);
        }
        break;
    case IDC_TOOLS_SAVE:
        ReadFields(hwnd, dialog);
        break;
    case IDC_TOOLS_SAVE_TEXT: // on its own, as a check box draws its text black in dark mode
        if (code == STN_CLICKED || code == STN_DBLCLK) { // it also tells when it is enabled
            SendDlgItemMessageW(hwnd, IDC_TOOLS_SAVE, BM_CLICK, 0, 0);
        }
        break;
    case IDC_TOOLS_SCRIPT:
        OpenScript(hwnd, dialog);
        break;
    case IDC_TOOLS_BROWSE_COMMAND:
        Browse(hwnd, IDC_TOOLS_COMMAND, false);
        break;
    case IDC_TOOLS_BROWSE_FOLDER:
        Browse(hwnd, IDC_TOOLS_FOLDER, true);
        break;
    case IDC_TOOLS_BROWSE_ICON:
        BrowseIcon(hwnd, dialog);
        break;
    case IDC_TOOLS_INSERT_COMMAND:
        InsertPlaceholder(hwnd, dialog, id, IDC_TOOLS_COMMAND);
        break;
    case IDC_TOOLS_INSERT_ARGUMENTS:
        InsertPlaceholder(hwnd, dialog, id, IDC_TOOLS_ARGUMENTS);
        break;
    case IDC_TOOLS_INSERT_FOLDER:
        InsertPlaceholder(hwnd, dialog, id, IDC_TOOLS_FOLDER);
        break;
    case IDC_TOOLS_INSERT_ICON:
        InsertPlaceholder(hwnd, dialog, id, IDC_TOOLS_ICON);
        break;
    case IDOK:
        if (Check(hwnd, dialog)) {
            EndDialog(hwnd, IDOK);
        }
        break;
    case IDCANCEL:
        EndDialog(hwnd, IDCANCEL);
        break;
    default:
        break;
    }
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG:
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        OnInit(hwnd, *reinterpret_cast<Dialog*>(lParam));
        return FALSE; // the focus is set
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return Theme::ColorText(wParam);
    case WM_DRAWITEM:
        if (wParam == IDC_TOOLS_PICTURE) {
            DrawIcon(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam), dialog ? dialog->icon : nullptr, IconSize(hwnd));
            return TRUE;
        }
        DrawListLine(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    case WM_TIMER:
        if (dialog && wParam == kIconTimer) {
            ShowIcon(hwnd, *dialog);
            return TRUE;
        }
        break;
    case WM_DESTROY:
        if (dialog && dialog->icon) {
            DestroyIcon(std::exchange(dialog->icon, nullptr));
        }
        break;
    case WM_COMMAND:
        if (dialog) {
            OnCommand(hwnd, *dialog, LOWORD(wParam), HIWORD(wParam));
            return TRUE;
        }
        break;
    default:
        break;
    }
    return FALSE;
}

} // namespace

std::optional<std::vector<Tool>> EditTools(HWND owner, const std::vector<Tool>& present,
                                           const std::filesystem::path& project, const tools::Values& values)
{
    Dialog dialog{present, project, values};
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_TOOLS), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.tools);
}
