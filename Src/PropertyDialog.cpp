#include "PropertyDialog.h"

#include <commctrl.h>
#include <uxtheme.h>

#include <algorithm>

#include "Theme.h"
#include "resource.h"

#pragma comment(lib, "uxtheme.lib")

namespace {

struct Dialog {
    const std::wstring& where;
    const std::vector<PropertySection>& levels;
    const std::vector<std::wstring>& names;
    NewProperty result;
    bool typed = false; ///< The value is the user's, not the present one.
};

std::wstring TextOf(HWND control)
{
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(control)), L'\0');
    GetWindowTextW(control, text.data(), static_cast<int>(text.size()) + 1);
    return text;
}

const PropertySection& Level(HWND hwnd, const Dialog& dialog)
{
    const LRESULT index = SendDlgItemMessageW(hwnd, IDC_PROPERTY_LEVEL, CB_GETCURSEL, 0, 0);
    return dialog.levels[std::clamp<size_t>(static_cast<size_t>(std::max<LRESULT>(index, 0)), 0,
                                            dialog.levels.size() - 1)];
}

/// Shows the value that the property has on the level, as setting it again changes it.
void ShowPresent(HWND hwnd, Dialog& dialog, const std::wstring& name)
{
    const std::vector<Property>& properties = Level(hwnd, dialog).properties;
    const auto present = std::ranges::find_if(
        properties, [&name](const Property& property) { return EqualNoCase(property.name, name); });
    const bool found = present != properties.end();
    SetDlgItemTextW(hwnd, IDC_PROPERTY_NOTE, found ? L"It is set on this level already and will be changed." : L"");
    if (!dialog.typed) {
        SetDlgItemTextW(hwnd, IDC_PROPERTY_VALUE, found ? present->value.c_str() : L"");
        dialog.typed = false; // EN_CHANGE has set it
    }
    EnableWindow(GetDlgItem(hwnd, IDOK), !name.empty());
}

void OnInit(HWND hwnd, const Dialog& dialog)
{
    SetWindowTextW(hwnd, (L"Add Property - " + dialog.where).c_str());
    const HWND level = GetDlgItem(hwnd, IDC_PROPERTY_LEVEL);
    const HWND name  = GetDlgItem(hwnd, IDC_PROPERTY_NAME);
    for (const PropertySection& section : dialog.levels) {
        SendMessageW(level, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(section.title.c_str()));
    }
    SendMessageW(level, CB_SETCURSEL, 0, 0);
    for (const std::wstring& suggestion : dialog.names) {
        SendMessageW(name, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(suggestion.c_str()));
    }
    SendDlgItemMessageW(hwnd, IDC_PROPERTY_VALUE, EM_SETLIMITTEXT, 0, 0);
    EnableWindow(GetDlgItem(hwnd, IDOK), FALSE);

    Theme::ApplyToWindow(hwnd);
    for (const int id : {IDC_PROPERTY_VALUE, IDOK, IDCANCEL}) {
        Theme::ApplyToControl(GetDlgItem(hwnd, id));
    }
    for (const HWND combo : {level, name}) {
        SetWindowTheme(combo, Theme::IsDark() ? L"DarkMode_CFD" : nullptr, nullptr);
        COMBOBOXINFO info{sizeof(info)};
        if (GetComboBoxInfo(combo, &info)) {
            Theme::ApplyToControl(info.hwndList);
        }
    }
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG:
        dialog = reinterpret_cast<Dialog*>(lParam);
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        OnInit(hwnd, *dialog);
        SetFocus(GetDlgItem(hwnd, IDC_PROPERTY_NAME));
        return FALSE; // the focus is set
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return Theme::ColorText(wParam);
    case WM_COMMAND: {
        const HWND name = GetDlgItem(hwnd, IDC_PROPERTY_NAME);
        switch (MAKELONG(LOWORD(wParam), HIWORD(wParam))) {
        case MAKELONG(IDC_PROPERTY_VALUE, EN_CHANGE):
            dialog->typed = true;
            return TRUE;
        case MAKELONG(IDC_PROPERTY_LEVEL, CBN_SELCHANGE):
        case MAKELONG(IDC_PROPERTY_NAME, CBN_EDITCHANGE):
            ShowPresent(hwnd, *dialog, TextOf(name));
            return TRUE;
        case MAKELONG(IDC_PROPERTY_NAME, CBN_SELCHANGE): { // the edit control still has the old text
            const auto index = static_cast<WPARAM>(SendMessageW(name, CB_GETCURSEL, 0, 0));
            std::wstring text(static_cast<size_t>(std::max<LRESULT>(SendMessageW(name, CB_GETLBTEXTLEN, index, 0), 0)),
                              L'\0');
            SendMessageW(name, CB_GETLBTEXT, index, reinterpret_cast<LPARAM>(text.data()));
            ShowPresent(hwnd, *dialog, text);
            return TRUE;
        }
        case IDOK:
            dialog->result = {Level(hwnd, *dialog).level.value_or(L""), TextOf(name),
                              TextOf(GetDlgItem(hwnd, IDC_PROPERTY_VALUE))};
            EndDialog(hwnd, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        default:
            break;
        }
        break;
    }
    default:
        break;
    }
    return FALSE;
}

} // namespace

std::optional<NewProperty> AskForProperty(HWND owner, const std::wstring& where,
                                          const std::vector<PropertySection>& levels,
                                          const std::vector<std::wstring>& names)
{
    Dialog dialog{where, levels, names, {}, false};
    if (levels.empty() ||
        DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_PROPERTY), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.result);
}
