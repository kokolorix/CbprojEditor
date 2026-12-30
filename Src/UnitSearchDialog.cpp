#include "UnitSearchDialog.h"

#include <commctrl.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "ClearButton.h"
#include "DialogText.h"
#include "Icons.h"
#include "NamePattern.h"
#include "ProjectTree.h"
#include "Theme.h"
#include "resource.h"

namespace {

struct File {
    std::wstring name;
    std::wstring path;
};

struct Unit {
    File file;
    std::vector<File> members; ///< The other files of the unit.
    std::filesystem::path project;
    bool own = false;          ///< Of the project whose files are listed.
};

/// A line of the list. Both point into Dialog::units.
struct Line {
    const File* file;
    const Unit* unit;
};

struct Dialog {
    std::vector<Unit> units; ///< Of the whole group by name, each one once.
    std::vector<Line> lines; ///< Those that match.
    bool choice;             ///< There are other projects than the one whose files are listed.
    bool& wholeGroup;
    std::optional<Place> chosen;
};

/// Below, equal to or above 0. Case is ignored.
int Compare(const std::wstring& a, const std::wstring& b)
{
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) -
           CSTR_EQUAL;
}

/// Copies them, since the projects can be read again while the dialog is open.
std::vector<Unit> UnitsOf(const ProjectGroup& group, const Project* own)
{
    std::vector<Unit> units;
    for (const Project& project : group.projects) {
        for (const SourceFile& file : project.files) {
            Unit unit{{file.name, file.path}, {}, project.path, !own || &project == own};
            for (const SourceFile& member : file.members) {
                if (Compare(member.path, file.path) != 0) {
                    unit.members.push_back({member.name, member.path});
                }
            }
            units.push_back(std::move(unit));
        }
    }
    std::ranges::stable_sort(units, [](const Unit& a, const Unit& b) { // the one of the own project stays
        const int order = Compare(a.file.path, b.file.path);
        return order != 0 ? order < 0 : a.own && !b.own;
    });
    const auto same = [](const Unit& a, const Unit& b) { return Compare(a.file.path, b.file.path) == 0; };
    const auto rest = std::ranges::unique(units, same);
    units.erase(rest.begin(), rest.end());
    std::ranges::stable_sort(units, [](const Unit& a, const Unit& b) { return Compare(a.file.name, b.file.name) < 0; });
    return units;
}

/// Names that begin with the text come first.
std::vector<Line> Matches(const std::vector<Unit>& units, bool all, const NamePattern& pattern)
{
    std::vector<Line> first;
    std::vector<Line> others;
    const auto add = [&](const File& file, const Unit& unit) {
        if (pattern.Empty()) {
            first.push_back({&file, &unit});
            return true;
        }
        const auto match = pattern.Find(file.name);
        if (match) {
            (match->first == 0 ? first : others).push_back({&file, &unit});
        }
        return match.has_value();
    };
    for (const Unit& unit : units) {
        if ((all || unit.own) && !add(unit.file, unit)) {
            for (const File& member : unit.members) {
                add(member, unit);
            }
        }
    }
    first.insert(first.end(), others.begin(), others.end());
    return first;
}

/// In parentheses, as C++Builder shows it.
std::wstring FolderText(const File& file)
{
    return L"(" + std::filesystem::path(file.path).parent_path().wstring() + L")";
}

/// The column takes what the vertical scroll bar leaves. Left to itself, it would get as wide as the longest path.
void FitColumn(HWND list, size_t lines)
{
    const int bar = GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(list));
    RECT client{};
    GetClientRect(list, &client);
    int width = client.right;
    if (GetWindowLongPtrW(list, GWL_STYLE) & WS_VSCROLL) { // still from the lines before
        width += bar;
    }
    if (lines > static_cast<size_t>(ListView_GetCountPerPage(list))) {
        width -= bar;
    }
    ListView_SetColumnWidth(list, 0, width);
}

void Fill(HWND hwnd, Dialog& dialog)
{
    const HWND list = GetDlgItem(hwnd, IDC_UNITS_LIST);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_SetItemCountEx(list, 0, 0); // the lines that it may ask for go now
    dialog.lines = Matches(dialog.units, dialog.choice && dialog.wholeGroup,
                           NamePattern(TrimmedText(GetDlgItem(hwnd, IDC_UNITS_NAME))));
    ListView_SetItemCountEx(list, static_cast<int>(dialog.lines.size()), 0);
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    FitColumn(list, dialog.lines.size());
    ListView_SetItemState(list, -1, 0, LVIS_SELECTED);
    if (!dialog.lines.empty()) {
        ListView_SetItemState(list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, 0, FALSE);
    }
    InvalidateRect(list, nullptr, TRUE);
}

/// The keys that move the selection in the list work in the field as well.
LRESULT CALLBACK NameProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR)
{
    switch (msg) {
    case WM_KEYDOWN:
        if (wParam == VK_UP || wParam == VK_DOWN || wParam == VK_PRIOR || wParam == VK_NEXT) {
            return SendDlgItemMessageW(GetParent(hwnd), IDC_UNITS_LIST, msg, wParam, lParam);
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, NameProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void OnInit(HWND hwnd, Dialog& dialog)
{
    const HWND list = GetDlgItem(hwnd, IDC_UNITS_LIST);
    const int dpi   = static_cast<int>(GetDpiForWindow(hwnd));
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    // The list deletes both. The small images only give the lines their height.
    ListView_SetImageList(list, CreateIcons(MulDiv(16, dpi, USER_DEFAULT_SCREEN_DPI), Theme::IsDark()), LVSIL_NORMAL);
    ListView_SetImageList(list, ImageList_Create(1, MulDiv(20, dpi, USER_DEFAULT_SCREEN_DPI), ILC_COLOR32, 0, 1),
                          LVSIL_SMALL);
    LVCOLUMNW column{};
    ListView_InsertColumn(list, 0, &column);
    CheckDlgButton(hwnd, IDC_UNITS_GROUP, dialog.choice && dialog.wholeGroup ? BST_CHECKED : BST_UNCHECKED);
    EnableWindow(GetDlgItem(hwnd, IDC_UNITS_GROUP), dialog.choice);
    const HWND name = GetDlgItem(hwnd, IDC_UNITS_NAME);
    SetWindowSubclass(name, NameProc, 0, 0);
    AddClearButton(name);
    SendMessageW(name, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Name, * and ? are wildcards"));
    Theme::ApplyToDialog(hwnd);
    Fill(hwnd, dialog);
    SetFocus(name);
}

void Choose(HWND hwnd, Dialog& dialog)
{
    const int line = ListView_GetNextItem(GetDlgItem(hwnd, IDC_UNITS_LIST), -1, LVNI_SELECTED);
    if (line < 0 || static_cast<size_t>(line) >= dialog.lines.size()) {
        MessageBeep(MB_ICONWARNING);
        return;
    }
    const Line& chosen = dialog.lines[static_cast<size_t>(line)];
    dialog.chosen.emplace();
    dialog.chosen->project = chosen.unit->project;
    dialog.chosen->file    = chosen.file->path;
    EndDialog(hwnd, IDOK);
}

/// The icon, the name and in gray the folder.
void DrawLine(const DRAWITEMSTRUCT& draw, const Dialog& dialog)
{
    if (draw.itemID >= dialog.lines.size()) {
        return;
    }
    const File& file       = *dialog.lines[draw.itemID].file;
    const Palette& colors  = Theme::Colors();
    const int dpi          = static_cast<int>(GetDpiForWindow(draw.hwndItem));
    const bool selected    = draw.itemState & ODS_SELECTED;
    const bool highlighted = selected && !Theme::IsDark();
    FillRect(draw.hDC, &draw.rcItem, Theme::Brush(selected ? colors.selection : colors.window));
    RECT rect = draw.rcItem;
    rect.left += MulDiv(4, dpi, USER_DEFAULT_SCREEN_DPI);
    const HIMAGELIST icons = ListView_GetImageList(draw.hwndItem, LVSIL_NORMAL);
    int width  = 0;
    int height = 0;
    ImageList_GetIconSize(icons, &width, &height);
    ImageList_Draw(icons, static_cast<int>(FileIcon(file.path)), draw.hDC, rect.left,
                   (rect.top + rect.bottom - height) / 2, ILD_NORMAL);
    rect.left += width + MulDiv(4, dpi, USER_DEFAULT_SCREEN_DPI);
    rect.right -= MulDiv(4, dpi, USER_DEFAULT_SCREEN_DPI);

    constexpr UINT kFormat = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX;
    SetBkMode(draw.hDC, TRANSPARENT);
    SetTextColor(draw.hDC, highlighted ? GetSysColor(COLOR_HIGHLIGHTTEXT) : colors.text);
    DrawTextW(draw.hDC, file.name.c_str(), -1, &rect, kFormat | DT_END_ELLIPSIS);
    SIZE size{};
    GetTextExtentPoint32W(draw.hDC, file.name.c_str(), static_cast<int>(file.name.size()), &size);
    rect.left += size.cx + MulDiv(4, dpi, USER_DEFAULT_SCREEN_DPI);
    if (rect.left < rect.right) {
        SetTextColor(draw.hDC, highlighted ? GetSysColor(COLOR_HIGHLIGHTTEXT) : colors.grayText);
        DrawTextW(draw.hDC, FolderText(file).c_str(), -1, &rect, kFormat | DT_PATH_ELLIPSIS);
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
    case WM_CTLCOLORSTATIC: {
        const LRESULT brush = Theme::ColorText(wParam);
        // Windows would draw the text of a disabled control embossed, which is too bright in dark mode.
        if (dialog && !dialog->choice && GetDlgCtrlID(reinterpret_cast<HWND>(lParam)) == IDC_UNITS_GROUP_TEXT) {
            SetTextColor(reinterpret_cast<HDC>(wParam), Theme::Colors().grayText);
        }
        return brush;
    }
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case WM_DRAWITEM:
        if (dialog && wParam == IDC_UNITS_LIST) {
            DrawLine(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam), *dialog);
            return TRUE;
        }
        break;
    case WM_NOTIFY: {
        const auto* header = reinterpret_cast<const NMHDR*>(lParam);
        if (!dialog || header->idFrom != IDC_UNITS_LIST) {
            break;
        }
        if (header->code == LVN_GETDISPINFOW) { // for the tooltip and for screen readers
            LVITEMW& item = reinterpret_cast<NMLVDISPINFOW*>(lParam)->item;
            if (item.mask & LVIF_TEXT && item.cchTextMax > 0 && static_cast<size_t>(item.iItem) < dialog->lines.size()) {
                const File& file = *dialog->lines[static_cast<size_t>(item.iItem)].file;
                lstrcpynW(item.pszText, (file.name + L" " + FolderText(file)).c_str(), item.cchTextMax);
            }
        } else if (header->code == NM_DBLCLK && reinterpret_cast<const NMITEMACTIVATE*>(lParam)->iItem >= 0) {
            Choose(hwnd, *dialog);
        }
        break;
    }
    case WM_COMMAND:
        if (!dialog) {
            break;
        }
        switch (LOWORD(wParam)) {
        case IDC_UNITS_NAME:
            if (HIWORD(wParam) == EN_CHANGE) {
                Fill(hwnd, *dialog);
            }
            return TRUE;
        case IDC_UNITS_GROUP:
            dialog->wholeGroup = IsDlgButtonChecked(hwnd, IDC_UNITS_GROUP) == BST_CHECKED;
            Fill(hwnd, *dialog);
            return TRUE;
        case IDC_UNITS_GROUP_TEXT: // on its own, as a check box draws its text black in dark mode
            if (HIWORD(wParam) == STN_CLICKED && dialog->choice) {
                SendDlgItemMessageW(hwnd, IDC_UNITS_GROUP, BM_CLICK, 0, 0);
            }
            return TRUE;
        case IDOK:
            Choose(hwnd, *dialog);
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

std::optional<Place> ShowUnitSearch(HWND owner, const ProjectGroup& group, const Project* project, bool& wholeGroup)
{
    Dialog dialog{UnitsOf(group, project), {}, project && group.projects.size() > 1, wholeGroup, std::nullopt};
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_UNITS), owner, DialogProc,
                    reinterpret_cast<LPARAM>(&dialog));
    return std::move(dialog.chosen);
}
