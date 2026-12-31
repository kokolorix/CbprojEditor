#include "WorkingFolderDialog.h"

#include <shobjidl.h>
#include <wrl/client.h>

#include <system_error>

#include "DialogText.h"
#include "ProjectEdit.h"
#include "Subversion.h"
#include "Theme.h"
#include "resource.h"

using Microsoft::WRL::ComPtr;

namespace {

struct Dialog {
    const std::filesystem::path& base;
    std::filesystem::path folder;
    bool automatic;
};

void Update(HWND hwnd, Dialog& dialog)
{
    const bool automatic = IsDlgButtonChecked(hwnd, IDC_WORKING_AUTOMATIC) == BST_CHECKED;
    dialog.folder = automatic ? std::wstring() : TrimmedText(GetDlgItem(hwnd, IDC_WORKING_FOLDER));
    const std::filesystem::path full = dialog.base / dialog.folder;
    std::error_code error;
    const wchar_t* note = L"";
    bool valid = automatic;
    if (!automatic && !dialog.folder.empty()) {
        valid = std::filesystem::is_directory(full, error);
        note  = !valid                      ? L"This folder does not exist."
                : !svn::InWorkingCopy(full) ? L"This folder is in no working copy of Subversion."
                                            : L"";
    }
    SetDlgItemTextW(hwnd, IDC_WORKING_NOTE, note);
    EnableWindow(GetDlgItem(hwnd, IDC_WORKING_FOLDER), !automatic);
    EnableWindow(GetDlgItem(hwnd, IDC_WORKING_BROWSE), !automatic);
    EnableWindow(GetDlgItem(hwnd, IDOK), valid);
}

void Browse(HWND hwnd, const Dialog& dialog)
{
    ComPtr<IFileOpenDialog> open;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&open)))) {
        return;
    }
    FILEOPENDIALOGOPTIONS options{};
    open->GetOptions(&options);
    open->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    open->SetTitle(L"Working Copy Root");
    ComPtr<IShellItem> start;
    if (SUCCEEDED(SHCreateItemFromParsingName((dialog.base / dialog.folder).lexically_normal().c_str(), nullptr,
                                              IID_PPV_ARGS(&start)))) {
        open->SetFolder(start.Get());
    }
    ComPtr<IShellItem> item;
    wchar_t* path = nullptr;
    if (open->Show(hwnd) == S_OK && SUCCEEDED(open->GetResult(&item)) &&
        SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        const std::wstring relative = ProjectEdit::RelativePath(path, dialog.base);
        SetDlgItemTextW(hwnd, IDC_WORKING_FOLDER, relative.empty() ? L"." : relative.c_str());
        CoTaskMemFree(path);
    }
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG:
        dialog = reinterpret_cast<Dialog*>(lParam);
        SetDlgItemTextW(hwnd, IDC_WORKING_FOLDER, dialog->folder.c_str());
        CheckDlgButton(hwnd, IDC_WORKING_AUTOMATIC, dialog->automatic ? BST_CHECKED : BST_UNCHECKED);
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        Update(hwnd, *dialog);
        Theme::ApplyToDialog(hwnd);
        return TRUE;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case WM_COMMAND:
        if (!dialog) {
            break;
        }
        if (HIWORD(wParam) == EN_CHANGE) {
            Update(hwnd, *dialog);
            return TRUE;
        }
        switch (LOWORD(wParam)) {
        case IDC_WORKING_AUTOMATIC:
            Update(hwnd, *dialog);
            return TRUE;
        case IDC_WORKING_BROWSE:
            Browse(hwnd, *dialog);
            return TRUE;
        case IDOK:
        case IDCANCEL:
            EndDialog(hwnd, LOWORD(wParam));
            return TRUE;
        default:
            break;
        }
        break;
    default:
        break;
    }
    return FALSE;
}

} // namespace

std::optional<std::filesystem::path> AskForWorkingFolder(HWND owner, const std::filesystem::path& base,
                                                         const std::filesystem::path& folder, bool automatic)
{
    Dialog dialog{base, folder, automatic};
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_WORKING_FOLDER), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.folder);
}
