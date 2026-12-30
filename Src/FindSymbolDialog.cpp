#include "FindSymbolDialog.h"

#include <commctrl.h>

#include <algorithm>
#include <array>
#include <format>
#include <memory>
#include <unordered_set>
#include <utility>
#include <vector>

#include "ClearButton.h"
#include "DialogText.h"
#include "Icons.h"
#include "NamePattern.h"
#include "SymbolList.h"
#include "TextFile.h"
#include "Theme.h"
#include "resource.h"

namespace {

using symbols::Listed;
using Kind = symbols::Symbol::Kind;
using Rank = symbols::Pattern::Rank;

constexpr UINT_PTR kIndexTimer = 1;
constexpr UINT kIndexDelay     = 500; // ms between two looks at the index

enum Column { kSymbol, kDefinition, kFile, kLine, kColumns };

struct Dialog {
    const symbols::Index& index;
    const symbols::Unsaved& unsaved;
    const std::wstring& text;
    SymbolOptions& options;

    std::shared_ptr<const symbols::Snapshot> snapshot; ///< Keeps the symbols.
    std::vector<Listed> all;   ///< By name.
    std::vector<Listed> shown; ///< The rows of the list.
    std::optional<symbols::Target> chosen;
    bool references = false;   ///< Are wanted, not the symbol itself.
};

/// By the name with its scope, without regard to the case.
void Sort(std::vector<Listed>& list)
{
    struct Key {
        std::wstring name;
        size_t place;
    };
    std::vector<Key> keys;
    keys.reserve(list.size());
    for (size_t i = 0; i < list.size(); ++i) {
        keys.push_back({ToLower(FromUtf8(list[i].symbol->Full())), i});
    }
    std::ranges::sort(keys, [&list](const Key& a, const Key& b) {
        if (const int order = a.name.compare(b.name); order != 0) {
            return order < 0;
        }
        const Listed& left  = list[a.place];
        const Listed& right = list[b.place];
        return left.file != right.file ? left.file->path < right.file->path : left.symbol->at < right.symbol->at;
    });
    std::vector<Listed> sorted;
    sorted.reserve(list.size());
    for (const Key& key : keys) {
        sorted.push_back(list[key.place]);
    }
    list = std::move(sorted);
}

/// Takes the symbols of all files that the options ask for.
void Read(Dialog& dialog)
{
    dialog.shown.clear();
    dialog.snapshot = dialog.index.Get();
    std::vector<std::shared_ptr<const symbols::FileSymbols>> files;
    std::unordered_set<std::wstring> replaced;
    for (const auto& file : dialog.unsaved) {
        std::wstring key = symbols::KeyOf(file->path);
        const symbols::Snapshot::File* known = dialog.snapshot->FindFile(file->path);
        if (!dialog.options.projects || !known || !known->projects.empty()) {
            files.push_back(file);
        }
        replaced.insert(std::move(key));
    }
    for (const auto& [key, file] : dialog.snapshot->Files()) {
        if (file.symbols && (!dialog.options.projects || !file.projects.empty()) && !replaced.contains(key)) {
            files.push_back(file.symbols);
        }
    }
    dialog.all = symbols::List(files);
    Sort(dialog.all);
}

/// The best ones first, otherwise by name.
std::vector<Listed> Matches(const Dialog& dialog, const symbols::Pattern& pattern)
{
    std::array<std::vector<Listed>, static_cast<size_t>(Rank::None)> ranks;
    for (const Listed& listed : dialog.all) {
        const Kind kind = listed.symbol->kind;
        if (dialog.options.classes && kind != Kind::Class && kind != Kind::Enum && kind != Kind::Type) {
            continue;
        }
        const Rank rank = pattern.Empty() ? Rank::Exact : pattern.Match(*listed.symbol);
        if (rank != Rank::None) {
            ranks[static_cast<size_t>(rank)].push_back(listed);
        }
    }
    std::vector<Listed> result = std::move(ranks.front());
    for (size_t i = 1; i < ranks.size(); ++i) {
        result.insert(result.end(), ranks[i].begin(), ranks[i].end());
    }
    return result;
}

void Fill(HWND hwnd, Dialog& dialog)
{
    const HWND list = GetDlgItem(hwnd, IDC_SYMBOLS_LIST);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_SetItemCountEx(list, 0, 0); // the rows that it may ask for go now
    dialog.shown = Matches(dialog, symbols::Pattern(ToUtf8(TrimmedText(GetDlgItem(hwnd, IDC_SYMBOLS_NAME))),
                                                    dialog.options.fuzzy));
    ListView_SetItemCountEx(list, static_cast<int>(dialog.shown.size()), 0);
    ListView_SetItemState(list, -1, 0, LVIS_SELECTED);
    if (!dialog.shown.empty()) {
        ListView_SetItemState(list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, 0, FALSE);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    EnableWindow(GetDlgItem(hwnd, IDOK), !dialog.shown.empty());
    EnableWindow(GetDlgItem(hwnd, IDC_SYMBOLS_REFERENCES), !dialog.shown.empty());
    SetWindowTextW(hwnd, std::format(L"Find Symbol [{} of {}]{}", dialog.shown.size(), dialog.all.size(),
                                     dialog.index.Busy() ? L" - still reading files" : L"")
                             .c_str());
}

/// The keys that move the selection in the list work in the field as well.
LRESULT CALLBACK NameProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR)
{
    switch (msg) {
    case WM_KEYDOWN:
        if (wParam == VK_UP || wParam == VK_DOWN || wParam == VK_PRIOR || wParam == VK_NEXT) {
            return SendDlgItemMessageW(GetParent(hwnd), IDC_SYMBOLS_LIST, msg, wParam, lParam);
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
    const HWND list = GetDlgItem(hwnd, IDC_SYMBOLS_LIST);
    const int dpi   = static_cast<int>(GetDpiForWindow(hwnd));
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    ListView_SetImageList(list, CreateIcons(MulDiv(16, dpi, USER_DEFAULT_SCREEN_DPI), Theme::IsDark()), LVSIL_SMALL);
    RECT client{};
    GetClientRect(list, &client);
    const auto units = [hwnd](int width) { // so that it fits every DPI
        RECT rect{0, 0, width, 0};
        MapDialogRect(hwnd, &rect);
        return static_cast<int>(rect.right);
    };
    const int line = units(28);
    const int file = units(90);
    const int name = units(150);
    const int rest = client.right - GetSystemMetricsForDpi(SM_CXVSCROLL, static_cast<UINT>(dpi)) - line - file - name;
    const std::pair<const wchar_t*, int> headings[kColumns]{
        {L"Symbol", name}, {L"Definition", std::max(rest, name)}, {L"File", file}, {L"Line", line}};
    for (int i = 0; i < kColumns; ++i) {
        LVCOLUMNW column{};
        column.mask    = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        column.fmt     = i == kLine ? LVCFMT_RIGHT : LVCFMT_LEFT;
        column.cx      = headings[i].second;
        column.pszText = const_cast<wchar_t*>(headings[i].first);
        ListView_InsertColumn(list, i, &column);
    }
    CheckDlgButton(hwnd, IDC_SYMBOLS_PROJECTS, dialog.options.projects ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(hwnd, IDC_SYMBOLS_FUZZY, dialog.options.fuzzy ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(hwnd, IDC_SYMBOLS_CLASSES, dialog.options.classes ? BST_CHECKED : BST_UNCHECKED);

    const HWND field = GetDlgItem(hwnd, IDC_SYMBOLS_NAME);
    SetWindowSubclass(field, NameProc, 0, 0);
    AddClearButton(field);
    SendMessageW(field, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Name or Class::Name, * and ? are wildcards"));
    Read(dialog);
    SetWindowTextW(field, dialog.text.c_str());
    SendMessageW(field, EM_SETSEL, 0, -1);
    Theme::ApplyToDialog(hwnd);
    Fill(hwnd, dialog);
    SetTimer(hwnd, kIndexTimer, kIndexDelay, nullptr);
    SetFocus(field);
}

/// Takes over what the index has read in the meantime. The selection stays.
void Refresh(HWND hwnd, Dialog& dialog)
{
    if (dialog.index.Get() == dialog.snapshot) {
        if (!dialog.index.Busy()) {
            wchar_t title[200]{};
            GetWindowTextW(hwnd, title, ARRAYSIZE(title));
            if (std::wstring_view(title).find(L']') + 1 < std::wstring_view(title).size()) { // "still reading"
                *(wcschr(title, L']') + 1) = L'\0';
                SetWindowTextW(hwnd, title);
            }
        }
        return;
    }
    const HWND list = GetDlgItem(hwnd, IDC_SYMBOLS_LIST);
    const int row   = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    std::string label;
    std::filesystem::path path;
    if (row > 0 && static_cast<size_t>(row) < dialog.shown.size()) {
        label = dialog.shown[static_cast<size_t>(row)].symbol->Label();
        path  = dialog.shown[static_cast<size_t>(row)].file->path;
    }
    const std::shared_ptr<const symbols::Snapshot> before = dialog.snapshot; // until the list has the new rows
    Read(dialog);
    Fill(hwnd, dialog);
    if (label.empty()) {
        return;
    }
    const auto found = std::ranges::find_if(dialog.shown, [&](const Listed& listed) {
        return listed.symbol->Label() == label && listed.file->path == path;
    });
    if (found != dialog.shown.end()) {
        const int place = static_cast<int>(found - dialog.shown.begin());
        ListView_SetItemState(list, place, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, place, FALSE);
    }
}

void Choose(HWND hwnd, Dialog& dialog)
{
    const int row = ListView_GetNextItem(GetDlgItem(hwnd, IDC_SYMBOLS_LIST), -1, LVNI_SELECTED);
    if (row < 0 || static_cast<size_t>(row) >= dialog.shown.size()) {
        MessageBeep(MB_ICONWARNING);
        return;
    }
    const Listed& listed = dialog.shown[static_cast<size_t>(row)];
    dialog.chosen = symbols::Target{listed.file->path, listed.symbol->position, listed.symbol->Label(),
                                    listed.symbol->definition};
    EndDialog(hwnd, IDOK);
}

std::wstring CellText(const Listed& listed, int column)
{
    switch (column) {
    case kSymbol:
        return FromUtf8(listed.symbol->Full());
    case kDefinition:
        return FromUtf8(symbols::Declaration(*listed.symbol));
    case kFile:
        return listed.file->path.filename().wstring();
    case kLine:
        return std::to_wstring(listed.symbol->position.line + 1);
    default:
        return {};
    }
}

/// While the field has the focus, the dark style of Windows hardly shows what is selected.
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

bool OnListNotify(HWND hwnd, Dialog& dialog, LPARAM lParam)
{
    const auto* header = reinterpret_cast<const NMHDR*>(lParam);
    switch (header->code) {
    case NM_CUSTOMDRAW: {
        LRESULT result = CDRF_NEWFONT;
        if (MarkSelected(*reinterpret_cast<NMLVCUSTOMDRAW*>(lParam)) || Theme::DrawListView(lParam, result)) {
            SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, result);
            return true;
        }
        return false;
    }
    case LVN_GETDISPINFOW: {
        LVITEMW& item = reinterpret_cast<NMLVDISPINFOW*>(lParam)->item;
        if (item.iItem < 0 || static_cast<size_t>(item.iItem) >= dialog.shown.size()) {
            return true;
        }
        const Listed& listed = dialog.shown[static_cast<size_t>(item.iItem)];
        if (item.mask & LVIF_TEXT && item.cchTextMax > 0) {
            lstrcpynW(item.pszText, CellText(listed, item.iSubItem).c_str(), item.cchTextMax);
        }
        if (item.mask & LVIF_IMAGE) {
            item.iImage = static_cast<int>(symbols::IconOf(*listed.symbol));
        }
        return true;
    }
    case NM_DBLCLK:
        if (reinterpret_cast<const NMITEMACTIVATE*>(lParam)->iItem >= 0) {
            Choose(hwnd, dialog);
        }
        return true;
    default:
        return false;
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
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case WM_TIMER:
        if (dialog && wParam == kIndexTimer) {
            Refresh(hwnd, *dialog);
        }
        return TRUE;
    case WM_NOTIFY:
        return dialog && reinterpret_cast<const NMHDR*>(lParam)->idFrom == IDC_SYMBOLS_LIST &&
               OnListNotify(hwnd, *dialog, lParam);
    case WM_COMMAND:
        if (!dialog) {
            break;
        }
        switch (LOWORD(wParam)) {
        case IDC_SYMBOLS_NAME:
            if (HIWORD(wParam) == EN_CHANGE && dialog->snapshot) {
                Fill(hwnd, *dialog);
            }
            return TRUE;
        case IDC_SYMBOLS_PROJECTS:
        case IDC_SYMBOLS_FUZZY:
        case IDC_SYMBOLS_CLASSES: {
            const bool projects = std::exchange(dialog->options.projects,
                                                IsDlgButtonChecked(hwnd, IDC_SYMBOLS_PROJECTS) == BST_CHECKED);
            dialog->options.fuzzy   = IsDlgButtonChecked(hwnd, IDC_SYMBOLS_FUZZY) == BST_CHECKED;
            dialog->options.classes = IsDlgButtonChecked(hwnd, IDC_SYMBOLS_CLASSES) == BST_CHECKED;
            if (projects != dialog->options.projects) {
                Read(*dialog);
            }
            Fill(hwnd, *dialog);
            SetFocus(GetDlgItem(hwnd, IDC_SYMBOLS_NAME));
            return TRUE;
        }
        case IDC_SYMBOLS_REFERENCES:
            dialog->references = true;
            Choose(hwnd, *dialog);
            return TRUE;
        case IDOK:
            dialog->references = false;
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

std::optional<symbols::Target> ShowFindSymbol(HWND owner, const symbols::Index& index, const symbols::Unsaved& unsaved,
                                              const std::wstring& text, SymbolOptions& options,
                                              bool& references)
{
    Dialog dialog{index, unsaved, text, options, nullptr, {}, {}, std::nullopt, false};
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_SYMBOLS), owner, DialogProc,
                    reinterpret_cast<LPARAM>(&dialog));
    references = dialog.references;
    return std::move(dialog.chosen);
}
