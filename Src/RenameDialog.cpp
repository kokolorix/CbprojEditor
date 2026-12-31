#include "RenameDialog.h"

#include <commctrl.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <utility>

#include "ClaudeClient.h"
#include "ClaudeTasks.h"
#include "DialogText.h"
#include "Settings.h"
#include "TextFile.h"
#include "Theme.h"
#include "resource.h"

namespace {

using symbols::Reference;

constexpr UINT kFoundMessage  = WM_APP + 1;
constexpr UINT kAnswerMessage = WM_APP + 2;
constexpr wchar_t kTitle[]    = L"Rename";

struct Dialog {
    RenameCommand command;
    std::shared_ptr<const symbols::Snapshot> snapshot;
    symbols::Subject subject;
    ReferenceSearch search;
    claude::Client client;
    std::vector<ReferenceSearch::File> files;
    std::vector<std::pair<size_t, size_t>> places; ///< File and reference of each line of the list.
    bool filling = true; ///< The check marks change without the user.
    bool found = false;
    std::wstring told;   ///< Instead of the usual note.
    SIZE smallest{};
    std::vector<refactoring::FileChange> changes;
};

HWND Item(HWND hwnd, int id)
{
    return GetDlgItem(hwnd, id);
}

bool Uncertain(const Reference& reference)
{
    return !reference.certain || reference.kind == Reference::Kind::Text;
}

const wchar_t* KindOf(const Reference& reference)
{
    switch (reference.kind) {
    case Reference::Kind::Declaration:
        return L"Declaration";
    case Reference::Kind::Definition:
        return L"Definition";
    case Reference::Kind::Form:
        return reference.certain ? L"Form" : L"Form, uncertain";
    case Reference::Kind::Text:
        return L"Comment or string";
    default:
        return reference.certain ? L"Use" : L"Uncertain";
    }
}

void Update(HWND hwnd, Dialog& dialog)
{
    const HWND list = Item(hwnd, IDC_RENAME_PLACES);
    const std::wstring name = TrimmedText(Item(hwnd, IDC_RENAME_NAME));
    size_t checked = 0;
    size_t open = 0; // uncertain ones that stay
    size_t uncertain = 0;
    for (size_t i = 0; i < dialog.places.size(); ++i) {
        const auto [file, reference] = dialog.places[i];
        const bool doubtful = Uncertain(dialog.files[file].references[reference]);
        const bool on = ListView_GetCheckState(list, static_cast<int>(i)) != FALSE;
        checked += on ? 1 : 0;
        uncertain += doubtful ? 1 : 0;
        open += doubtful && !on ? 1 : 0;
    }
    const bool valid = IsIdentifier(name);
    const bool other = name != FromUtf8(dialog.subject.word);
    std::wstring note = dialog.told;
    if (!dialog.found) {
        note = L"Looking for the places ...";
    } else if (dialog.client.Running()) {
        note = L"Claude is looking at the uncertain places ...";
    } else if (!name.empty() && !valid) {
        note = L"This cannot be a name in C++.";
    } else if (const std::wstring warning =
                   valid && other ? refactoring::RenameWarning(*dialog.snapshot, dialog.subject, ToUtf8(name), dialog.command.read)
                                  : std::wstring();
               !warning.empty()) {
        note = warning;
    } else if (note.empty()) {
        note = std::format(L"{} of {} places get the new name.", checked, dialog.places.size());
        if (open > 0) {
            note += std::format(L" {} are not checked, as they may mean something else.", open);
        }
        if (!dialog.command.complete) {
            note += L" The files are still being read, so some places may be missing.";
        }
    }
    SetDlgItemTextW(hwnd, IDC_RENAME_NOTE, note.c_str());
    EnableWindow(Item(hwnd, IDOK), dialog.found && !dialog.client.Running() && valid && other && checked > 0);
    EnableWindow(Item(hwnd, IDC_RENAME_ASK), dialog.found && !dialog.client.Running() && valid && uncertain > 0);
}

void Fill(HWND hwnd, Dialog& dialog)
{
    const HWND list = Item(hwnd, IDC_RENAME_PLACES);
    dialog.filling = true;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    dialog.places.clear();
    for (size_t file = 0; file < dialog.files.size(); ++file) {
        const std::wstring name = dialog.files[file].path.filename().wstring();
        for (size_t i = 0; i < dialog.files[file].references.size(); ++i) {
            Reference& reference = dialog.files[file].references[i];
            const std::wstring place = std::format(L"{}:{}", name, reference.position.line + 1);
            LVITEMW item{};
            item.mask    = LVIF_TEXT;
            item.iItem   = static_cast<int>(dialog.places.size());
            item.pszText = const_cast<wchar_t*>(place.c_str());
            const int index = ListView_InsertItem(list, &item);
            ListView_SetItemText(list, index, 1, const_cast<wchar_t*>(KindOf(reference)));
            ListView_SetItemText(list, index, 2, reference.line.data());
            ListView_SetCheckState(list, index, !Uncertain(reference));
            dialog.places.emplace_back(file, i);
        }
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    dialog.filling = false;
}

void OnFound(HWND hwnd, Dialog& dialog, WPARAM run)
{
    if (dialog.search.Take(run, dialog.files)) {
        dialog.found = true;
        Fill(hwnd, dialog);
        Update(hwnd, dialog);
    }
}

void Ask(HWND hwnd, Dialog& dialog)
{
    if (!dialog.command.needKey(hwnd)) {
        return;
    }
    try {
        claude::Request request =
            claude::AskForChoice(dialog.subject, ToUtf8(TrimmedText(Item(hwnd, IDC_RENAME_NAME))), dialog.files, dialog.command.read);
        request.model = Settings::LoadClaudeModel();
        dialog.told.clear();
        dialog.client.Start(std::move(request), hwnd, kAnswerMessage);
    } catch (const std::wstring& reason) {
        dialog.told = reason;
    }
    Update(hwnd, dialog);
}

/// Checks the uncertain places that Claude has chosen, and only these.
void OnAnswer(HWND hwnd, Dialog& dialog, WPARAM run)
{
    claude::Answer answer;
    if (!dialog.client.Take(run, answer)) {
        return;
    }
    dialog.told = answer.error;
    if (answer.error.empty()) {
        try {
            const std::vector<size_t> chosen = claude::ReadChoice(answer.text);
            const HWND list = Item(hwnd, IDC_RENAME_PLACES);
            size_t uncertain = 0;
            size_t checked = 0;
            dialog.filling = true;
            for (size_t i = 0; i < dialog.places.size(); ++i) { // the numbers are those of the lines
                const auto [file, reference] = dialog.places[i];
                if (Uncertain(dialog.files[file].references[reference])) {
                    const bool on = std::ranges::find(chosen, i + 1) != chosen.end();
                    ListView_SetCheckState(list, static_cast<int>(i), on);
                    ++uncertain;
                    checked += on ? 1 : 0;
                }
            }
            dialog.filling = false;
            dialog.told = std::format(L"Claude has checked {} of the {} uncertain places.", checked, uncertain);
        } catch (const std::wstring& reason) {
            dialog.told = reason;
        }
    }
    Update(hwnd, dialog);
}

/// Returns whether the dialog can close.
bool Apply(HWND hwnd, Dialog& dialog)
{
    const HWND list = Item(hwnd, IDC_RENAME_PLACES);
    std::vector<ReferenceSearch::File> chosen;
    for (const ReferenceSearch::File& file : dialog.files) {
        chosen.push_back({file.path, file.project, {}});
    }
    for (size_t i = 0; i < dialog.places.size(); ++i) {
        if (ListView_GetCheckState(list, static_cast<int>(i))) {
            const auto [file, reference] = dialog.places[i];
            chosen[file].references.push_back(dialog.files[file].references[reference]);
        }
    }
    try {
        dialog.changes = refactoring::Rename(dialog.subject, ToUtf8(TrimmedText(Item(hwnd, IDC_RENAME_NAME))), chosen, dialog.command.read);
        return true;
    } catch (const std::wstring& reason) {
        MessageBoxW(hwnd, reason.c_str(), kTitle, MB_OK | MB_ICONERROR);
        return false;
    }
}

void Layout(HWND hwnd)
{
    RECT client{};
    GetClientRect(hwnd, &client);
    RECT units{8, 14, 4, 9}; // margin, height of a button, gap, height of a line, all in dialog units
    MapDialogRect(hwnd, &units);
    const int margin = units.left;
    const int button = units.top;
    const int gap    = units.right;
    const int line   = units.bottom;
    const int width  = std::max<int>(client.right - 2 * margin, 0);
    const int bottom = client.bottom - margin - button;
    const int note   = bottom - 2 * gap - 2 * line;
    const int name   = margin + line + gap;
    const int list   = name + button + 2 * gap;

    HDWP places = BeginDeferWindowPos(7);
    const auto place = [&](int id, int x, int y, int cx, int cy) {
        places = DeferWindowPos(places, Item(hwnd, id), nullptr, x, y, cx, std::max(cy, 0), SWP_NOZORDER | SWP_NOACTIVATE);
    };
    const auto widthOf = [hwnd](int id) {
        RECT rect{};
        GetWindowRect(Item(hwnd, id), &rect);
        return static_cast<int>(rect.right - rect.left);
    };
    place(IDC_RENAME_LABEL, margin, margin, width, line);
    place(IDC_RENAME_NAME, margin, name, width, button);
    place(IDC_RENAME_PLACES, margin, list, width, note - gap - list);
    place(IDC_RENAME_NOTE, margin, note, width, 2 * line);
    place(IDC_RENAME_ASK, margin, bottom, widthOf(IDC_RENAME_ASK), button);
    int x = margin + width;
    for (const int id : {IDCANCEL, IDOK}) {
        x -= widthOf(id);
        place(id, x, bottom, widthOf(id), button);
        x -= gap;
    }
    EndDeferWindowPos(places);
    // The code gets what the other columns leave.
    const HWND view = Item(hwnd, IDC_RENAME_PLACES);
    RECT inner{};
    GetWindowRect(view, &inner);
    const int scroll = GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(hwnd)) + 2 * GetSystemMetrics(SM_CXBORDER);
    const int used   = ListView_GetColumnWidth(view, 0) + ListView_GetColumnWidth(view, 1);
    ListView_SetColumnWidth(view, 2, std::max<int>(inner.right - inner.left - scroll - used, used));
    InvalidateRect(hwnd, nullptr, TRUE);
}

void OnInit(HWND hwnd, Dialog& dialog)
{
    dialog.subject  = dialog.command.search.subject;
    dialog.snapshot = dialog.command.search.snapshot;
    RECT rect{};
    GetWindowRect(hwnd, &rect);
    dialog.smallest = {(rect.right - rect.left) * 3 / 4, (rect.bottom - rect.top) / 2};
    SetDlgItemTextW(hwnd, IDC_RENAME_LABEL, (L"New name for " + FromUtf8(dialog.subject.label) + L":").c_str());
    SetDlgItemTextW(hwnd, IDC_RENAME_NAME, FromUtf8(dialog.subject.word).c_str());

    const HWND list = Item(hwnd, IDC_RENAME_PLACES);
    ListView_SetExtendedListViewStyle(list, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    const auto dpi = static_cast<int>(GetDpiForWindow(hwnd));
    for (const auto& [index, text, width] : {std::tuple{0, L"Place", 190}, {1, L"Kind", 120}, {2, L"Code", 400}}) {
        LVCOLUMNW column{};
        column.mask    = LVCF_TEXT | LVCF_WIDTH;
        column.pszText = const_cast<wchar_t*>(text);
        column.cx      = MulDiv(width, dpi, USER_DEFAULT_SCREEN_DPI);
        ListView_InsertColumn(list, index, &column);
    }
    Theme::ApplyToDialog(hwnd);
    Theme::ApplyToCheckBoxes(list);
    PlaceDialog(hwnd, Settings::LoadClaudeSize());
    Layout(hwnd);
    dialog.filling = false;
    dialog.search.Start(std::move(dialog.command.search), hwnd, kFoundMessage);
    Update(hwnd, dialog);
    SendDlgItemMessageW(hwnd, IDC_RENAME_NAME, EM_SETSEL, 0, -1);
    SetFocus(Item(hwnd, IDC_RENAME_NAME));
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
        return Theme::ColorText(wParam);
    case WM_SIZE:
        if (dialog && wParam != SIZE_MINIMIZED) {
            Layout(hwnd);
        }
        return TRUE;
    case WM_GETMINMAXINFO:
        if (dialog) {
            reinterpret_cast<MINMAXINFO*>(lParam)->ptMinTrackSize = {dialog->smallest.cx, dialog->smallest.cy};
        }
        return TRUE;
    case kFoundMessage:
        if (dialog) {
            OnFound(hwnd, *dialog, wParam);
        }
        return TRUE;
    case kAnswerMessage:
        if (dialog) {
            OnAnswer(hwnd, *dialog, wParam);
        }
        return TRUE;
    case WM_NOTIFY: {
        if (LRESULT result = 0; wParam == IDC_RENAME_PLACES && reinterpret_cast<const NMHDR*>(lParam)->code == NM_CUSTOMDRAW &&
                                Theme::DrawListView(lParam, result)) {
            SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, result);
            return TRUE;
        }
        const auto& change = *reinterpret_cast<const NMLISTVIEW*>(lParam);
        if (dialog && !dialog->filling && change.hdr.idFrom == IDC_RENAME_PLACES && change.hdr.code == LVN_ITEMCHANGED &&
            ((change.uNewState ^ change.uOldState) & LVIS_STATEIMAGEMASK) != 0) {
            dialog->told.clear();
            Update(hwnd, *dialog);
        }
        return FALSE;
    }
    case WM_COMMAND:
        if (!dialog) {
            return TRUE;
        }
        if (LOWORD(wParam) == IDC_RENAME_NAME && HIWORD(wParam) == EN_CHANGE && !dialog->filling) {
            dialog->told.clear();
            Update(hwnd, *dialog);
        } else if (LOWORD(wParam) == IDC_RENAME_ASK) {
            Ask(hwnd, *dialog);
        } else if (LOWORD(wParam) == IDCANCEL || (LOWORD(wParam) == IDOK && Apply(hwnd, *dialog))) {
            dialog->client.Cancel();
            dialog->search.Cancel();
            Settings::SaveClaudeSize(SizeOfDialog(hwnd));
            EndDialog(hwnd, LOWORD(wParam));
        }
        return TRUE;
    default:
        return FALSE;
    }
}

} // namespace

std::optional<std::vector<refactoring::FileChange>> AskForName(HWND owner, RenameCommand command)
{
    Dialog dialog;
    dialog.command = std::move(command);
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_RENAME), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.changes);
}
