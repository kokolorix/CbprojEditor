#include "NewProjectDialog.h"

#include <commctrl.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <string>

#include "DialogText.h"
#include "Icons.h"
#include "NewFileDialog.h"
#include "Project.h"
#include "Theme.h"
#include "resource.h"

using Microsoft::WRL::ComPtr;

namespace fs = std::filesystem;

namespace {

struct Entry {
    newproject::Kind kind;
    Icon icon;
    const wchar_t* name;
    const wchar_t* description;
};

/// In the order of C++Builder.
constexpr std::array kEntries{
    Entry{newproject::Kind::Vcl, Icon::Form, L"Windows VCL Application", L"A program with windows, using the VCL"},
    Entry{newproject::Kind::Package, Icon::Project, L"Package", L"A library with units and components that is loaded by programs or C++Builder"},
    Entry{newproject::Kind::Library, Icon::Project, L"Dynamic Library", L"A DLL"},
    Entry{newproject::Kind::Console, Icon::Cpp, L"Console Application", L"A program for the command line"},
    Entry{newproject::Kind::WinApi, Icon::Project, L"WinAPI Application", L"A program with WinMain, without the VCL"},
    Entry{newproject::Kind::StaticLibrary, Icon::File, L"Static Library", L"A library that is linked into programs"},
};

struct Dialog {
    fs::path folder;
    NewProject project;
    HIMAGELIST icons = nullptr;
};

int Scaled(HWND hwnd, int value)
{
    return MulDiv(value, static_cast<int>(GetDpiForWindow(hwnd)), USER_DEFAULT_SCREEN_DPI);
}

/// Why the project cannot be made; empty if it can.
std::wstring Problem(const NewProject& project, const std::wstring& name, const fs::path& folder)
{
    if (name.empty()) {
        return L"The project needs a name.";
    }
    if (!IsFileName(name) || name.find_first_of(L"$@%;'()") != std::wstring::npos) { // these mean something to MSBuild
        return L"This is no valid name for a project.";
    }
    if (std::ranges::any_of(name, [](wchar_t c) { return c > L'~'; })) { // ld.lld does not find the object files
        return L"C++Builder cannot build a project for Win64x if its name has letters outside ASCII.";
    }
    if (project.kind == newproject::Kind::Package && name.find(L' ') != std::wstring::npos) { // ilink32 takes them for two files
        return L"C++Builder cannot build a package for Win32 if its name has a space.";
    }
    if (!folder.is_absolute()) {
        return L"The location has to be a full path.";
    }
    for (const unit::File& file : newproject::Create(project.kind, project.path, {})) {
        std::error_code error;
        if (fs::exists(file.path, error)) {
            return file.path.wstring() + L" already exists.";
        }
    }
    if ((project.kind == newproject::Kind::Vcl || project.kind == newproject::Kind::StaticLibrary) &&
        EqualNoCase(name, L"Unit1")) {
        return L"Unit1 is the name of the first unit.";
    }
    return {};
}

void Update(HWND hwnd, Dialog& dialog)
{
    std::wstring name = TrimmedText(GetDlgItem(hwnd, IDC_NEWPROJECT_NAME));
    if (const fs::path path(name); EqualNoCase(path.extension().native(), L".cbproj")) {
        name = path.stem().wstring();
    }
    const fs::path folder = fs::path(TrimmedText(GetDlgItem(hwnd, IDC_NEWPROJECT_FOLDER))).lexically_normal();
    dialog.project.path = folder / name / (name + L".cbproj");
    const std::wstring problem = Problem(dialog.project, name, folder);
    SetDlgItemTextW(hwnd, IDC_NEW_NOTE,
                    (problem.empty() ? L"Creates " + dialog.project.path.wstring() + L" and its sources at once." : problem)
                        .c_str());
    EnableWindow(GetDlgItem(hwnd, IDOK), problem.empty());
}

void OnInit(HWND hwnd, Dialog& dialog)
{
    std::wstring name;
    std::error_code error;
    for (int i = 1; name.empty() || fs::exists(dialog.folder / name, error); ++i) {
        name = L"Project" + std::to_wstring(i);
    }
    SetDlgItemTextW(hwnd, IDC_NEWPROJECT_NAME, name.c_str());
    SetDlgItemTextW(hwnd, IDC_NEWPROJECT_FOLDER, dialog.folder.c_str());
    Theme::ApplyToDialog(hwnd);
    dialog.icons = CreateIcons(Scaled(hwnd, 24), Theme::IsDark());
    const HWND list = GetDlgItem(hwnd, IDC_NEW_LIST);
    SendMessageW(list, LB_SETITEMHEIGHT, 0, Scaled(hwnd, 40));
    for (const Entry& entry : kEntries) {
        SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(entry.name)); // for screen readers
    }
    SendMessageW(list, LB_SETCURSEL, 0, 0);
    SetFocus(list);
    Update(hwnd, dialog);
}

void Browse(HWND hwnd)
{
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        return;
    }
    FILEOPENDIALOGOPTIONS options{};
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dialog->SetTitle(L"Location");
    ComPtr<IShellItem> start;
    if (SUCCEEDED(SHCreateItemFromParsingName(TrimmedText(GetDlgItem(hwnd, IDC_NEWPROJECT_FOLDER)).c_str(), nullptr,
                                              IID_PPV_ARGS(&start)))) {
        dialog->SetFolder(start.Get());
    }
    ComPtr<IShellItem> item;
    wchar_t* path = nullptr;
    if (dialog->Show(hwnd) == S_OK && SUCCEEDED(dialog->GetResult(&item)) &&
        SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        SetDlgItemTextW(hwnd, IDC_NEWPROJECT_FOLDER, path);
        CoTaskMemFree(path);
    }
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG:
        dialog = reinterpret_cast<Dialog*>(lParam);
        OnInit(hwnd, *dialog);
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        return FALSE; // the focus is set
    case WM_DESTROY:
        if (dialog && dialog->icons) {
            ImageList_Destroy(dialog->icons);
        }
        break;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return Theme::ColorText(wParam);
    case WM_DRAWITEM:
        if (dialog && wParam == IDC_NEW_LIST) {
            const auto& draw = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
            if (draw.itemID < kEntries.size()) {
                const Entry& entry = kEntries[draw.itemID];
                DrawNewItem(draw, dialog->icons, entry.icon, entry.name, entry.description);
            }
            return TRUE;
        }
        break;
    case WM_COMMAND:
        if (!dialog) {
            break;
        }
        if (LOWORD(wParam) == IDC_NEW_LIST && HIWORD(wParam) == LBN_SELCHANGE) {
            const LRESULT index = SendMessageW(reinterpret_cast<HWND>(lParam), LB_GETCURSEL, 0, 0);
            if (index != LB_ERR) {
                dialog->project.kind = kEntries[static_cast<size_t>(index)].kind;
                Update(hwnd, *dialog);
            }
            return TRUE;
        }
        if (LOWORD(wParam) == IDC_NEW_LIST && HIWORD(wParam) == LBN_DBLCLK) {
            if (IsWindowEnabled(GetDlgItem(hwnd, IDOK))) {
                EndDialog(hwnd, IDOK);
            }
            return TRUE;
        }
        if (HIWORD(wParam) == EN_CHANGE) {
            Update(hwnd, *dialog);
            return TRUE;
        }
        if (LOWORD(wParam) == IDC_NEWPROJECT_BROWSE) {
            Browse(hwnd);
            return TRUE;
        }
        if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL) {
            EndDialog(hwnd, LOWORD(wParam));
            return TRUE;
        }
        break;
    default:
        break;
    }
    return FALSE;
}

} // namespace

std::optional<NewProject> AskForNewProject(HWND owner, const fs::path& folder)
{
    Dialog dialog{folder, {}, nullptr};
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_NEW_PROJECT), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.project);
}
