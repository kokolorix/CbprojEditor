#include "OptionSetDialog.h"

#include <shobjidl.h>
#include <wrl/client.h>

#include <system_error>

#include "DialogText.h"
#include "ProjectEdit.h"
#include "Theme.h"
#include "resource.h"

using Microsoft::WRL::ComPtr;

namespace {

struct Dialog {
    const std::wstring& where;
    const std::filesystem::path& folder;
    OptionSetChoice choice;
};

/// Shows a dialog for an .optset file. Returns an empty path if it was canceled.
std::filesystem::path AskForPath(HWND owner, IFileDialog& dialog, const std::wstring& title, const std::filesystem::path& folder)
{
    const COMDLG_FILTERSPEC filter{L"Option sets (*.optset)", L"*.optset"};
    dialog.SetFileTypes(1, &filter);
    dialog.SetDefaultExtension(L"optset");
    dialog.SetTitle(title.c_str());
    ComPtr<IShellItem> start;
    if (SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&start)))) {
        dialog.SetFolder(start.Get());
    }
    ComPtr<IShellItem> item;
    wchar_t* path = nullptr;
    if (dialog.Show(owner) != S_OK || FAILED(dialog.GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        return {};
    }
    std::filesystem::path result = path;
    CoTaskMemFree(path);
    return result;
}

void Update(HWND hwnd, Dialog& dialog)
{
    const std::wstring text = TrimmedText(GetDlgItem(hwnd, IDC_OPTION_SET_FILE));
    dialog.choice.file = (dialog.folder / text).lexically_normal();
    std::error_code error;
    const bool valid = !text.empty() && std::filesystem::is_regular_file(dialog.choice.file, error);
    SetDlgItemTextW(hwnd, IDC_OPTION_SET_NOTE, text.empty() || valid ? L"" : L"This file does not exist.");
    EnableWindow(GetDlgItem(hwnd, IDOK), valid);
}

void Browse(HWND hwnd, const Dialog& dialog)
{
    ComPtr<IFileOpenDialog> open;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&open)))) {
        return;
    }
    if (const std::filesystem::path path = AskForPath(hwnd, *open.Get(), L"Apply Option Set", dialog.folder); !path.empty()) {
        SetDlgItemTextW(hwnd, IDC_OPTION_SET_FILE, ProjectEdit::RelativePath(path, dialog.folder).c_str());
    }
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG:
        dialog = reinterpret_cast<Dialog*>(lParam);
        SetWindowTextW(hwnd, (L"Apply Option Set - " + dialog->where).c_str());
        CheckRadioButton(hwnd, IDC_OPTION_SET_REFERENCE, IDC_OPTION_SET_KEEP, IDC_OPTION_SET_REFERENCE);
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
        case IDC_OPTION_SET_BROWSE:
            Browse(hwnd, *dialog);
            return TRUE;
        case IDOK:
            dialog->choice.mode = IsDlgButtonChecked(hwnd, IDC_OPTION_SET_REPLACE) == BST_CHECKED ? OptionSetMode::Replace
                                  : IsDlgButtonChecked(hwnd, IDC_OPTION_SET_KEEP) == BST_CHECKED  ? OptionSetMode::Keep
                                                                                                  : OptionSetMode::Reference;
            EndDialog(hwnd, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(hwnd, IDCANCEL);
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

std::optional<OptionSetChoice> AskForOptionSet(HWND owner, const std::wstring& where, const std::filesystem::path& folder)
{
    Dialog dialog{where, folder, {}};
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_OPTION_SET), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.choice);
}

std::optional<std::filesystem::path> AskForNewOptionSet(HWND owner, const std::wstring& where, const std::filesystem::path& folder,
                                                        const std::wstring& name)
{
    ComPtr<IFileSaveDialog> save;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&save)))) {
        return std::nullopt;
    }
    FILEOPENDIALOGOPTIONS options{};
    save->GetOptions(&options);
    save->SetOptions((options & ~FOS_OVERWRITEPROMPT) | FOS_FORCEFILESYSTEM); // no file is overwritten
    save->SetFileName(name.c_str());
    std::filesystem::path path = AskForPath(owner, *save.Get(), L"New Option Set for " + where, folder);
    return path.empty() ? std::nullopt : std::optional(std::move(path));
}
