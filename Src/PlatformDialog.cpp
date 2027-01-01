#include "PlatformDialog.h"

#include <algorithm>

#include "DialogText.h"
#include "Project.h"
#include "Theme.h"
#include "resource.h"

namespace {

struct Dialog {
    const std::vector<std::wstring>& platforms;
    PlatformChoice choice;
};

void OnInit(HWND hwnd, const Dialog& dialog)
{
    const HWND list = GetDlgItem(hwnd, IDC_PLATFORM_LIST);
    for (const std::wstring& platform : dialog.platforms) {
        SendMessageW(list, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(PlatformDisplayName(platform).c_str()));
    }
    SendMessageW(list, CB_SETCURSEL, 0, 0);
    CheckDlgButton(hwnd, IDC_PLATFORM_ACTIVE, dialog.choice.activate ? BST_CHECKED : BST_UNCHECKED);
    Theme::ApplyToDialog(hwnd);
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG:
        dialog = reinterpret_cast<Dialog*>(lParam);
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        OnInit(hwnd, *dialog);
        return TRUE;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return Theme::ColorText(wParam);
    case WM_DRAWITEM:
        DrawListLine(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK && dialog) {
            const LRESULT index = SendDlgItemMessageW(hwnd, IDC_PLATFORM_LIST, CB_GETCURSEL, 0, 0);
            dialog->choice = {dialog->platforms[static_cast<size_t>(std::max<LRESULT>(index, 0))],
                              IsDlgButtonChecked(hwnd, IDC_PLATFORM_ACTIVE) == BST_CHECKED};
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

std::optional<PlatformChoice> AskForPlatform(HWND owner, const std::vector<std::wstring>& platforms)
{
    Dialog dialog{platforms, {}};
    if (platforms.empty() || DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_PLATFORM), owner, DialogProc,
                                             reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.choice);
}
