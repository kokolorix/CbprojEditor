#include "StartDialog.h"

#include <algorithm>
#include <iterator>

#include "DialogText.h"
#include "StudioVariables.h"
#include "Theme.h"
#include "resource.h"

namespace {

constexpr int kFields = 3;

struct Dialog {
    const std::wstring& project;
    const StartOptions& options;
    const std::vector<StartValues>& all;
    const std::wstring& note;
    const StartValues& present;
    std::vector<StartValues> history; ///< What the list shows.
    StartEdit edit;
    StartValues own; ///< The present ones, or what was typed since; not what was selected in the list.
    bool filling = false; ///< The fields change by the program.
};

/// In the order of the fields.
const StartOption& OptionOf(const StartOptions& options, int field)
{
    return field == 0 ? options.parameters : field == 1 ? options.host : options.folder;
}

/// The variable of a field; empty if it cannot be changed here, also because a field above has the same.
std::wstring VariableOf(const StartOptions& options, int field)
{
    const std::wstring& name = OptionOf(options, field).variable;
    for (int above = 0; above < field; ++above) {
        if (!name.empty() && EqualNoCase(OptionOf(options, above).variable, name)) {
            return {};
        }
    }
    return name;
}

/// Values are one line.
std::wstring FieldText(HWND field)
{
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(field)), L'\0');
    GetWindowTextW(field, text.data(), static_cast<int>(text.size()) + 1);
    std::wstring line;
    for (const wchar_t c : text) {
        if (c == L'\n') {
            line += L' ';
        } else if (c != L'\r') {
            line += c;
        }
    }
    return line;
}

void SelectPresent(HWND hwnd, const Dialog& dialog)
{
    const auto found = std::ranges::find(dialog.history, dialog.edit.values);
    const bool known = found != dialog.history.end();
    SendDlgItemMessageW(hwnd, IDC_START_LIST, LB_SETCURSEL,
                        known ? static_cast<WPARAM>(found - dialog.history.begin()) : static_cast<WPARAM>(-1), 0);
    if (!known && GetFocus() == GetDlgItem(hwnd, IDC_START_REMOVE)) { // a disabled button would keep the focus
        SetFocus(GetDlgItem(hwnd, IDC_START_LIST));
    }
    EnableWindow(GetDlgItem(hwnd, IDC_START_REMOVE), known);
}

void FillList(HWND hwnd, const Dialog& dialog)
{
    const HWND list = GetDlgItem(hwnd, IDC_START_LIST);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (const StartValues& start : dialog.history) {
        SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(StartText(dialog.options, start, dialog.all).c_str()));
    }
    SelectPresent(hwnd, dialog);
}

void FillFields(HWND hwnd, Dialog& dialog)
{
    dialog.filling = true;
    for (int i = 0; i < kFields; ++i) {
        const std::wstring variable = VariableOf(dialog.options, i);
        const std::wstring* value   = variable.empty() ? nullptr : dialog.edit.values.Find(variable);
        SetDlgItemTextW(hwnd, IDC_START_VALUE + i, (value ? *value : OptionOf(dialog.options, i).text).c_str());
    }
    dialog.filling = false;
}

void OnInit(HWND hwnd, Dialog& dialog)
{
    SetWindowTextW(hwnd, (L"Start Parameters of " + dialog.project).c_str());
    constexpr const wchar_t* kNames[kFields]{L"&Parameters", L"&Host application", L"&Working directory"};
    for (int i = 0; i < kFields; ++i) {
        const std::wstring variable = VariableOf(dialog.options, i);
        const std::wstring& shared  = OptionOf(dialog.options, i).variable;
        const std::wstring origin   = !variable.empty() ? L" - " + variable
                                      : !shared.empty() ? L" - " + shared + L", see above"
                                      : OptionOf(dialog.options, i).text.empty()
                                          ? std::wstring(L" - not set in the project")
                                          : std::wstring(L" - set in the project itself, see Project > Options");
        SetDlgItemTextW(hwnd, IDC_START_LABEL + i, (kNames[i] + origin).c_str());
        SendDlgItemMessageW(hwnd, IDC_START_VALUE + i, EM_SETREADONLY, variable.empty(), 0);
        SendDlgItemMessageW(hwnd, IDC_START_VALUE + i, EM_SETLIMITTEXT, 32000, 0);
    }
    SetDlgItemTextW(hwnd, IDC_START_NOTE, dialog.note.c_str());
    FillFields(hwnd, dialog);
    Theme::ApplyToDialog(hwnd);
    FillList(hwnd, dialog);
    const HWND first = GetDlgItem(hwnd, IDC_START_VALUE);
    SendMessageW(first, EM_SETSEL, 0, -1);
    SetFocus(first);
}

void OnCommand(HWND hwnd, Dialog& dialog, int id, int code)
{
    const LRESULT selected = SendDlgItemMessageW(hwnd, IDC_START_LIST, LB_GETCURSEL, 0, 0);
    const bool valid = selected >= 0 && static_cast<size_t>(selected) < dialog.history.size();
    switch (id) {
    case IDC_START_LIST:
        if (code == LBN_SELCHANGE && valid) {
            dialog.edit.values = dialog.history[static_cast<size_t>(selected)];
            FillFields(hwnd, dialog);
            EnableWindow(GetDlgItem(hwnd, IDC_START_REMOVE), TRUE);
        } else if (code == LBN_DBLCLK && valid) {
            EndDialog(hwnd, IDOK);
        }
        break;
    case IDC_START_REMOVE:
        if (valid) { // OK must not set what was removed, so that the fields go back to the values before it was selected
            dialog.edit.removed.push_back(dialog.history[static_cast<size_t>(selected)]);
            dialog.history.erase(dialog.history.begin() + selected);
            dialog.edit.values = dialog.edit.removed.back() == dialog.own ? dialog.present : dialog.own;
            dialog.own         = dialog.edit.values;
            FillFields(hwnd, dialog);
            FillList(hwnd, dialog);
        }
        break;
    case IDOK:
    case IDCANCEL:
        EndDialog(hwnd, id);
        break;
    default:
        if (id >= IDC_START_VALUE && id < IDC_START_VALUE + kFields && code == EN_CHANGE && !dialog.filling) {
            const std::wstring variable = VariableOf(dialog.options, id - IDC_START_VALUE);
            for (auto& [name, value] : dialog.edit.values.variables) {
                if (EqualNoCase(name, variable)) {
                    value = FieldText(GetDlgItem(hwnd, id));
                }
            }
            dialog.own = dialog.edit.values;
            SelectPresent(hwnd, dialog);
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
    case WM_DRAWITEM:
        DrawListLine(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        return TRUE;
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

std::wstring Trimmed(const std::wstring& text)
{
    const size_t first = text.find_first_not_of(L" \t");
    return first == std::wstring::npos ? std::wstring() : text.substr(first, text.find_last_not_of(L" \t") - first + 1);
}

} // namespace

std::wstring StartText(const StartOptions& options, const StartValues& start, const std::vector<StartValues>& all)
{
    // One variable can refer to another, which had another value then as well.
    studio::Variables variables = *studio::Present();
    for (const auto& [name, value] : start.variables) {
        variables.insert_or_assign(name, value);
    }
    const std::wstring* parameters = start.Find(options.parameters.variable);
    std::wstring text = Trimmed(parameters ? studio::Resolve(*parameters, variables) : options.parameters.value);
    if (text.empty()) {
        text = L"(no parameters)";
    }
    for (const StartOption* option : {&options.host, &options.folder}) {
        const std::wstring* value = start.Find(option->variable);
        if (value && std::ranges::any_of(all, [&](const StartValues& other) {
                const std::wstring* its = other.Find(option->variable);
                return its && *its != *value;
            })) {
            const std::wstring resolved = Trimmed(studio::Resolve(*value, variables));
            text += L"  -  " + (resolved.empty() ? L"(none)" : resolved);
        }
    }
    return text;
}

std::optional<StartEdit> EditStart(HWND owner, const std::wstring& project, const StartOptions& options,
                                   const StartValues& present, const std::vector<StartValues>& history,
                                   const std::wstring& note)
{
    Dialog dialog{project, options, history, note, present, history, {present, {}}, present};
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_START), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.edit);
}
