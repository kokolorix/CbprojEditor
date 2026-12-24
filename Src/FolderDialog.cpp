#include "FolderDialog.h"

#include "DialogText.h"
#include "Theme.h"
#include "resource.h"

namespace {

struct Dialog {
    const std::wstring& title;
    const std::function<std::wstring(const std::wstring&)>& check;
    std::wstring name;
};

void Update(HWND hwnd, Dialog& dialog)
{
    dialog.name = TrimmedText(GetDlgItem(hwnd, IDC_FOLDER_NAME));
    const std::wstring problem = dialog.name.empty() ? std::wstring() : dialog.check(dialog.name);
    SetDlgItemTextW(hwnd, IDC_FOLDER_NOTE, problem.c_str());
    EnableWindow(GetDlgItem(hwnd, IDOK), !dialog.name.empty() && problem.empty());
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG: {
        dialog = reinterpret_cast<Dialog*>(lParam);
        const HWND name = GetDlgItem(hwnd, IDC_FOLDER_NAME);
        SetWindowTextW(hwnd, dialog->title.c_str());
        SetWindowTextW(name, dialog->name.c_str());
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        Update(hwnd, *dialog);
        Theme::ApplyToDialog(hwnd);
        SendMessageW(name, EM_SETSEL, 0, -1);
        SetFocus(name);
        return FALSE; // the focus is set
    }
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case WM_COMMAND:
        if (dialog && HIWORD(wParam) == EN_CHANGE) {
            Update(hwnd, *dialog);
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

std::optional<std::wstring> AskForFolder(HWND owner, const std::wstring& title, const std::wstring& name,
                                         const std::function<std::wstring(const std::wstring&)>& check)
{
    Dialog dialog{title, check, name};
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_FOLDER), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.name);
}
