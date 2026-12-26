#include "NewFileDialog.h"

#include <commctrl.h>

#include <algorithm>
#include <array>
#include <filesystem>

#include "DialogText.h"
#include "Icons.h"
#include "Project.h"
#include "TextFile.h"
#include "Theme.h"
#include "resource.h"

namespace {

struct Entry {
    unit::Kind kind;
    Icon icon;
    const wchar_t* name;
    const wchar_t* description;
    const wchar_t* files; ///< Their extensions.
};

/// In the order of C++Builder.
constexpr std::array kEntries{
    Entry{unit::Kind::C, Icon::CFile, L"C File", L"C source file, without header", L".c"},
    Entry{unit::Kind::Cpp, Icon::Cpp, L"CPP File", L"C++ source file, without header", L".cpp"},
    Entry{unit::Kind::Header, Icon::Header, L"Header File", L"C or C++ header file", L".h"},
    Entry{unit::Kind::Unit, Icon::Unit, L"Unit", L"C++ source and header file", L".cpp and .h"},
    Entry{unit::Kind::DataModule, Icon::DataModule, L"Data Module", L"Holds non-visual components, such as those for databases",
          L".cpp, .h and .dfm"},
    Entry{unit::Kind::Thread, Icon::Thread, L"Thread Object", L"A unit with a class derived from TThread", L".cpp and .h"},
    Entry{unit::Kind::Form, Icon::Form, L"VCL Form", L"A window", L".cpp, .h and .dfm"},
    Entry{unit::Kind::Frame, Icon::Frame, L"VCL Frame", L"Controls to be placed on forms and other frames",
          L".cpp, .h and .dfm"},
};

struct Dialog {
    bool list; ///< All kinds can be chosen.
    const std::wstring& where;
    const std::function<NewFile(unit::Kind)>& suggest;
    const std::function<std::wstring(const NewFile&)>& check;
    NewFile file;
    bool nameTyped  = false; ///< They are the user's.
    bool classTyped = false;
    bool setting    = false; ///< The fields are being set here.
    HIMAGELIST icons = nullptr;
};

const Entry& EntryOf(unit::Kind kind)
{
    for (const Entry& entry : kEntries) {
        if (entry.kind == kind) {
            return entry;
        }
    }
    return kEntries.front();
}

/// Why the names cannot be used; empty if they can.
std::wstring Problem(const Dialog& dialog, const std::wstring& className)
{
    if (!IsFileName(std::filesystem::path(dialog.file.name).filename().wstring())) {
        return dialog.file.name.empty() ? L"The file needs a name." : L"This is no valid file name.";
    }
    if (unit::HasForm(dialog.file.kind) && !IsFormClass(className)) {
        return L"The class of a form is a \"T\" and the name of the form.";
    }
    if (unit::HasClass(dialog.file.kind) && !IsIdentifier(className)) {
        return L"This is no valid class name.";
    }
    return dialog.check(dialog.file);
}

void Update(HWND hwnd, Dialog& dialog)
{
    std::filesystem::path name = TrimmedText(GetDlgItem(hwnd, IDC_NEW_NAME));
    for (const wchar_t* extension : {L".cpp", L".c", L".h", L".dfm"}) {
        if (EqualNoCase(name.extension().native(), extension)) {
            name.replace_extension();
            break;
        }
    }
    dialog.file.name = name.wstring();
    const bool hasClass = unit::HasClass(dialog.file.kind);
    const std::wstring className = hasClass ? TrimmedText(GetDlgItem(hwnd, IDC_NEW_CLASS)) : std::wstring();
    dialog.file.className = ToUtf8(className);
    const std::wstring problem = Problem(dialog, className);
    const std::wstring note = L"Creates " + name.filename().wstring() + EntryOf(dialog.file.kind).files +
                              (unit::HasForm(dialog.file.kind) ? L" with the form " + className.substr(std::min<size_t>(1, className.size()))
                                                               : std::wstring()) +
                              L" when the project is saved.";
    SetDlgItemTextW(hwnd, IDC_NEW_NOTE, (problem.empty() ? note : problem).c_str());
    EnableWindow(GetDlgItem(hwnd, IDOK), problem.empty());
}

void SetKind(HWND hwnd, Dialog& dialog, unit::Kind kind)
{
    dialog.file.kind = kind;
    const NewFile free = dialog.suggest(kind);
    dialog.setting = true;
    if (!dialog.nameTyped) {
        SetDlgItemTextW(hwnd, IDC_NEW_NAME, free.name.c_str());
    }
    if (!dialog.classTyped || !unit::HasClass(kind)) {
        SetDlgItemTextW(hwnd, IDC_NEW_CLASS, FromUtf8(free.className).c_str());
        dialog.classTyped = false;
    }
    dialog.setting = false;
    EnableWindow(GetDlgItem(hwnd, IDC_NEW_CLASS), unit::HasClass(kind));
    Update(hwnd, dialog);
}

int Scaled(HWND hwnd, int value)
{
    return MulDiv(value, static_cast<int>(GetDpiForWindow(hwnd)), USER_DEFAULT_SCREEN_DPI);
}

void OnInit(HWND hwnd, Dialog& dialog)
{
    SetWindowTextW(hwnd, ((dialog.list ? std::wstring(L"New Items") : L"New " + std::wstring(EntryOf(dialog.file.kind).name)) +
                          L" - " + dialog.where).c_str());
    SetKind(hwnd, dialog, dialog.file.kind);
    Theme::ApplyToDialog(hwnd);
    if (const HWND list = GetDlgItem(hwnd, IDC_NEW_LIST)) {
        dialog.icons = CreateIcons(Scaled(hwnd, 24), Theme::IsDark());
        SendMessageW(list, LB_SETITEMHEIGHT, 0, Scaled(hwnd, 40));
        for (const Entry& entry : kEntries) {
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(entry.name)); // for screen readers
            if (entry.kind == dialog.file.kind) {
                SendMessageW(list, LB_SETCURSEL, static_cast<WPARAM>(&entry - kEntries.data()), 0);
            }
        }
        SetFocus(list);
        return;
    }
    const HWND name = GetDlgItem(hwnd, IDC_NEW_NAME);
    SendMessageW(name, EM_SETSEL, 0, -1);
    SetFocus(name);
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG:
        dialog = reinterpret_cast<Dialog*>(lParam);
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        OnInit(hwnd, *dialog);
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
                SetKind(hwnd, *dialog, kEntries[static_cast<size_t>(index)].kind);
            }
            return TRUE;
        }
        if (LOWORD(wParam) == IDC_NEW_LIST && HIWORD(wParam) == LBN_DBLCLK) {
            if (IsWindowEnabled(GetDlgItem(hwnd, IDOK))) {
                EndDialog(hwnd, IDOK);
            }
            return TRUE;
        }
        if (HIWORD(wParam) == EN_CHANGE && !dialog->setting) {
            (LOWORD(wParam) == IDC_NEW_CLASS ? dialog->classTyped : dialog->nameTyped) = true;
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

void DrawNewItem(const DRAWITEMSTRUCT& draw, HIMAGELIST icons, Icon icon, const wchar_t* name, const wchar_t* description)
{
    const Palette& colors = Theme::Colors();
    const bool selected = (draw.itemState & ODS_SELECTED) != 0;
    const int margin = Scaled(draw.hwndItem, 8);
    const int size = Scaled(draw.hwndItem, 24);
    FillRect(draw.hDC, &draw.rcItem, Theme::Brush(selected ? colors.selection : colors.window));
    ImageList_Draw(icons, static_cast<int>(icon), draw.hDC, draw.rcItem.left + margin,
                   (draw.rcItem.top + draw.rcItem.bottom - size) / 2, ILD_NORMAL);
    SetBkMode(draw.hDC, TRANSPARENT);
    RECT text = draw.rcItem;
    text.left += size + 2 * margin;
    text.right -= margin;
    text.top += Scaled(draw.hwndItem, 3);
    text.bottom -= Scaled(draw.hwndItem, 3);
    // The light selection is the one of Windows, which needs its own text color.
    const COLORREF marked = Theme::IsDark() ? colors.text : GetSysColor(COLOR_HIGHLIGHTTEXT);
    SetTextColor(draw.hDC, selected ? marked : colors.text);
    DrawTextW(draw.hDC, name, -1, &text, DT_SINGLELINE | DT_TOP | DT_NOPREFIX);
    SetTextColor(draw.hDC, selected ? marked : colors.grayText);
    DrawTextW(draw.hDC, description, -1, &text, DT_SINGLELINE | DT_BOTTOM | DT_NOPREFIX | DT_END_ELLIPSIS);
    if ((draw.itemState & ODS_FOCUS) && !(draw.itemState & ODS_NOFOCUSRECT)) {
        DrawFocusRect(draw.hDC, &draw.rcItem);
    }
}

std::optional<NewFile> AskForNewFile(HWND owner, std::optional<unit::Kind> kind, const std::wstring& where,
                                     const std::function<NewFile(unit::Kind)>& suggest,
                                     const std::function<std::wstring(const NewFile&)>& check)
{
    Dialog dialog{!kind, where, suggest, check, {kind.value_or(unit::Kind::Unit), {}, {}}};
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(kind ? IDD_NEW_FILE : IDD_NEW_ITEMS), owner,
                        DialogProc, reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.file);
}
