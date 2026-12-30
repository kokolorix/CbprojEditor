#include "HistoryDialog.h"

#include <commctrl.h>

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "ClearButton.h"
#include "DialogText.h"
#include "NamePattern.h"
#include "Theme.h"
#include "resource.h"

namespace {

enum Column { kFile, kLine, kView, kProject, kGroup, kTime, kFolder, kColumns };

struct Row {
    Visited visit;
    std::wstring texts[kColumns];
};

struct Dialog {
    NavigationHistory& history;
    std::vector<Row> rows;     ///< All of them.
    std::vector<size_t> shown; ///< Those that match the filter, in the order of the list.
    std::optional<Place> chosen;
};

/// In the format of Windows and the local time.
std::wstring TimeText(int64_t seconds)
{
    constexpr int64_t kTo1970 = 11644473600; // from 1601, in seconds
    ULARGE_INTEGER ticks{};
    ticks.QuadPart = static_cast<ULONGLONG>(std::max<int64_t>(seconds, 0) + kTo1970) * 10'000'000;
    const FILETIME file{ticks.LowPart, ticks.HighPart};
    SYSTEMTIME utc{};
    SYSTEMTIME local{};
    wchar_t date[80]{};
    wchar_t time[80]{};
    if (!FileTimeToSystemTime(&file, &utc) || !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local) ||
        !GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &local, nullptr, date, ARRAYSIZE(date), nullptr) ||
        !GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &local, nullptr, time, ARRAYSIZE(time))) {
        return {};
    }
    return std::wstring(date) + L" " + time;
}

Row MakeRow(Visited visit)
{
    const Place& place = visit.place;
    Row row;
    row.texts[kFile]    = place.file.filename().wstring();
    row.texts[kLine]    = place.position ? std::to_wstring(place.position->line + 1) : L"";
    row.texts[kView]    = !place.designer ? L"" : *place.designer ? L"Design" : L"Text";
    row.texts[kProject] = place.filesystem ? L"(Filesystem)" : place.project.stem().wstring();
    row.texts[kGroup]   = place.group == place.project ? L"" : place.group.stem().wstring();
    row.texts[kTime]    = TimeText(visit.time);
    row.texts[kFolder]  = place.file.parent_path().wstring();
    row.visit = std::move(visit);
    return row;
}

void UpdateButtons(HWND hwnd, const Dialog& dialog)
{
    const UINT selected = ListView_GetSelectedCount(GetDlgItem(hwnd, IDC_HISTORY_LIST));
    for (const auto& [id, enabled] : {std::pair{IDOK, selected == 1},
                                      {IDC_HISTORY_REMOVE, selected > 0},
                                      {IDC_HISTORY_CLEAR, !dialog.rows.empty()}}) {
        const HWND button = GetDlgItem(hwnd, id);
        if (!enabled && button == GetFocus()) { // a disabled one would swallow the keys
            SetFocus(GetDlgItem(hwnd, IDC_HISTORY_LIST));
        }
        EnableWindow(button, enabled);
    }
}

/// Selects the row, or the last one if there are fewer.
void Fill(HWND hwnd, Dialog& dialog, int selected)
{
    const HWND list = GetDlgItem(hwnd, IDC_HISTORY_LIST);
    const NamePattern pattern(TrimmedText(GetDlgItem(hwnd, IDC_HISTORY_FILTER)));
    dialog.shown.clear();
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    for (size_t i = 0; i < dialog.rows.size(); ++i) {
        Row& row = dialog.rows[i];
        if (!pattern.Empty() && std::ranges::none_of(row.texts, [&pattern](const std::wstring& text) {
                return pattern.Find(text).has_value();
            })) {
            continue;
        }
        LVITEMW item{};
        item.mask    = LVIF_TEXT;
        item.iItem   = static_cast<int>(dialog.shown.size());
        item.pszText = row.texts[kFile].data();
        ListView_InsertItem(list, &item);
        for (int column = kLine; column < kColumns; ++column) {
            ListView_SetItemText(list, item.iItem, column, row.texts[column].data());
        }
        dialog.shown.push_back(i);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    if (!dialog.shown.empty()) {
        const int row = std::clamp(selected, 0, static_cast<int>(dialog.shown.size()) - 1);
        ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, row, FALSE);
    }
    UpdateButtons(hwnd, dialog);
}

void OnInit(HWND hwnd, Dialog& dialog)
{
    const HWND list = GetDlgItem(hwnd, IDC_HISTORY_LIST);
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    constexpr std::pair<const wchar_t*, int> kHeadings[kColumns]{
        {L"File", 120}, {L"Line", 28}, {L"View", 32}, {L"Project", 70}, {L"Group", 70}, {L"Last there", 72}, {L"Folder", 300}};
    for (int i = 0; i < kColumns; ++i) {
        RECT width{0, 0, kHeadings[i].second, 0}; // in dialog units, so that it fits every DPI
        MapDialogRect(hwnd, &width);
        LVCOLUMNW column{};
        column.mask    = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        column.fmt     = i == kLine ? LVCFMT_RIGHT : LVCFMT_LEFT;
        column.cx      = width.right;
        column.pszText = const_cast<wchar_t*>(kHeadings[i].first);
        ListView_InsertColumn(list, i, &column);
    }
    AddClearButton(GetDlgItem(hwnd, IDC_HISTORY_FILTER));
    Fill(hwnd, dialog, 0);
    Theme::ApplyToDialog(hwnd);
    SetFocus(GetDlgItem(hwnd, IDC_HISTORY_FILTER));
}

void RemoveSelected(HWND hwnd, Dialog& dialog)
{
    const HWND list = GetDlgItem(hwnd, IDC_HISTORY_LIST);
    std::vector<Visited> visits;
    std::vector<size_t> rows;
    const int first = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    for (int item = first; item >= 0; item = ListView_GetNextItem(list, item, LVNI_SELECTED)) {
        rows.push_back(dialog.shown[static_cast<size_t>(item)]);
        visits.push_back(dialog.rows[rows.back()].visit);
    }
    if (visits.empty()) {
        return;
    }
    dialog.history.Remove(visits);
    for (auto row = rows.rbegin(); row != rows.rend(); ++row) {
        dialog.rows.erase(dialog.rows.begin() + static_cast<ptrdiff_t>(*row));
    }
    Fill(hwnd, dialog, first);
}

void Clear(HWND hwnd, Dialog& dialog)
{
    if (MessageBoxW(hwnd, L"Clear the list of all visited places?", L"CbprojEditor",
                    MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) {
        dialog.history.Clear();
        dialog.rows.clear();
        Fill(hwnd, dialog, 0);
    }
}

void Choose(HWND hwnd, Dialog& dialog)
{
    const HWND list = GetDlgItem(hwnd, IDC_HISTORY_LIST);
    if (ListView_GetSelectedCount(list) == 1) {
        const auto item = static_cast<size_t>(ListView_GetNextItem(list, -1, LVNI_SELECTED));
        dialog.chosen = dialog.rows[dialog.shown[item]].visit.place;
        EndDialog(hwnd, IDOK);
    }
}

/// While the filter has the focus, the dark style of Windows hardly shows what is selected.
bool MarkSelected(NMLVCUSTOMDRAW& draw)
{
    const HWND list = draw.nmcd.hdr.hwndFrom;
    if (!Theme::IsDark() || draw.nmcd.dwDrawStage != CDDS_ITEMPREPAINT || GetFocus() == list ||
        !ListView_GetItemState(list, static_cast<int>(draw.nmcd.dwItemSpec), LVIS_SELECTED)) {
        return false;
    }
    draw.nmcd.uItemState &= ~static_cast<UINT>(CDIS_SELECTED);
    draw.clrText   = Theme::Colors().text;
    draw.clrTextBk = Theme::Colors().selection;
    return true;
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
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case WM_NOTIFY: {
        const auto* header = reinterpret_cast<const NMHDR*>(lParam);
        if (!dialog || header->idFrom != IDC_HISTORY_LIST) {
            break;
        }
        if (header->code == NM_CUSTOMDRAW && MarkSelected(*reinterpret_cast<NMLVCUSTOMDRAW*>(lParam))) {
            SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, CDRF_NEWFONT);
            return TRUE;
        }
        if (LRESULT result = 0; header->code == NM_CUSTOMDRAW && Theme::DrawListView(lParam, result)) {
            SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, result);
            return TRUE;
        }
        if (header->code == LVN_ITEMCHANGED) {
            UpdateButtons(hwnd, *dialog);
        } else if (header->code == NM_DBLCLK) {
            Choose(hwnd, *dialog);
        } else if (header->code == LVN_KEYDOWN && reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey == VK_DELETE) {
            RemoveSelected(hwnd, *dialog);
        }
        break;
    }
    case WM_COMMAND:
        if (!dialog) {
            break;
        }
        switch (LOWORD(wParam)) {
        case IDC_HISTORY_FILTER:
            if (HIWORD(wParam) == EN_CHANGE) {
                Fill(hwnd, *dialog, 0);
            }
            return TRUE;
        case IDC_HISTORY_REMOVE:
            RemoveSelected(hwnd, *dialog);
            return TRUE;
        case IDC_HISTORY_CLEAR:
            Clear(hwnd, *dialog);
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

std::optional<Place> ShowHistory(HWND owner, NavigationHistory& history)
{
    Dialog dialog{history, {}, {}, std::nullopt};
    std::ranges::transform(history.List(), std::back_inserter(dialog.rows), MakeRow);
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_HISTORY), owner, DialogProc,
                    reinterpret_cast<LPARAM>(&dialog));
    return std::move(dialog.chosen);
}
