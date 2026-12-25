#include "ToolsDialog.h"

#include <windowsx.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <string>
#include <utility>

#include "DialogText.h"
#include "Settings.h"
#include "Theme.h"
#include "resource.h"

#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

namespace {

constexpr size_t kMaxExample = 60; // characters of a value in the menu with the placeholders

struct Dialog {
    std::vector<Tool> tools;
    const tools::Values& values;
    int shown = -1;       ///< The tool in the fields.
    bool setting = false; ///< The fields change without the user.
};

HWND ListOf(HWND hwnd)
{
    return GetDlgItem(hwnd, IDC_TOOLS_LIST);
}

const wchar_t* NoteOf(Tool::Kind kind)
{
    switch (kind) {
    case Tool::Kind::PowerShell:
        return L"A script with its path, or commands for Windows PowerShell. The button $ inserts a value, such as "
               L"$(File). It is one argument, also with spaces, and works within \"...\", but not within '...'.";
    case Tool::Kind::Cmd:
        return L"A batch file with its path, or commands for cmd.exe, such as with | and >. The button $ inserts a "
               L"value, such as $(File). It gets quotation marks if it needs them.";
    default:
        return L"A program or a document. The button $ inserts a value, such as $(File). It gets quotation marks if it "
               L"needs them. Properties of the project work as well, such as $(FinalOutputDir).";
    }
}

void EnableControls(HWND hwnd, const Dialog& dialog)
{
    const bool any = dialog.shown >= 0;
    const int count = static_cast<int>(dialog.tools.size());
    for (int id = IDC_TOOLS_NAME; id <= IDC_TOOLS_INSERT_FOLDER; ++id) {
        EnableWindow(GetDlgItem(hwnd, id), any);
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

/// Shows the tool that is selected in the list.
void ShowTool(HWND hwnd, Dialog& dialog)
{
    dialog.shown = ListBox_GetCurSel(ListOf(hwnd));
    const Tool tool = dialog.shown >= 0 ? dialog.tools[static_cast<size_t>(dialog.shown)] : Tool{};
    dialog.setting = true;
    SetDlgItemTextW(hwnd, IDC_TOOLS_NAME, tool.name.c_str());
    ComboBox_SetCurSel(GetDlgItem(hwnd, IDC_TOOLS_KIND), static_cast<int>(tool.kind));
    SetDlgItemTextW(hwnd, IDC_TOOLS_COMMAND, tool.command.c_str());
    SetDlgItemTextW(hwnd, IDC_TOOLS_ARGUMENTS, tool.arguments.c_str());
    SetDlgItemTextW(hwnd, IDC_TOOLS_FOLDER, tool.folder.c_str());
    FillWindows(hwnd, tool);
    CheckDlgButton(hwnd, IDC_TOOLS_SAVE, tool.saveFirst ? BST_CHECKED : BST_UNCHECKED);
    SetDlgItemTextW(hwnd, IDC_TOOLS_NOTE, NoteOf(tool.kind));
    dialog.setting = false;
    EnableControls(hwnd, dialog);
}

/// Fills the list again and selects a line.
void FillList(HWND hwnd, Dialog& dialog, int selected)
{
    const HWND list = ListOf(hwnd);
    SetWindowRedraw(list, FALSE);
    ListBox_ResetContent(list);
    for (const Tool& tool : dialog.tools) {
        ListBox_AddString(list, tool.name.c_str());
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
    const bool renamed      = name != tool.name;
    tool.name      = name;
    tool.command   = TrimmedText(GetDlgItem(hwnd, IDC_TOOLS_COMMAND));
    tool.arguments = TrimmedText(GetDlgItem(hwnd, IDC_TOOLS_ARGUMENTS));
    tool.folder    = TrimmedText(GetDlgItem(hwnd, IDC_TOOLS_FOLDER));
    tool.saveFirst = IsDlgButtonChecked(hwnd, IDC_TOOLS_SAVE) == BST_CHECKED;
    const HWND window = GetDlgItem(hwnd, IDC_TOOLS_WINDOW);
    tool.window = static_cast<Tool::Window>(ComboBox_GetItemData(window, ComboBox_GetCurSel(window)));
    const auto kind = static_cast<Tool::Kind>(ComboBox_GetCurSel(GetDlgItem(hwnd, IDC_TOOLS_KIND)));
    if (kind != tool.kind) {
        tool.kind = kind;
        FillWindows(hwnd, tool);
        tool.window = static_cast<Tool::Window>(ComboBox_GetItemData(window, ComboBox_GetCurSel(window)));
        SetDlgItemTextW(hwnd, IDC_TOOLS_NOTE, NoteOf(kind));
    }
    if (renamed) {
        const HWND list = ListOf(hwnd);
        ListBox_DeleteString(list, dialog.shown);
        ListBox_InsertString(list, dialog.shown, tool.name.c_str());
        ListBox_SetCurSel(list, dialog.shown);
    }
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

/// The placeholders with their present values, below the button.
void ShowPlaceholders(HWND hwnd, const Dialog& dialog, int button, int field)
{
    HMENU menu = CreatePopupMenu();
    const std::vector<tools::Placeholder>& placeholders = tools::Placeholders();
    for (size_t i = 0; i < placeholders.size(); ++i) {
        const tools::Placeholder& placeholder = placeholders[i];
        if (!placeholder.name) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            continue;
        }
        std::wstring value = dialog.values(placeholder.name).value_or(L"");
        value.resize(std::min(value.size(), value.find_first_of(L"\r\n\t")));
        if (value.size() > kMaxExample) { // the end says more, such as the name of a file
            value = L"\u2026" + value.substr(value.size() - kMaxExample);
        }
        std::wstring text = std::wstring(L"$(") + placeholder.name + L")  " + placeholder.description;
        if (!value.empty()) {
            text += L'\t' + value;
        }
        for (size_t at = text.find(L'&'); at != std::wstring::npos; at = text.find(L'&', at + 2)) {
            text.insert(at, 1, L'&'); // a single one would underline the next character
        }
        AppendMenuW(menu, MF_STRING, i + 1, text.c_str());
    }
    RECT rect{};
    GetWindowRect(GetDlgItem(hwnd, button), &rect);
    TPMPARAMS around{sizeof(around), rect};
    const int chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_VERTICAL, rect.right, rect.bottom,
                                        hwnd, &around);
    DestroyMenu(menu);
    if (chosen > 0) {
        InsertText(hwnd, field, std::wstring(L"$(") + placeholders[static_cast<size_t>(chosen) - 1].name + L")");
    }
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

/// Selects the first tool that lacks something, with the focus there. Returns whether all are complete.
bool Check(HWND hwnd, Dialog& dialog)
{
    for (size_t i = 0; i < dialog.tools.size(); ++i) {
        const Tool& tool = dialog.tools[i];
        if (!tool.name.empty() && !tool.command.empty()) {
            continue;
        }
        const bool name = tool.name.empty();
        ListBox_SetCurSel(ListOf(hwnd), static_cast<int>(i));
        ShowTool(hwnd, dialog);
        SetDlgItemTextW(hwnd, IDC_TOOLS_NOTE, name ? L"This tool needs a name." : L"This tool needs a command.");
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
    for (const int id : {IDC_TOOLS_COMMAND, IDC_TOOLS_ARGUMENTS, IDC_TOOLS_FOLDER}) {
        Edit_LimitText(GetDlgItem(hwnd, id), 8000);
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
        if (code == EN_CHANGE) {
            ReadFields(hwnd, dialog);
        }
        break;
    case IDC_TOOLS_KIND:
    case IDC_TOOLS_WINDOW:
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
    case IDC_TOOLS_BROWSE_COMMAND:
        Browse(hwnd, IDC_TOOLS_COMMAND, false);
        break;
    case IDC_TOOLS_BROWSE_FOLDER:
        Browse(hwnd, IDC_TOOLS_FOLDER, true);
        break;
    case IDC_TOOLS_INSERT_COMMAND:
        ShowPlaceholders(hwnd, dialog, id, IDC_TOOLS_COMMAND);
        break;
    case IDC_TOOLS_INSERT_ARGUMENTS:
        ShowPlaceholders(hwnd, dialog, id, IDC_TOOLS_ARGUMENTS);
        break;
    case IDC_TOOLS_INSERT_FOLDER:
        ShowPlaceholders(hwnd, dialog, id, IDC_TOOLS_FOLDER);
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
        DrawListLine(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        return TRUE;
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

std::optional<std::vector<Tool>> EditTools(HWND owner, const std::vector<Tool>& present, const tools::Values& values)
{
    Dialog dialog{present, values};
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_TOOLS), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.tools);
}
