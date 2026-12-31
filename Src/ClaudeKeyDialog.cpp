#include "ClaudeKeyDialog.h"

#include <shellapi.h>

#include <string>
#include <utility>

#include "ClaudeClient.h"
#include "ClaudeKey.h"
#include "DialogText.h"
#include "Theme.h"
#include "resource.h"

namespace {

constexpr UINT kChecked      = WM_APP + 1;
constexpr wchar_t kKeyPage[] = L"https://platform.claude.com/settings/keys";
constexpr size_t kMaxKey     = 1000; // characters; the Credential Manager takes 1280

struct Dialog {
    claude::Client client;
    bool present = false; ///< There is a key already, which an empty field keeps.
};

void SetNote(HWND hwnd, const std::wstring& text)
{
    SetDlgItemTextW(hwnd, IDC_CLAUDE_KEY_NOTE, text.c_str());
}

/// Such as with a line end or a space from the clipboard in it, which would break the header of the request.
bool IsKey(const std::wstring& key)
{
    return key.size() <= kMaxKey && key.find_first_not_of(L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_") ==
                                        std::wstring::npos;
}

void Update(HWND hwnd, Dialog& dialog)
{
    dialog.client.Cancel();
    const std::wstring key = TrimmedText(GetDlgItem(hwnd, IDC_CLAUDE_KEY));
    const bool valid = IsKey(key);
    SetNote(hwnd, !valid           ? L"This is no API key: it has only letters, digits, \"-\" and \"_\"."
                  : key.empty() && dialog.present ? L"There is a key already. A new one replaces it."
                                                  : L"");
    EnableWindow(GetDlgItem(hwnd, IDOK), valid && !key.empty());
    EnableWindow(GetDlgItem(hwnd, IDC_CLAUDE_KEY_TEST), valid && (!key.empty() || dialog.present));
    EnableWindow(GetDlgItem(hwnd, IDC_CLAUDE_KEY_REMOVE), dialog.present);
}

/// Stores the key, or removes it if it is empty, and closes the dialog.
void Save(HWND hwnd, const std::wstring& key)
{
    if (const std::wstring error = claude::SaveKey(key); !error.empty()) {
        SetNote(hwnd, error);
        return;
    }
    EndDialog(hwnd, IDOK);
}

void OnCommand(HWND hwnd, Dialog& dialog, WPARAM wParam)
{
    switch (LOWORD(wParam)) {
    case IDC_CLAUDE_KEY:
        if (HIWORD(wParam) == EN_CHANGE) {
            Update(hwnd, dialog);
        }
        break;
    case IDC_CLAUDE_KEY_PAGE:
        ShellExecuteW(hwnd, L"open", kKeyPage, nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case IDC_CLAUDE_KEY_TEST: {
        std::wstring key = TrimmedText(GetDlgItem(hwnd, IDC_CLAUDE_KEY));
        SetNote(hwnd, L"Asking the API...");
        dialog.client.Check(key.empty() ? claude::LoadKey() : std::move(key), hwnd, kChecked);
        break;
    }
    case IDC_CLAUDE_KEY_REMOVE:
        Save(hwnd, {});
        break;
    case IDOK:
        Save(hwnd, TrimmedText(GetDlgItem(hwnd, IDC_CLAUDE_KEY)));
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
        dialog = reinterpret_cast<Dialog*>(lParam);
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        SendDlgItemMessageW(hwnd, IDC_CLAUDE_KEY, EM_SETLIMITTEXT, kMaxKey + 100, 0); // more than that is told
        Update(hwnd, *dialog);
        Theme::ApplyToDialog(hwnd);
        return TRUE;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case kChecked:
        if (claude::Answer answer; dialog && dialog->client.Take(wParam, answer)) {
            SetNote(hwnd, answer.error.empty() ? L"The key works." : answer.error);
        }
        return TRUE;
    case WM_COMMAND:
        if (dialog) {
            OnCommand(hwnd, *dialog, wParam);
        }
        return TRUE;
    default:
        return FALSE;
    }
}

} // namespace

bool AskForClaudeKey(HWND owner)
{
    Dialog dialog;
    dialog.present = claude::HasKey();
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_CLAUDE_KEY), owner, DialogProc,
                    reinterpret_cast<LPARAM>(&dialog));
    return claude::HasKey();
}
