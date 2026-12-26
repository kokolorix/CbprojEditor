#include "ScriptDialog.h"

#include <commctrl.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <utility>

#include "ScriptRun.h"
#include "Settings.h"
#include "TextFile.h"
#include "Theme.h"
#include "resource.h"

#pragma comment(lib, "comctl32.lib")

namespace {

constexpr UINT kRunNews         = WM_APP + 1;
constexpr size_t kMaxExample    = 60;              // characters of a value in the menu with the placeholders
constexpr size_t kMaxOutput     = 4 * 1024 * 1024; // bytes; nobody reads more
constexpr int kPointSize        = 10;
constexpr int kTextShare        = 55; // percent of the height; the rest is for the result

struct Dialog {
    const Script& script;
    std::wstring text; ///< At the end.
    Sci editor;
    Sci result;
    SIZE smallest{};
    ScriptRun run;
    bool running = false;
    bool stopped = false;      ///< By the user.
    std::string rest;          ///< Of the output, a line that is not complete yet.
    size_t written = 0;        ///< Bytes of the output.
    std::chrono::steady_clock::time_point start;
};

HWND Item(HWND hwnd, int id)
{
    return GetDlgItem(hwnd, id);
}

void SetText(const Sci& sci, const std::wstring& text)
{
    sci(SCI_SETTEXT, 0, ToUtf8(text).c_str());
}

std::wstring TextOf(const Sci& sci)
{
    std::string text(static_cast<size_t>(sci(SCI_GETLENGTH)), '\0');
    sci(SCI_GETTEXT, text.size(), text.data());
    std::wstring result = FromUtf8(text);
    std::erase(result, L'\r');
    result.erase(result.find_last_not_of(L" \t\n") + 1);
    return result;
}

void ShowLineNumbers(const Sci& sci)
{
    const std::string digits = "_" + std::to_string(std::max<sptr_t>(sci(SCI_GETLINECOUNT), 10));
    sci(SCI_SETMARGINWIDTHN, 0, sci(SCI_TEXTWIDTH, STYLE_LINENUMBER, digits.c_str()));
}

// --- Result ---

void SetState(HWND hwnd, const std::wstring& text)
{
    SetDlgItemTextW(hwnd, IDC_SCRIPT_STATE, text.c_str());
}

void ShowResult(Dialog& dialog, Language language, const std::wstring& text)
{
    dialog.result(SCI_SETREADONLY, 0);
    ApplyLanguage(dialog.result, language, kPointSize);
    SetText(dialog.result, text);
    dialog.result(SCI_SETREADONLY, 1);
    dialog.result(SCI_SETSCROLLWIDTH, 1); // it grows with what is shown
    ShowLineNumbers(dialog.result);
}

void Append(Dialog& dialog, const std::wstring& text)
{
    const Sci& sci = dialog.result;
    const std::string bytes = ToUtf8(text);
    sci(SCI_SETREADONLY, 0);
    sci(SCI_APPENDTEXT, bytes.size(), bytes.data());
    sci(SCI_SETREADONLY, 1);
    ShowLineNumbers(sci);
    sci(SCI_SCROLLTOEND);
}

void EnableButtons(HWND hwnd, const Dialog& dialog)
{
    for (const auto& [id, possible] : {std::pair{IDC_SCRIPT_STOP, dialog.running},
                                       {IDC_SCRIPT_RUN, !dialog.running},
                                       {IDC_SCRIPT_RESOLVE, !dialog.running}}) {
        if (!possible && GetFocus() == Item(hwnd, id)) {
            SetFocus(Item(hwnd, IDC_SCRIPT_TEXT));
        }
        EnableWindow(Item(hwnd, id), possible);
    }
}

void Resolve(HWND hwnd, Dialog& dialog)
{
    if (dialog.running) {
        return;
    }
    try {
        ShowResult(dialog, dialog.script.language, dialog.script.resolve(TextOf(dialog.editor)));
        SetState(hwnd, L"Resolved:");
    } catch (const std::wstring& reason) {
        ShowResult(dialog, Language::None, reason);
        SetState(hwnd, L"Cannot be resolved:");
    }
}

void Run(HWND hwnd, Dialog& dialog)
{
    if (dialog.running) {
        return;
    }
    std::wstring error;
    try {
        const tools::Call call = dialog.script.prepare(TextOf(dialog.editor));
        ShowResult(dialog, Language::None, {});
        dialog.rest.clear();
        dialog.written = 0;
        dialog.stopped = false;
        dialog.start   = std::chrono::steady_clock::now();
        error = dialog.run.Start(call, hwnd, kRunNews);
        if (error.empty()) {
            dialog.running = true;
            SetState(hwnd, L"Running in " + (call.folder.empty() ? std::wstring(L"the current folder") : call.folder) + L" ...");
        }
    } catch (const std::wstring& reason) {
        error = reason;
    }
    if (!error.empty()) {
        ShowResult(dialog, Language::None, error);
        SetState(hwnd, L"Cannot be started:");
    }
    EnableButtons(hwnd, dialog);
}

/// UTF-8 if it is that, otherwise the code page of consoles.
std::wstring Decode(const std::string& bytes)
{
    if (IsUtf8(bytes)) {
        return FromUtf8(bytes);
    }
    const UINT codePage = GetOEMCP();
    const auto size = static_cast<int>(bytes.size());
    std::wstring text(static_cast<size_t>(MultiByteToWideChar(codePage, 0, bytes.data(), size, nullptr, 0)), L'\0');
    MultiByteToWideChar(codePage, 0, bytes.data(), size, text.data(), static_cast<int>(text.size()));
    return text;
}

void OnRunNews(HWND hwnd, Dialog& dialog)
{
    const ScriptRun::News news = dialog.run.Take();
    if (!dialog.running) {
        return;
    }
    if (dialog.written <= kMaxOutput) {
        dialog.rest += news.output;
        dialog.written += news.output.size();
        std::wstring text;
        // By lines, as each program that the script calls may have its own encoding.
        for (size_t end = 0; !dialog.rest.empty(); dialog.rest.erase(0, end)) {
            end = dialog.rest.find('\n');
            if (end == std::string::npos && !news.exitCode) {
                break;
            }
            end = end == std::string::npos ? dialog.rest.size() : end + 1;
            text += Decode(dialog.rest.substr(0, end));
        }
        std::erase(text, L'\r');
        if (dialog.written > kMaxOutput) {
            text += L"\n(There is more output, which is not shown.)\n";
        }
        if (!text.empty()) {
            Append(dialog, text);
        }
    }
    if (news.exitCode) {
        dialog.running = false;
        const std::chrono::duration<double> time = std::chrono::steady_clock::now() - dialog.start;
        SetState(hwnd, dialog.stopped ? std::format(L"Stopped after {:.1f} s:", time.count())
                                      : std::format(L"Ended with exit code {} after {:.1f} s:",
                                                    static_cast<int>(*news.exitCode), time.count()));
        EnableButtons(hwnd, dialog);
    }
}

// --- Window ---

/// The text and its result share what the lines with buttons leave.
void Layout(HWND hwnd)
{
    RECT client{};
    GetClientRect(hwnd, &client);
    RECT units{8, 14, 4, 11}; // margin, height of a button, gap, height of a line, all in dialog units
    MapDialogRect(hwnd, &units);
    const int margin = units.left;
    const int button = units.top;
    const int gap    = units.right;
    const int line   = units.bottom;
    const int width  = std::max<int>(client.right - 2 * margin, 0);
    const int top    = margin + button + gap;
    const int bottom = client.bottom - margin - button;
    const int free   = std::max(bottom - 2 * gap - line - gap - top, 0);
    const int text   = free * kTextShare / 100;

    HDWP places = BeginDeferWindowPos(9);
    const auto place = [&](int id, int x, int y, int cx, int cy) {
        places = DeferWindowPos(places, Item(hwnd, id), nullptr, x, y, cx, cy, SWP_NOZORDER | SWP_NOACTIVATE);
    };
    const auto widthOf = [hwnd](int id) {
        RECT rect{};
        GetWindowRect(Item(hwnd, id), &rect);
        return static_cast<int>(rect.right - rect.left);
    };
    place(IDC_SCRIPT_INSERT, margin, margin, widthOf(IDC_SCRIPT_INSERT), button);
    const int note = margin + widthOf(IDC_SCRIPT_INSERT) + 2 * gap;
    place(IDC_SCRIPT_NOTE, note, margin + (button - line) / 2, std::max(margin + width - note, 0), line);
    place(IDC_SCRIPT_TEXT, margin, top, width, text);
    place(IDC_SCRIPT_STATE, margin, top + text + gap, width, line);
    place(IDC_SCRIPT_RESULT, margin, top + text + gap + line + gap, width, free - text);
    int x = margin;
    for (const int id : {IDC_SCRIPT_RESOLVE, IDC_SCRIPT_RUN, IDC_SCRIPT_STOP}) {
        place(id, x, bottom, widthOf(id), button);
        x += widthOf(id) + gap;
    }
    x = margin + width;
    for (const int id : {IDCANCEL, IDOK}) {
        x -= widthOf(id);
        place(id, x, bottom, widthOf(id), button);
        x -= gap;
    }
    EndDeferWindowPos(places);
    InvalidateRect(hwnd, nullptr, TRUE);
}

/// As large as the last time, over the middle of the owner.
void Place(HWND hwnd)
{
    const auto dpi = static_cast<int>(GetDpiForWindow(hwnd));
    SIZE size = Settings::LoadScriptSize();
    RECT own{};
    GetWindowRect(hwnd, &own);
    size = {size.cx ? MulDiv(size.cx, dpi, USER_DEFAULT_SCREEN_DPI) : own.right - own.left,
            size.cy ? MulDiv(size.cy, dpi, USER_DEFAULT_SCREEN_DPI) : own.bottom - own.top};
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(MonitorFromWindow(GetParent(hwnd), MONITOR_DEFAULTTONEAREST), &info);
    const RECT& work = info.rcWork;
    RECT owner = work;
    GetWindowRect(GetParent(hwnd), &owner);
    size.cx = std::min(size.cx, work.right - work.left);
    size.cy = std::min(size.cy, work.bottom - work.top);
    const LONG x = std::clamp((owner.left + owner.right - size.cx) / 2, work.left, work.right - size.cx);
    const LONG y = std::clamp((owner.top + owner.bottom - size.cy) / 2, work.top, work.bottom - size.cy);
    SetWindowPos(hwnd, nullptr, x, y, size.cx, size.cy, SWP_NOZORDER | SWP_NOACTIVATE);
}

void RememberSize(HWND hwnd)
{
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    if (GetWindowPlacement(hwnd, &placement)) {
        const RECT& rect = placement.rcNormalPosition;
        const auto dpi = static_cast<int>(GetDpiForWindow(hwnd));
        Settings::SaveScriptSize({MulDiv(rect.right - rect.left, USER_DEFAULT_SCREEN_DPI, dpi),
                                  MulDiv(rect.bottom - rect.top, USER_DEFAULT_SCREEN_DPI, dpi)});
    }
}

/// Scintilla takes all keys, among them those that a dialog has for itself.
LRESULT CALLBACK EditorProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR)
{
    const HWND parent = GetParent(hwnd);
    if (msg == WM_KEYDOWN) {
        const bool ctrl  = GetKeyState(VK_CONTROL) < 0;
        const bool shift = GetKeyState(VK_SHIFT) < 0;
        const int command = wParam == VK_ESCAPE            ? IDCANCEL
                            : wParam == VK_F5              ? IDC_SCRIPT_RUN
                            : wParam == VK_F6              ? IDC_SCRIPT_RESOLVE
                            : ctrl && wParam == VK_RETURN  ? IDOK
                                                           : 0;
        if (command != 0) {
            PostMessageW(parent, WM_COMMAND, static_cast<WPARAM>(command), 0);
            return 0;
        }
        if (wParam == VK_TAB && (ctrl || GetDlgCtrlID(hwnd) == IDC_SCRIPT_RESULT)) {
            SendMessageW(parent, WM_NEXTDLGCTL, shift, FALSE);
            return 0;
        }
    } else if (msg == WM_CHAR && (wParam == VK_ESCAPE || (wParam == L'\n' && GetKeyState(VK_CONTROL) < 0))) {
        return 0;
    } else if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, EditorProc, id);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void OnInit(HWND hwnd, Dialog& dialog)
{
    const Script& script = dialog.script;
    SetWindowTextW(hwnd, script.title.c_str());
    RECT rect{};
    GetWindowRect(hwnd, &rect);
    dialog.smallest = {(rect.right - rect.left) * 3 / 4, (rect.bottom - rect.top) / 2};
    for (const int id : {IDC_SCRIPT_TEXT, IDC_SCRIPT_RESULT}) {
        const Sci sci(Item(hwnd, id));
        ConfigureEditor(sci, kPointSize);
        sci(SCI_USEPOPUP, SC_POPUP_ALL);
        sci(SCI_SETEOLMODE, SC_EOL_LF);
        sci(SCI_SETTABWIDTH, 4);
        sci(SCI_SETUSETABS, 0);
        SetWindowSubclass(Item(hwnd, id), EditorProc, 0, 0);
    }
    dialog.editor = Sci(Item(hwnd, IDC_SCRIPT_TEXT));
    dialog.result = Sci(Item(hwnd, IDC_SCRIPT_RESULT));

    const Sci& editor = dialog.editor;
    for (const auto& [key, command] : {std::pair{'Z' | SCMOD_CTRL << 16, SCI_UNDO}, // here nothing else undoes it
                                       {'Y' | SCMOD_CTRL << 16, SCI_REDO},
                                       {'Z' | (SCMOD_CTRL | SCMOD_SHIFT) << 16, SCI_REDO}}) {
        editor(SCI_ASSIGNCMDKEY, static_cast<uptr_t>(key), command);
    }
    ApplyLanguage(editor, script.language, kPointSize);
    editor(SCI_SETREADONLY, 0);
    SetText(editor, script.text);
    editor(SCI_EMPTYUNDOBUFFER);
    editor(SCI_SETSCROLLWIDTH, 1); // it grows with the text
    editor(SCI_SETSAVEPOINT);
    ShowLineNumbers(editor);

    Theme::ApplyToDialog(hwnd);
    Place(hwnd);
    Layout(hwnd);
    EnableButtons(hwnd, dialog);
    Resolve(hwnd, dialog);
    SetFocus(Item(hwnd, IDC_SCRIPT_TEXT));
}

void OnCommand(HWND hwnd, Dialog& dialog, int id)
{
    switch (id) {
    case IDC_SCRIPT_INSERT: {
        const Script& script = dialog.script;
        const std::wstring name = ChoosePlaceholder(hwnd, Item(hwnd, id), script.placeholders, script.values);
        SetFocus(Item(hwnd, IDC_SCRIPT_TEXT));
        if (!name.empty()) {
            dialog.editor(SCI_REPLACESEL, 0, ToUtf8(name).c_str());
        }
        break;
    }
    case IDC_SCRIPT_RESOLVE:
        Resolve(hwnd, dialog);
        break;
    case IDC_SCRIPT_RUN:
        Run(hwnd, dialog);
        break;
    case IDC_SCRIPT_STOP:
        dialog.stopped = true;
        dialog.run.Stop();
        break;
    case IDCANCEL:
        if (dialog.editor(SCI_GETMODIFY) &&
            MessageBoxW(hwnd, L"Discard the changes of the script?", dialog.script.title.c_str(),
                        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) {
            break;
        }
        [[fallthrough]];
    case IDOK:
        dialog.run.Stop();
        dialog.text = TextOf(dialog.editor);
        RememberSize(hwnd);
        EndDialog(hwnd, id);
        break;
    default:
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
    case kRunNews:
        if (dialog) {
            OnRunNews(hwnd, *dialog);
        }
        return TRUE;
    case WM_NOTIFY:
        if (dialog && wParam == IDC_SCRIPT_TEXT) {
            const auto& change = *reinterpret_cast<const SCNotification*>(lParam);
            if (change.nmhdr.code == SCN_MODIFIED && change.linesAdded != 0) {
                ShowLineNumbers(dialog->editor);
            }
        }
        return TRUE;
    case WM_COMMAND:
        // Scintilla tells changes this way, too, with a code.
        if (dialog && HIWORD(wParam) <= 1) {
            OnCommand(hwnd, *dialog, LOWORD(wParam));
        }
        return TRUE;
    default:
        return FALSE;
    }
}

} // namespace

std::optional<std::wstring> EditScript(HWND owner, const Script& script)
{
    Dialog dialog{script};
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_SCRIPT), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.text);
}

std::wstring ChoosePlaceholder(HWND owner, HWND button, const std::vector<tools::Placeholder>& placeholders,
                               const tools::Values& values)
{
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < placeholders.size(); ++i) {
        const tools::Placeholder& placeholder = placeholders[i];
        if (!placeholder.name) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            continue;
        }
        std::wstring value = values(placeholder.name).value_or(L"");
        value.resize(std::min(value.size(), value.find_first_of(L"\r\n\t")));
        if (value.size() > kMaxExample) { // the end says more, such as the name of a file
            value = L"\u2026" + value.substr(value.size() - kMaxExample);
        }
        std::wstring text = std::wstring(L"$(") + placeholder.name + L")  " + placeholder.description;
        if (!value.empty()) {
            text += L'\t' + value;
        }
        for (size_t at = text.find(L'&'); at != std::wstring::npos; at = text.find(L'&', at + 2)) {
            text.insert(at, 1, L'&'); // a single one would underline the next character
        }
        AppendMenuW(menu, MF_STRING, i + 1, text.c_str());
    }
    RECT rect{};
    GetWindowRect(button, &rect);
    TPMPARAMS around{sizeof(around), rect};
    const int chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_VERTICAL, rect.left, rect.bottom, owner, &around);
    DestroyMenu(menu);
    return chosen > 0 ? std::wstring(L"$(") + placeholders[static_cast<size_t>(chosen) - 1].name + L")" : std::wstring();
}
