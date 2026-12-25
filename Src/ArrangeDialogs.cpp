#include "ArrangeDialogs.h"

#include <windowsx.h>
#include <commctrl.h>

#include <algorithm>
#include <numeric>

#include "Theme.h"
#include "resource.h"

namespace {

constexpr int kMinScale = 25; // as in C++Builder
constexpr int kMaxScale = 400;
constexpr int kMaxSize  = 32767;

INT_PTR Show(HWND owner, int id, DLGPROC proc, void* data)
{
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(id), owner, proc, reinterpret_cast<LPARAM>(data));
}

/// What all of these dialogs have in common. Returns whether the message is done.
bool Handle(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, INT_PTR& result)
{
    result = FALSE;
    switch (msg) {
    case WM_INITDIALOG:
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        return false;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        result = Theme::ColorText(wParam);
        return true;
    case WM_COMMAND:
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            result = TRUE;
            return true;
        }
        return false;
    default:
        return false;
    }
}

template <class T>
T& DataOf(HWND hwnd)
{
    return *reinterpret_cast<T*>(GetWindowLongPtrW(hwnd, DWLP_USER));
}

int Checked(HWND hwnd, int first, int last)
{
    for (int id = first; id <= last; ++id) {
        if (IsDlgButtonChecked(hwnd, id) == BST_CHECKED) {
            return id - first;
        }
    }
    return 0;
}

/// A number within the limits; otherwise a hint at the field, and nothing.
std::optional<int> NumberIn(HWND hwnd, int id, int minimum, int maximum)
{
    BOOL valid = FALSE;
    const UINT value = GetDlgItemInt(hwnd, id, &valid, FALSE);
    if (valid && value >= static_cast<UINT>(minimum) && value <= static_cast<UINT>(maximum)) {
        return static_cast<int>(value);
    }
    const HWND edit = GetDlgItem(hwnd, id);
    SetFocus(edit);
    Edit_SetSel(edit, 0, -1);
    const std::wstring text = L"Enter a number from " + std::to_wstring(minimum) + L" to " + std::to_wstring(maximum) + L".";
    EDITBALLOONTIP tip{sizeof(tip), L"", text.c_str(), TTI_NONE};
    Edit_ShowBalloonTip(edit, &tip);
    MessageBeep(MB_ICONWARNING);
    return std::nullopt;
}

INT_PTR CALLBACK AlignProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    INT_PTR result = FALSE;
    if (Handle(hwnd, msg, wParam, lParam, result)) {
        return result;
    }
    if (msg == WM_INITDIALOG) {
        CheckDlgButton(hwnd, IDC_ALIGN_X, BST_CHECKED);
        CheckDlgButton(hwnd, IDC_ALIGN_Y, BST_CHECKED);
        Theme::ApplyToDialog(hwnd);
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wParam) == IDOK) {
        DataOf<std::pair<form::Along, form::Along>>(hwnd) = {
            static_cast<form::Along>(Checked(hwnd, IDC_ALIGN_X, IDC_ALIGN_X_LAST)),
            static_cast<form::Along>(Checked(hwnd, IDC_ALIGN_Y, IDC_ALIGN_Y_LAST))};
        EndDialog(hwnd, IDOK);
        return TRUE;
    }
    return FALSE;
}

INT_PTR CALLBACK SizeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    INT_PTR result = FALSE;
    if (Handle(hwnd, msg, wParam, lParam, result)) {
        return result;
    }
    const auto enable = [hwnd] {
        for (const auto& [button, field] : {std::pair{IDC_SIZE_X_LAST, IDC_SIZE_WIDTH}, {IDC_SIZE_Y_LAST, IDC_SIZE_HEIGHT}}) {
            EnableWindow(GetDlgItem(hwnd, field), IsDlgButtonChecked(hwnd, button) == BST_CHECKED);
        }
    };
    if (msg == WM_INITDIALOG) {
        CheckDlgButton(hwnd, IDC_SIZE_X, BST_CHECKED);
        CheckDlgButton(hwnd, IDC_SIZE_Y, BST_CHECKED);
        for (const int field : {IDC_SIZE_WIDTH, IDC_SIZE_HEIGHT}) {
            SendDlgItemMessageW(hwnd, field, EM_SETLIMITTEXT, 5, 0);
        }
        enable();
        Theme::ApplyToDialog(hwnd);
        return TRUE;
    }
    if (msg != WM_COMMAND) {
        return FALSE;
    }
    const int id = LOWORD(wParam);
    if (id >= IDC_SIZE_X && id <= IDC_SIZE_Y_LAST && HIWORD(wParam) == BN_CLICKED) {
        enable();
        if (id == IDC_SIZE_X_LAST || id == IDC_SIZE_Y_LAST) {
            SetFocus(GetDlgItem(hwnd, id == IDC_SIZE_X_LAST ? IDC_SIZE_WIDTH : IDC_SIZE_HEIGHT));
        }
        return TRUE;
    }
    if (id == IDOK) {
        auto& [width, height] = DataOf<std::pair<form::Sizing, form::Sizing>>(hwnd);
        for (const auto& [sizing, first, last, field] : {std::tuple{&width, IDC_SIZE_X, IDC_SIZE_X_LAST, IDC_SIZE_WIDTH},
                                                         {&height, IDC_SIZE_Y, IDC_SIZE_Y_LAST, IDC_SIZE_HEIGHT}}) {
            sizing->how = static_cast<form::Resize>(Checked(hwnd, first, last));
            if (sizing->how == form::Resize::Value) {
                const std::optional<int> value = NumberIn(hwnd, field, 0, kMaxSize);
                if (!value) {
                    return TRUE;
                }
                sizing->value = *value;
            }
        }
        EndDialog(hwnd, IDOK);
        return TRUE;
    }
    return FALSE;
}

INT_PTR CALLBACK ScaleProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    INT_PTR result = FALSE;
    if (Handle(hwnd, msg, wParam, lParam, result)) {
        return result;
    }
    if (msg == WM_INITDIALOG) {
        SendDlgItemMessageW(hwnd, IDC_SCALE_FACTOR, EM_SETLIMITTEXT, 3, 0);
        SetDlgItemInt(hwnd, IDC_SCALE_FACTOR, 100, FALSE);
        Theme::ApplyToDialog(hwnd);
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wParam) == IDOK) {
        if (const std::optional<int> value = NumberIn(hwnd, IDC_SCALE_FACTOR, kMinScale, kMaxScale)) {
            DataOf<int>(hwnd) = *value;
            EndDialog(hwnd, IDOK);
        }
        return TRUE;
    }
    return FALSE;
}

struct Order {
    const std::wstring& title;
    const std::wstring& label;
    const std::vector<std::wstring>& lines;
    std::vector<size_t> places;
    UINT dragMessage = 0;
    int dragged = -1;
};

void MoveLine(HWND list, int from, int to)
{
    if (from < 0 || to < 0 || to >= ListBox_GetCount(list) || from == to) {
        return;
    }
    std::wstring text(static_cast<size_t>(ListBox_GetTextLen(list, from)), L'\0');
    ListBox_GetText(list, from, text.data());
    const LRESULT data = ListBox_GetItemData(list, from);
    ListBox_DeleteString(list, from);
    ListBox_InsertString(list, to, text.c_str());
    ListBox_SetItemData(list, to, data);
    ListBox_SetCurSel(list, to);
}

void EnableMoves(HWND hwnd)
{
    const HWND list    = GetDlgItem(hwnd, IDC_ORDER_LIST);
    const int selected = ListBox_GetCurSel(list);
    for (const auto& [id, possible] : {std::pair{IDC_ORDER_UP, selected > 0},
                                       {IDC_ORDER_DOWN, selected >= 0 && selected + 1 < ListBox_GetCount(list)}}) {
        const HWND button = GetDlgItem(hwnd, id);
        if (!possible && GetFocus() == button) {
            SetFocus(list);
        }
        EnableWindow(button, possible);
    }
}

/// The list itself would show the selected line white on white in dark mode.
void DrawLine(const DRAWITEMSTRUCT& draw)
{
    if (draw.itemID == static_cast<UINT>(-1)) {
        return;
    }
    const bool selected = draw.itemState & ODS_SELECTED;
    std::wstring text(static_cast<size_t>(ListBox_GetTextLen(draw.hwndItem, draw.itemID)), L'\0');
    ListBox_GetText(draw.hwndItem, draw.itemID, text.data());
    FillRect(draw.hDC, &draw.rcItem, Theme::Brush(selected ? Theme::Colors().selection : Theme::Colors().window));
    SetBkMode(draw.hDC, TRANSPARENT);
    SetTextColor(draw.hDC, selected && !Theme::IsDark() ? GetSysColor(COLOR_HIGHLIGHTTEXT) : Theme::Colors().text);
    RECT rect = draw.rcItem;
    InflateRect(&rect, -MulDiv(4, static_cast<int>(GetDpiForWindow(draw.hwndItem)), 96), 0);
    DrawTextW(draw.hDC, text.c_str(), -1, &rect, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
}

INT_PTR CALLBACK OrderProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    INT_PTR result = FALSE;
    if (Handle(hwnd, msg, wParam, lParam, result)) {
        return result;
    }
    const HWND list = GetDlgItem(hwnd, IDC_ORDER_LIST);
    if (msg == WM_INITDIALOG) {
        auto& order = *reinterpret_cast<Order*>(lParam);
        SetWindowTextW(hwnd, order.title.c_str());
        SetDlgItemTextW(hwnd, IDC_ORDER_LABEL, order.label.c_str());
        for (size_t i = 0; i < order.lines.size(); ++i) {
            ListBox_SetItemData(list, ListBox_AddString(list, order.lines[i].c_str()), i);
        }
        ListBox_SetItemHeight(list, 0, MulDiv(18, static_cast<int>(GetDpiForWindow(hwnd)), 96));
        ListBox_SetCurSel(list, 0);
        order.dragMessage = RegisterWindowMessageW(DRAGLISTMSGSTRING);
        MakeDragList(list);
        EnableMoves(hwnd);
        Theme::ApplyToDialog(hwnd);
        SetFocus(list);
        return FALSE; // the focus is set
    }
    if (msg == WM_DRAWITEM && wParam == IDC_ORDER_LIST) {
        DrawLine(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    }
    auto* order = reinterpret_cast<Order*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (order && msg == order->dragMessage) {
        const auto& drag = *reinterpret_cast<const DRAGLISTINFO*>(lParam);
        const int target = drag.uNotification == DL_CANCELDRAG ? -1 : LBItemFromPt(list, drag.ptCursor, TRUE);
        LRESULT answer = 0;
        switch (drag.uNotification) {
        case DL_BEGINDRAG:
            order->dragged = target;
            answer = target >= 0;
            break;
        case DL_DRAGGING:
            DrawInsert(hwnd, list, target);
            answer = target >= 0 ? DL_MOVECURSOR : DL_STOPCURSOR;
            break;
        case DL_DROPPED: // in front of the line under the mouse
            DrawInsert(hwnd, list, -1);
            MoveLine(list, order->dragged, target > order->dragged ? target - 1 : target);
            EnableMoves(hwnd);
            break;
        default:
            DrawInsert(hwnd, list, -1);
            break;
        }
        SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, answer);
        return TRUE;
    }
    if (msg != WM_COMMAND) {
        return FALSE;
    }
    switch (LOWORD(wParam)) {
    case IDC_ORDER_LIST:
        if (HIWORD(wParam) == LBN_SELCHANGE) {
            EnableMoves(hwnd);
        }
        return TRUE;
    case IDC_ORDER_UP:
    case IDC_ORDER_DOWN: {
        const int selected = ListBox_GetCurSel(list);
        MoveLine(list, selected, selected + (LOWORD(wParam) == IDC_ORDER_UP ? -1 : 1));
        EnableMoves(hwnd);
        return TRUE;
    }
    case IDOK:
        for (int i = 0; i < ListBox_GetCount(list); ++i) {
            order->places.push_back(static_cast<size_t>(ListBox_GetItemData(list, i)));
        }
        EndDialog(hwnd, IDOK);
        return TRUE;
    default:
        return FALSE;
    }
}

} // namespace

std::optional<std::pair<form::Along, form::Along>> AskAlignment(HWND owner)
{
    std::pair<form::Along, form::Along> answer{};
    return Show(owner, IDD_ALIGN, AlignProc, &answer) == IDOK ? std::optional(answer) : std::nullopt;
}

std::optional<std::pair<form::Sizing, form::Sizing>> AskSize(HWND owner)
{
    std::pair<form::Sizing, form::Sizing> answer;
    return Show(owner, IDD_SIZE, SizeProc, &answer) == IDOK ? std::optional(answer) : std::nullopt;
}

std::optional<int> AskScale(HWND owner)
{
    int answer = 100;
    return Show(owner, IDD_SCALE, ScaleProc, &answer) == IDOK ? std::optional(answer) : std::nullopt;
}

std::optional<std::vector<size_t>> AskOrder(HWND owner, const std::wstring& title, const std::wstring& label,
                                            const std::vector<std::wstring>& lines)
{
    Order order{title, label, lines, {}};
    return Show(owner, IDD_ORDER, OrderProc, &order) == IDOK ? std::optional(std::move(order.places)) : std::nullopt;
}
