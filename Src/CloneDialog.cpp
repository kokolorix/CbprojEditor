#include "CloneDialog.h"

#include <algorithm>

#include "Project.h"
#include "TextFile.h"
#include "Theme.h"
#include "resource.h"

namespace {

struct Dialog {
    const unit::Unit& unit;
    const std::function<std::wstring(const unit::Names&)>& check;
    unit::Names names;
    bool typed   = false; ///< The class is the user's.
    bool setting = false; ///< The class is being set here.
};

std::wstring TextOf(HWND control)
{
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(control)), L'\0');
    GetWindowTextW(control, text.data(), static_cast<int>(text.size()) + 1);
    const size_t first = text.find_first_not_of(L' ');
    return first == std::wstring::npos ? std::wstring() : text.substr(first, text.find_last_not_of(L' ') - first + 1);
}

bool IsIdentifier(const std::wstring& text)
{
    const auto letter = [](wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'_'; };
    return !text.empty() && letter(text.front()) && std::ranges::all_of(text, [&letter](wchar_t c) {
        return letter(c) || (c >= L'0' && c <= L'9');
    });
}

/// Why the names cannot be used; empty if they can.
std::wstring Problem(const Dialog& dialog, const std::wstring& className)
{
    const unit::Unit& unit = dialog.unit;
    const std::wstring& name = dialog.names.unit;
    if (name.empty() || EqualNoCase(name, unit.name)) {
        return L"The copy needs another file name.";
    }
    if (name.find_first_of(L"\\/:*?\"<>|$%") != std::wstring::npos || name.back() == L'.') {
        return L"This is no valid file name.";
    }
    if (!unit.className.empty()) {
        if (EqualNoCase(className, FromUtf8(unit.className))) {
            return L"The copy needs another class name.";
        }
        if (!IsIdentifier(className) || className.size() > 100) {
            return L"This is no valid class name.";
        }
        if (!unit.form.empty() && (className.front() != L'T' || !IsIdentifier(className.substr(1)))) {
            return L"The class of a form is a \"T\" and the name of the form.";
        }
        if (std::ranges::find(unit.others, ToUtf8(className)) != unit.others.end()) {
            return L"The unit has another class of this name.";
        }
    }
    return dialog.check(dialog.names);
}

/// What will be created, and what the user has to know about it.
std::wstring Description(const Dialog& dialog)
{
    const unit::Unit& unit = dialog.unit;
    std::wstring text = L"Creates ";
    for (size_t i = 0; i < unit.files.size(); ++i) {
        text += (i == 0 ? L"" : i + 1 < unit.files.size() ? L", " : L" and ") + dialog.names.unit +
                unit.files[i].path.extension().wstring();
    }
    if (!unit.form.empty()) {
        text += L" with the form " + FromUtf8(dialog.names.Form());
    }
    text += L".";
    if (!unit.others.empty()) {
        constexpr size_t kMaxNames = 4;
        text += L"\nMore classes keep their names and are then defined twice: ";
        for (size_t i = 0; i < std::min(unit.others.size(), kMaxNames); ++i) {
            text += (i == 0 ? L"" : L", ") + FromUtf8(unit.others[i]);
        }
        text += unit.others.size() > kMaxNames ? L", ..." : L".";
    }
    return text;
}

void Update(HWND hwnd, Dialog& dialog)
{
    std::wstring name = TextOf(GetDlgItem(hwnd, IDC_CLONE_UNIT));
    if (name.size() > 4 && EqualNoCase(std::wstring_view(name).substr(name.size() - 4), L".cpp")) {
        name.resize(name.size() - 4);
    }
    dialog.names.unit = name;
    if (!dialog.typed && !dialog.unit.className.empty()) {
        dialog.setting = true;
        SetDlgItemTextW(hwnd, IDC_CLONE_CLASS, FromUtf8(unit::SuggestClass(dialog.unit, name)).c_str());
        dialog.setting = false;
    }
    const std::wstring className = TextOf(GetDlgItem(hwnd, IDC_CLONE_CLASS));
    dialog.names.className = ToUtf8(className);
    const std::wstring problem = Problem(dialog, className);
    SetDlgItemTextW(hwnd, IDC_CLONE_NOTE, (problem.empty() ? Description(dialog) : problem).c_str());
    EnableWindow(GetDlgItem(hwnd, IDOK), problem.empty());
}

void OnInit(HWND hwnd, Dialog& dialog)
{
    SetWindowTextW(hwnd, (L"Clone Unit - " + dialog.unit.files.front().path.filename().wstring()).c_str());
    const HWND name = GetDlgItem(hwnd, IDC_CLONE_UNIT);
    SetWindowTextW(name, dialog.unit.name.c_str());
    EnableWindow(GetDlgItem(hwnd, IDC_CLONE_CLASS), !dialog.unit.className.empty());
    Update(hwnd, dialog);

    Theme::ApplyToWindow(hwnd);
    for (const int id : {IDC_CLONE_UNIT, IDC_CLONE_CLASS, IDOK, IDCANCEL}) {
        Theme::ApplyToControl(GetDlgItem(hwnd, id));
    }
    SendMessageW(name, EM_SETSEL, 0, -1);
    SetFocus(name);
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG:
        dialog = reinterpret_cast<Dialog*>(lParam);
        OnInit(hwnd, *dialog);
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam); // from here on changes are the user's
        return FALSE; // the focus is set
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case WM_COMMAND:
        if (!dialog) {
            break;
        }
        if (HIWORD(wParam) == EN_CHANGE && !dialog->setting) {
            dialog->typed = dialog->typed || LOWORD(wParam) == IDC_CLONE_CLASS;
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

std::optional<unit::Names> AskForClone(HWND owner, const unit::Unit& unit,
                                       const std::function<std::wstring(const unit::Names&)>& check)
{
    Dialog dialog{unit, check, {}};
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_CLONE), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.names);
}
