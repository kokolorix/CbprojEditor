#include "StringsDialog.h"

#include <format>
#include <utility>

#include "Theme.h"
#include "resource.h"

namespace {

struct Dialog {
    const std::wstring& title;
    std::vector<std::wstring> lines;
    bool readOnly;
};

std::wstring Join(const std::vector<std::wstring>& lines)
{
    std::wstring text;
    for (const std::wstring& line : lines) {
        text += line + L"\r\n";
    }
    return text;
}

/// A line end behind the last line begins no new one.
std::vector<std::wstring> Split(const std::wstring& text)
{
    std::vector<std::wstring> lines;
    std::wstring line;
    for (const wchar_t c : text) {
        if (c == L'\n') {
            lines.push_back(std::exchange(line, {}));
        } else if (c != L'\r') {
            line += c;
        }
    }
    if (!line.empty()) {
        lines.push_back(std::move(line));
    }
    return lines;
}

std::vector<std::wstring> LinesIn(HWND hwnd)
{
    const HWND edit = GetDlgItem(hwnd, IDC_STRINGS_TEXT);
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(edit)), L'\0');
    GetWindowTextW(edit, text.data(), static_cast<int>(text.size()) + 1);
    return Split(text);
}

void ShowCount(HWND hwnd)
{
    const size_t count = LinesIn(hwnd).size();
    SetDlgItemTextW(hwnd, IDC_STRINGS_NOTE, std::format(L"{} line{}", count, count == 1 ? L"" : L"s").c_str());
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG: {
        dialog = reinterpret_cast<Dialog*>(lParam);
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        SetWindowTextW(hwnd, dialog->title.c_str());
        const HWND edit = GetDlgItem(hwnd, IDC_STRINGS_TEXT);
        SendMessageW(edit, EM_SETLIMITTEXT, 0, 0);
        SendMessageW(edit, EM_SETREADONLY, dialog->readOnly, 0);
        SetWindowTextW(edit, Join(dialog->lines).c_str());
        EnableWindow(GetDlgItem(hwnd, IDOK), !dialog->readOnly);
        ShowCount(hwnd);
        Theme::ApplyToDialog(hwnd);
        SetFocus(edit);
        return FALSE; // the focus is set
    }
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case WM_COMMAND:
        if (LOWORD(wParam) == IDC_STRINGS_TEXT && HIWORD(wParam) == EN_CHANGE) {
            ShowCount(hwnd);
            return TRUE;
        }
        if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL) {
            if (LOWORD(wParam) == IDOK) {
                dialog->lines = LinesIn(hwnd);
            }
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

std::optional<std::vector<std::wstring>> EditStrings(HWND owner, const std::wstring& title,
                                                     const std::vector<std::wstring>& lines, bool readOnly)
{
    Dialog dialog{title, lines, readOnly};
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_STRINGS), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.lines);
}
