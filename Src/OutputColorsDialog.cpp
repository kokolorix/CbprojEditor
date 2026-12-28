#include "OutputColorsDialog.h"

#include <windowsx.h>
#include <commdlg.h>

#include <algorithm>
#include <string>
#include <utility>

#include "DialogText.h"
#include "Theme.h"
#include "resource.h"

#pragma comment(lib, "comdlg32.lib")

namespace {

constexpr int kKinds    = static_cast<int>(kOutputKinds);
constexpr int kMaxRules = 200;

struct Dialog {
    OutputColors colors;
    int shown = -1;       ///< The rule in the fields.
    bool setting = false; ///< The fields change without the user.
};

HWND ListOf(HWND hwnd)
{
    return GetDlgItem(hwnd, IDC_COLORS_LIST);
}

/// The color that the button stands for, or null if it is another control.
COLORREF* ColorOf(Dialog& dialog, int id)
{
    if (id >= IDC_COLORS_LIGHT && id < IDC_COLORS_LIGHT + kKinds) {
        return &dialog.colors.light[static_cast<size_t>(id - IDC_COLORS_LIGHT)];
    }
    if (id >= IDC_COLORS_DARK && id < IDC_COLORS_DARK + kKinds) {
        return &dialog.colors.dark[static_cast<size_t>(id - IDC_COLORS_DARK)];
    }
    return nullptr;
}

void ShowNote(HWND hwnd, const Dialog& dialog)
{
    std::wstring note = L"The first rule with a match gives the whole line its color. The patterns are regular expressions, "
                        L"such as \\bwarning\\b. Lines without a match are Text.";
    if (dialog.shown >= 0) {
        if (std::wstring error = PatternError(dialog.colors.rules[static_cast<size_t>(dialog.shown)].pattern);
            !error.empty()) {
            note = std::move(error);
        }
    }
    SetDlgItemTextW(hwnd, IDC_COLORS_NOTE, note.c_str());
}

void EnableControls(HWND hwnd, const Dialog& dialog)
{
    const bool any  = dialog.shown >= 0;
    const int count = static_cast<int>(dialog.colors.rules.size());
    for (const auto& [id, possible] : {std::pair{IDC_COLORS_PATTERN, any},
                                       {IDC_COLORS_KIND, any},
                                       {IDC_COLORS_CASE, any},
                                       {IDC_COLORS_CASE_TEXT, any},
                                       {IDC_COLORS_ADD, count < kMaxRules},
                                       {IDC_COLORS_REMOVE, any},
                                       {IDC_COLORS_UP, dialog.shown > 0},
                                       {IDC_COLORS_DOWN, any && dialog.shown + 1 < count}}) {
        const HWND control = GetDlgItem(hwnd, id);
        if (!possible && GetFocus() == control) {
            SetFocus(any ? ListOf(hwnd) : GetDlgItem(hwnd, IDC_COLORS_ADD));
        }
        EnableWindow(control, possible);
    }
}

/// Shows the rule that is selected in the list.
void ShowRule(HWND hwnd, Dialog& dialog)
{
    dialog.shown = ListBox_GetCurSel(ListOf(hwnd));
    const OutputRule rule = dialog.shown >= 0 ? dialog.colors.rules[static_cast<size_t>(dialog.shown)] : OutputRule{};
    dialog.setting = true;
    SetDlgItemTextW(hwnd, IDC_COLORS_PATTERN, rule.pattern.c_str());
    ComboBox_SetCurSel(GetDlgItem(hwnd, IDC_COLORS_KIND), static_cast<int>(rule.kind));
    CheckDlgButton(hwnd, IDC_COLORS_CASE, rule.ignoreCase ? BST_CHECKED : BST_UNCHECKED);
    dialog.setting = false;
    EnableControls(hwnd, dialog);
    ShowNote(hwnd, dialog);
}

/// Fills the list again and selects a line.
void FillList(HWND hwnd, Dialog& dialog, int selected)
{
    const HWND list = ListOf(hwnd);
    SetWindowRedraw(list, FALSE);
    ListBox_ResetContent(list);
    for (const OutputRule& rule : dialog.colors.rules) {
        ListBox_AddString(list, rule.pattern.c_str());
    }
    ListBox_SetCurSel(list, std::min(selected, static_cast<int>(dialog.colors.rules.size()) - 1));
    SetWindowRedraw(list, TRUE);
    InvalidateRect(list, nullptr, TRUE);
    ShowRule(hwnd, dialog);
}

/// Takes over what is in the fields.
void ReadFields(HWND hwnd, Dialog& dialog)
{
    if (dialog.setting || dialog.shown < 0) {
        return;
    }
    OutputRule& rule = dialog.colors.rules[static_cast<size_t>(dialog.shown)];
    const HWND edit  = GetDlgItem(hwnd, IDC_COLORS_PATTERN);
    std::wstring pattern(static_cast<size_t>(GetWindowTextLengthW(edit)), L'\0'); // spaces at its ends count
    GetWindowTextW(edit, pattern.data(), static_cast<int>(pattern.size()) + 1);
    const bool changed = pattern != rule.pattern;
    rule.pattern    = std::move(pattern);
    rule.kind       = static_cast<OutputKind>(std::max(0, ComboBox_GetCurSel(GetDlgItem(hwnd, IDC_COLORS_KIND))));
    rule.ignoreCase = IsDlgButtonChecked(hwnd, IDC_COLORS_CASE) == BST_CHECKED;
    const HWND list = ListOf(hwnd);
    if (changed) {
        ListBox_DeleteString(list, dialog.shown);
        ListBox_InsertString(list, dialog.shown, rule.pattern.c_str());
        ListBox_SetCurSel(list, dialog.shown);
        ShowNote(hwnd, dialog);
    }
    InvalidateRect(list, nullptr, FALSE);
}

void Move(HWND hwnd, Dialog& dialog, int step)
{
    const int from = dialog.shown;
    const int to   = from + step;
    if (from < 0 || to < 0 || to >= static_cast<int>(dialog.colors.rules.size())) {
        return;
    }
    std::swap(dialog.colors.rules[static_cast<size_t>(from)], dialog.colors.rules[static_cast<size_t>(to)]);
    FillList(hwnd, dialog, to);
}

/// A new rule goes above the selected one, as a general one below it would hide it.
void Add(HWND hwnd, Dialog& dialog)
{
    const int at = std::max(dialog.shown, 0);
    dialog.colors.rules.insert(dialog.colors.rules.begin() + at, OutputRule{L"", OutputKind::Information});
    FillList(hwnd, dialog, at);
    SetFocus(GetDlgItem(hwnd, IDC_COLORS_PATTERN));
}

void ChooseColorOf(HWND hwnd, Dialog& dialog, int id)
{
    static COLORREF custom[16]{}; // what the user has mixed, until the program ends
    COLORREF& color = *ColorOf(dialog, id);
    CHOOSECOLORW choose{};
    choose.lStructSize  = sizeof(choose);
    choose.hwndOwner    = hwnd;
    choose.rgbResult    = color;
    choose.lpCustColors = custom;
    choose.Flags        = CC_FULLOPEN | CC_RGBINIT | CC_ANYCOLOR;
    if (ChooseColorW(&choose)) {
        color = choose.rgbResult;
        InvalidateRect(GetDlgItem(hwnd, id), nullptr, FALSE);
        InvalidateRect(ListOf(hwnd), nullptr, FALSE);
    }
}

/// Selects the first rule with a pattern that is not valid, with the focus there. Returns whether all are.
bool Check(HWND hwnd, Dialog& dialog)
{
    for (size_t i = 0; i < dialog.colors.rules.size(); ++i) {
        if (!PatternError(dialog.colors.rules[i].pattern).empty()) {
            ListBox_SetCurSel(ListOf(hwnd), static_cast<int>(i));
            ShowRule(hwnd, dialog);
            SetFocus(GetDlgItem(hwnd, IDC_COLORS_PATTERN));
            MessageBeep(MB_ICONWARNING);
            return false;
        }
    }
    return true;
}

/// A rule in the color that its lines get at the moment.
void DrawRule(const DRAWITEMSTRUCT& draw, const Dialog& dialog)
{
    if (draw.itemID >= dialog.colors.rules.size()) { // also -1 for an empty list
        FillRect(draw.hDC, &draw.rcItem, Theme::Brush(Theme::Colors().window));
        return;
    }
    const OutputRule& rule = dialog.colors.rules[draw.itemID];
    const bool selected    = draw.itemState & ODS_SELECTED;
    const auto& colors     = Theme::IsDark() ? dialog.colors.dark : dialog.colors.light;
    FillRect(draw.hDC, &draw.rcItem, Theme::Brush(selected ? Theme::Colors().selection : Theme::Colors().window));
    SetBkMode(draw.hDC, TRANSPARENT);
    SetTextColor(draw.hDC, selected                  ? Theme::IsDark() ? Theme::Colors().text : GetSysColor(COLOR_HIGHLIGHTTEXT)
                           : Theme::IsHighContrast() ? Theme::Colors().text
                                                     : colors[static_cast<size_t>(rule.kind)]);
    RECT rect = draw.rcItem;
    InflateRect(&rect, -MulDiv(4, static_cast<int>(GetDpiForWindow(draw.hwndItem)), USER_DEFAULT_SCREEN_DPI), 0);
    DrawTextW(draw.hDC, rule.pattern.c_str(), -1, &rect, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
}

/// A sample of the color on the background of its theme, whichever theme is active.
void DrawSample(const DRAWITEMSTRUCT& draw, COLORREF color)
{
    const bool dark = draw.CtlID >= IDC_COLORS_DARK;
    RECT rect = draw.rcItem;
    FillRect(draw.hDC, &rect, Theme::Brush(draw.itemState & ODS_FOCUS ? Theme::Colors().accent : Theme::Colors().shadow));
    const int border = draw.itemState & ODS_FOCUS ? 2 : 1;
    InflateRect(&rect, -border, -border);
    FillRect(draw.hDC, &rect, Theme::Brush(dark ? RGB(30, 30, 30) : RGB(255, 255, 255)));
    SetBkMode(draw.hDC, TRANSPARENT);
    SetTextColor(draw.hDC, color);
    DrawTextW(draw.hDC, L"Abc", -1, &rect, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
}

void OnInit(HWND hwnd, Dialog& dialog)
{
    for (int i = 0; i < kKinds; ++i) {
        ComboBox_AddString(GetDlgItem(hwnd, IDC_COLORS_KIND), OutputKindName(static_cast<OutputKind>(i)));
    }
    Edit_LimitText(GetDlgItem(hwnd, IDC_COLORS_PATTERN), 2000);
    ListBox_SetItemHeight(ListOf(hwnd), 0, MulDiv(18, static_cast<int>(GetDpiForWindow(hwnd)), USER_DEFAULT_SCREEN_DPI));
    FillList(hwnd, dialog, 0);
    Theme::ApplyToDialog(hwnd);
    SetFocus(dialog.colors.rules.empty() ? GetDlgItem(hwnd, IDC_COLORS_ADD) : ListOf(hwnd));
}

void OnCommand(HWND hwnd, Dialog& dialog, int id, int code)
{
    switch (id) {
    case IDC_COLORS_LIST:
        if (code == LBN_SELCHANGE) {
            ShowRule(hwnd, dialog);
        }
        break;
    case IDC_COLORS_ADD:
        Add(hwnd, dialog);
        break;
    case IDC_COLORS_REMOVE:
        if (dialog.shown >= 0) {
            dialog.colors.rules.erase(dialog.colors.rules.begin() + dialog.shown);
            FillList(hwnd, dialog, dialog.shown);
        }
        break;
    case IDC_COLORS_UP:
    case IDC_COLORS_DOWN:
        Move(hwnd, dialog, id == IDC_COLORS_UP ? -1 : 1);
        break;
    case IDC_COLORS_PATTERN:
        if (code == EN_CHANGE) {
            ReadFields(hwnd, dialog);
        }
        break;
    case IDC_COLORS_KIND:
        if (code == CBN_SELCHANGE) {
            ReadFields(hwnd, dialog);
        }
        break;
    case IDC_COLORS_CASE:
        ReadFields(hwnd, dialog);
        break;
    case IDC_COLORS_CASE_TEXT: // on its own, as a check box draws its text black in dark mode
        if (code == STN_CLICKED || code == STN_DBLCLK) {
            SendDlgItemMessageW(hwnd, IDC_COLORS_CASE, BM_CLICK, 0, 0);
        }
        break;
    case IDC_COLORS_DEFAULTS:
        dialog.colors = DefaultOutputColors();
        FillList(hwnd, dialog, 0);
        InvalidateRect(hwnd, nullptr, FALSE);
        for (int i = 0; i < kKinds; ++i) {
            InvalidateRect(GetDlgItem(hwnd, IDC_COLORS_LIGHT + i), nullptr, FALSE);
            InvalidateRect(GetDlgItem(hwnd, IDC_COLORS_DARK + i), nullptr, FALSE);
        }
        break;
    case IDOK:
        if (Check(hwnd, dialog)) {
            EndDialog(hwnd, IDOK);
        }
        break;
    case IDCANCEL:
        EndDialog(hwnd, IDCANCEL);
        break;
    default:
        if (ColorOf(dialog, id) && code == BN_CLICKED) {
            ChooseColorOf(hwnd, dialog, id);
        }
        break;
    }
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG:
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        OnInit(hwnd, *reinterpret_cast<Dialog*>(lParam));
        return FALSE; // the focus is set
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return Theme::ColorText(wParam);
    case WM_DRAWITEM: {
        const auto& draw = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (!dialog) {
            break;
        }
        if (const COLORREF* color = ColorOf(*dialog, static_cast<int>(draw.CtlID))) {
            DrawSample(draw, *color);
        } else if (draw.CtlID == IDC_COLORS_LIST) {
            DrawRule(draw, *dialog);
        } else {
            DrawListLine(draw);
        }
        return TRUE;
    }
    case WM_COMMAND:
        if (dialog) {
            OnCommand(hwnd, *dialog, LOWORD(wParam), HIWORD(wParam));
            return TRUE;
        }
        break;
    default:
        break;
    }
    return FALSE;
}

} // namespace

std::optional<OutputColors> EditOutputColors(HWND owner, const OutputColors& present)
{
    Dialog dialog{present};
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_OUTPUT_COLORS), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.colors);
}
