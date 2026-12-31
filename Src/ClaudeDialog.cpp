#include "ClaudeDialog.h"

#include <commctrl.h>

#include <algorithm>
#include <format>
#include <utility>

#include "CodeStyles.h"
#include "DialogText.h"
#include "Settings.h"
#include "TextFile.h"
#include "Theme.h"
#include "resource.h"

namespace {

constexpr UINT kAnswerMessage = WM_APP + 1;
constexpr UINT kFoundMessage  = WM_APP + 2;
constexpr UINT_PTR kTimer     = 1;
constexpr int kPointSize      = 10;
constexpr int kInputLines     = 4;
constexpr int kAddedLine      = 10; // markers of the preview
constexpr int kRemovedLine    = 11;
constexpr int kFileLine       = 12;
constexpr int kTint           = 22; // percent of the color behind such a line

struct Dialog {
    ClaudeCommand command;
    Sci input;
    Sci preview;
    SIZE smallest{};
    ReferenceSearch search;
    claude::Client client;
    claude::Request request;
    bool repeated = false; ///< The answer could not be used, so Claude was asked once more.
    ULONGLONG start = 0;
    std::vector<refactoring::FileChange> changes;
};

HWND Item(HWND hwnd, int id)
{
    return GetDlgItem(hwnd, id);
}

std::string TextOf(const Sci& sci)
{
    std::string text(static_cast<size_t>(sci(SCI_GETLENGTH)), '\0');
    sci(SCI_GETTEXT, text.size(), text.data());
    return text;
}

COLORREF Mixed(COLORREF color, COLORREF back)
{
    const auto part = [](int a, int b) { return static_cast<BYTE>((a * kTint + b * (100 - kTint)) / 100); };
    return RGB(part(GetRValue(color), GetRValue(back)), part(GetGValue(color), GetGValue(back)),
               part(GetBValue(color), GetBValue(back)));
}

void SetState(HWND hwnd, const std::wstring& text)
{
    SetDlgItemTextW(hwnd, IDC_CLAUDE_STATE, text.c_str());
}

void EnableButtons(HWND hwnd, const Dialog& dialog)
{
    const bool asking = dialog.client.Running();
    SetDlgItemTextW(hwnd, IDC_CLAUDE_ASK, asking ? L"&Stop" : dialog.request.text.empty() ? L"A&sk Claude" : L"A&sk Again");
    EnableWindow(Item(hwnd, IDC_CLAUDE_ASK), !dialog.search.Running());
    if (dialog.changes.empty() && GetFocus() == Item(hwnd, IDOK)) {
        SetFocus(Item(hwnd, IDC_CLAUDE_INPUT));
    }
    EnableWindow(Item(hwnd, IDOK), !dialog.changes.empty());
    // Enter does what comes next.
    SendMessageW(hwnd, DM_SETDEFID, dialog.changes.empty() ? IDC_CLAUDE_ASK : IDOK, 0);
}

void ShowPreview(const Dialog& dialog)
{
    using Kind = refactoring::PreviewLine::Kind;
    const std::vector<refactoring::PreviewLine> lines = refactoring::Preview(dialog.changes);
    std::string text;
    for (const refactoring::PreviewLine& line : lines) {
        text += line.kind == Kind::File      ? (text.empty() ? "// " : "\n// ")
                : line.kind == Kind::Gap     ? "  // ..."
                : line.kind == Kind::Added   ? "+ "
                : line.kind == Kind::Removed ? "- "
                                             : "  ";
        text += line.text;
        text += '\n';
    }
    const Sci& sci = dialog.preview;
    sci(SCI_SETREADONLY, 0);
    sci(SCI_SETTEXT, 0, text.c_str());
    size_t at = 0;
    for (const refactoring::PreviewLine& line : lines) {
        at += line.kind == Kind::File && at > 0 ? 1 : 0; // the empty line before it
        const int marker = line.kind == Kind::File      ? kFileLine
                           : line.kind == Kind::Added   ? kAddedLine
                           : line.kind == Kind::Removed ? kRemovedLine
                                                        : -1;
        if (marker >= 0) {
            sci(SCI_MARKERADD, at, marker);
        }
        ++at;
    }
    sci(SCI_SETREADONLY, 1);
    sci(SCI_SETSCROLLWIDTH, 1); // it grows with what is shown
    sci(SCI_GOTOPOS, 0);
}

void Stop(HWND hwnd, Dialog& dialog)
{
    dialog.client.Cancel();
    KillTimer(hwnd, kTimer);
}

void ShowTime(HWND hwnd, const Dialog& dialog)
{
    SetState(hwnd, std::format(L"{} is working{} {} s", claude::kModels[dialog.request.model].name,
                               dialog.repeated ? L" on it once more, as the first answer could not be used ..." : L" ...",
                               (GetTickCount64() - dialog.start) / 1000));
}

void Send(HWND hwnd, Dialog& dialog)
{
    dialog.client.Start(dialog.request, hwnd, kAnswerMessage);
    dialog.start = GetTickCount64();
    SetTimer(hwnd, kTimer, 1000, nullptr);
    ShowTime(hwnd, dialog);
    EnableButtons(hwnd, dialog);
}

void Ask(HWND hwnd, Dialog& dialog)
{
    if (dialog.search.Running()) {
        return;
    }
    Stop(hwnd, dialog);
    dialog.changes.clear();
    ShowPreview(dialog);
    try {
        dialog.request       = dialog.command.task->Ask(TextOf(dialog.input));
        dialog.request.model = Settings::LoadClaudeModel();
        dialog.repeated      = false;
        Send(hwnd, dialog);
    } catch (const std::wstring& reason) {
        SetState(hwnd, reason);
        EnableButtons(hwnd, dialog);
    }
}

void OnAnswer(HWND hwnd, Dialog& dialog, WPARAM run)
{
    claude::Answer answer;
    if (!dialog.client.Take(run, answer)) {
        return;
    }
    KillTimer(hwnd, kTimer);
    std::wstring state = answer.error;
    if (state.empty()) {
        try {
            std::wstring remark;
            dialog.changes = dialog.command.task->Read(answer.text, remark);
            const auto seconds = (GetTickCount64() - dialog.start) / 1000;
            state = dialog.changes.empty()
                        ? (remark.empty() ? L"Claude sees nothing to change." : L"No changes: " + remark)
                        : std::format(L"Changes in {} after {} s, with {} tokens. {}",
                                      dialog.changes.size() == 1 ? dialog.changes.front().path.filename().wstring()
                                                                 : std::format(L"{} files", dialog.changes.size()),
                                      seconds, answer.inputTokens + answer.outputTokens, remark);
        } catch (const std::wstring& reason) {
            if (!dialog.repeated) {
                dialog.repeated = true;
                dialog.request.text += "\n\nYour previous answer could not be used: " + ToUtf8(reason) + " Answer again.";
                Send(hwnd, dialog);
                return;
            }
            state = reason;
        }
    }
    ShowPreview(dialog);
    SetState(hwnd, state);
    EnableButtons(hwnd, dialog);
    if (!dialog.changes.empty() && GetForegroundWindow() == hwnd) {
        SetFocus(Item(hwnd, IDOK));
    }
}

void OnFound(HWND hwnd, Dialog& dialog, WPARAM run)
{
    if (std::vector<ReferenceSearch::File> files; dialog.search.Take(run, files)) {
        SetState(hwnd, dialog.command.onFound(files));
        EnableButtons(hwnd, dialog);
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
    const auto input = static_cast<int>(kInputLines * SendMessageW(Item(hwnd, IDC_CLAUDE_INPUT), SCI_TEXTHEIGHT, 0, 0)) + 2 * gap;

    HDWP places = BeginDeferWindowPos(7);
    const auto place = [&](int id, int x, int y, int cx, int cy) {
        places = DeferWindowPos(places, Item(hwnd, id), nullptr, x, y, cx, std::max(cy, 0), SWP_NOZORDER | SWP_NOACTIVATE);
    };
    const auto widthOf = [hwnd](int id) {
        RECT rect{};
        GetWindowRect(Item(hwnd, id), &rect);
        return static_cast<int>(rect.right - rect.left);
    };
    int y = margin;
    place(IDC_CLAUDE_LABEL, margin, y, width, line);
    y += line + gap;
    place(IDC_CLAUDE_INPUT, margin, y, width, input);
    y += input + gap;
    place(IDC_CLAUDE_STATE, margin, y, width, 3 * line);
    y += 3 * line + gap;
    place(IDC_CLAUDE_PREVIEW, margin, y, width, bottom - 2 * gap - y);
    place(IDC_CLAUDE_ASK, margin, bottom, widthOf(IDC_CLAUDE_ASK), button);
    int x = margin + width;
    for (const int id : {IDCANCEL, IDOK}) {
        x -= widthOf(id);
        place(id, x, bottom, widthOf(id), button);
        x -= gap;
    }
    EndDeferWindowPos(places);
    InvalidateRect(hwnd, nullptr, TRUE);
}

/// Scintilla takes all keys, among them those that a dialog has for itself.
LRESULT CALLBACK EditorProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR)
{
    const HWND parent = GetParent(hwnd);
    if (msg == WM_KEYDOWN) {
        const bool ctrl  = GetKeyState(VK_CONTROL) < 0;
        const bool shift = GetKeyState(VK_SHIFT) < 0;
        const bool input = GetDlgCtrlID(hwnd) == IDC_CLAUDE_INPUT;
        if (wParam == VK_ESCAPE || (wParam == VK_RETURN && input && !shift)) { // Shift+Enter begins another line
            PostMessageW(parent, WM_COMMAND, wParam == VK_ESCAPE ? IDCANCEL : IDC_CLAUDE_ASK, 0);
            return 0;
        }
        if (wParam == VK_TAB && !(ctrl && input)) {
            SendMessageW(parent, WM_NEXTDLGCTL, shift, FALSE);
            return 0;
        }
    } else if (msg == WM_CHAR && (wParam == VK_ESCAPE || wParam == VK_RETURN || wParam == VK_TAB)) {
        return 0;
    } else if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, EditorProc, id);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void OnInit(HWND hwnd, Dialog& dialog)
{
    ClaudeCommand& command = dialog.command;
    SetWindowTextW(hwnd, command.title.c_str());
    SetDlgItemTextW(hwnd, IDC_CLAUDE_LABEL, command.label.c_str());
    RECT rect{};
    GetWindowRect(hwnd, &rect);
    dialog.smallest = {(rect.right - rect.left) * 3 / 4, (rect.bottom - rect.top) * 2 / 3};
    for (const int id : {IDC_CLAUDE_INPUT, IDC_CLAUDE_PREVIEW}) {
        const Sci sci(Item(hwnd, id));
        ConfigureEditor(sci, kPointSize);
        ApplyLanguage(sci, id == IDC_CLAUDE_PREVIEW || command.code ? Language::Cpp : Language::None, kPointSize);
        sci(SCI_USEPOPUP, SC_POPUP_ALL);
        sci(SCI_SETEOLMODE, SC_EOL_LF);
        sci(SCI_SETTABWIDTH, 4);
        sci(SCI_SETUSETABS, 0);
        for (const uptr_t margin : {kChangeMargin, kNumberMargin, kFoldMargin}) {
            sci(SCI_SETMARGINWIDTHN, margin, 0);
        }
        SetWindowSubclass(Item(hwnd, id), EditorProc, 0, 0);
    }
    dialog.input   = Sci(Item(hwnd, IDC_CLAUDE_INPUT));
    dialog.preview = Sci(Item(hwnd, IDC_CLAUDE_PREVIEW));

    const Sci& input = dialog.input;
    for (const auto& [key, action] : {std::pair{'Z' | SCMOD_CTRL << 16, SCI_UNDO}, // here nothing else undoes it
                                      {'Y' | SCMOD_CTRL << 16, SCI_REDO},
                                      {'Z' | (SCMOD_CTRL | SCMOD_SHIFT) << 16, SCI_REDO}}) {
        input(SCI_ASSIGNCMDKEY, static_cast<uptr_t>(key), action);
    }
    input(SCI_SETREADONLY, 0);
    input(SCI_SETWRAPMODE, SC_WRAP_WORD);
    input(SCI_SETTEXT, 0, command.input.c_str());
    input(SCI_EMPTYUNDOBUFFER);
    input(SCI_GOTOPOS, command.input.size());

    const Palette& colors = Theme::Colors();
    for (const auto& [marker, color] : {std::pair{kAddedLine, Mixed(colors.lineAdded, colors.window)},
                                        {kRemovedLine, Mixed(colors.lineRemoved, colors.window)},
                                        {kFileLine, colors.face}}) {
        dialog.preview(SCI_MARKERDEFINE, static_cast<uptr_t>(marker), SC_MARK_BACKGROUND);
        dialog.preview(SCI_MARKERSETBACK, static_cast<uptr_t>(marker), static_cast<sptr_t>(color));
    }
    dialog.preview(SCI_SETCARETLINEVISIBLE, 0);

    Theme::ApplyToDialog(hwnd);
    PlaceDialog(hwnd, Settings::LoadClaudeSize());
    Layout(hwnd);
    SetState(hwnd, command.state);
    SetFocus(Item(hwnd, IDC_CLAUDE_INPUT));
    if (command.search) {
        dialog.search.Start(std::move(*command.search), hwnd, kFoundMessage);
        command.search.reset();
    }
    EnableButtons(hwnd, dialog);
    if (command.atOnce) {
        Ask(hwnd, dialog);
    }
}

void OnCommand(HWND hwnd, Dialog& dialog, int id)
{
    switch (id) {
    case IDC_CLAUDE_ASK:
        if (dialog.client.Running()) {
            Stop(hwnd, dialog);
            SetState(hwnd, L"Stopped.");
            EnableButtons(hwnd, dialog);
        } else {
            Ask(hwnd, dialog);
        }
        break;
    case IDOK:
        if (dialog.changes.empty()) {
            break;
        }
        [[fallthrough]];
    case IDCANCEL:
        Stop(hwnd, dialog);
        dialog.search.Cancel();
        Settings::SaveClaudeSize(SizeOfDialog(hwnd));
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
    case WM_TIMER:
        if (dialog && dialog->client.Running()) {
            ShowTime(hwnd, *dialog);
        }
        return TRUE;
    case kAnswerMessage:
        if (dialog) {
            OnAnswer(hwnd, *dialog, wParam);
        }
        return TRUE;
    case kFoundMessage:
        if (dialog) {
            OnFound(hwnd, *dialog, wParam);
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

std::optional<std::vector<refactoring::FileChange>> AskClaude(HWND owner, ClaudeCommand command)
{
    Dialog dialog;
    dialog.command = std::move(command);
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_CLAUDE), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.changes);
}
