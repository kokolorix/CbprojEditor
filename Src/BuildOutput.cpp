#include "BuildOutput.h"

#include <commctrl.h>
#include <windowsx.h>

#include <algorithm>
#include <cstdlib>
#include <format>
#include <utility>

#include "TextFile.h"
#include "Theme.h"

#pragma comment(lib, "comctl32.lib")

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorBuildOutput";
constexpr int kEditorId = 100;
constexpr int kFindId   = 101;
constexpr int kFirstStyle = 1; // one for each OutputKind
constexpr UINT_PTR kSearchTimer = 1;
constexpr UINT kSearchDelay     = 300; // ms after more output
constexpr UINT kMenuFind = 1; // beside the messages of Scintilla
constexpr UINT kMenuAll  = 2;

} // namespace

bool BuildOutput::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

bool BuildOutput::Create(HWND parent, int id)
{
    return CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, nullptr, WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           this) != nullptr;
}

bool BuildOutput::CreateControls()
{
    if (!find_.Create(hwnd_, kFindId, *this, L"Show only the lines with matches (Alt+L)")) {
        return false;
    }
    editor_ = CreateWindowExW(0, L"Scintilla", L"Output", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPCHILDREN, 0, 0, 0, 0,
                              hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEditorId)), GetModuleHandleW(nullptr),
                              nullptr);
    if (!editor_) {
        return false;
    }
    SetWindowSubclass(editor_, EditorProc, 0, reinterpret_cast<DWORD_PTR>(this));
    sci_    = Sci(editor_);
    search_ = TextSearch(sci_);
    ConfigureEditor(sci_, pointSize_);
    sci_(SCI_USEPOPUP, SC_POPUP_NEVER); // see ShowMenu()
    sci_(SCI_SETUNDOCOLLECTION, 0);
    sci_(SCI_SETEOLMODE, SC_EOL_LF);
    sci_(SCI_SETMARGINWIDTHN, kNumberMargin, 0);
    sci_(SCI_SETMARGINWIDTHN, kFoldMargin, 0);
    return true;
}

LRESULT CALLBACK BuildOutput::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<BuildOutput*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<BuildOutput*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT BuildOutput::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_CREATE:
        return CreateControls() ? 0 : -1;
    case WM_SIZE:
        Layout();
        return 0;
    case WM_SETFOCUS:
        SetFocus(editor_);
        return 0;
    case WM_NOTIFY:
        if (const auto& header = *reinterpret_cast<const NMHDR*>(lParam);
            header.hwndFrom == editor_ && header.code == SCN_DOUBLECLICK) {
            Notify(kGo);
        }
        return 0;
    case WM_TIMER:
        KillTimer(hwnd_, wParam);
        if (findVisible_) {
            Search();
        }
        return 0;
    case WM_ERASEBKGND: {
        RECT client{};
        GetClientRect(hwnd_, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client, Theme::Brush(Theme::Colors().face));
        return TRUE;
    }
    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

/// Later, once Scintilla is done with a click.
void BuildOutput::Notify(int code) const
{
    PostMessageW(GetParent(hwnd_), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(hwnd_), code), reinterpret_cast<LPARAM>(hwnd_));
}

LRESULT CALLBACK BuildOutput::EditorProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<BuildOutput*>(data);
    switch (msg) {
    case WM_GETDLGCODE: { // nothing can be typed, so Tab and Escape are for the window
        const auto* key = reinterpret_cast<const MSG*>(lParam);
        const bool enter = key && key->message == WM_KEYDOWN && key->wParam == VK_RETURN;
        return DLGC_WANTARROWS | DLGC_WANTCHARS | (enter ? DLGC_WANTMESSAGE : 0);
    }
    case WM_KEYDOWN:
        if (wParam == VK_RETURN) {
            self.Notify(kGo);
            return 0;
        }
        if (self.filtered_ && (wParam == 'C' || wParam == VK_INSERT) && GetKeyState(VK_CONTROL) < 0 &&
            GetKeyState(VK_SHIFT) >= 0 && GetKeyState(VK_MENU) >= 0) { // Scintilla would copy the hidden lines as well
            CopyVisibleLines(self.sci_, self.hwnd_);
            return 0;
        }
        break;
    case WM_CHAR:
        return 0;
    case WM_COPY:
        if (self.filtered_) {
            CopyVisibleLines(self.sci_, self.hwnd_);
            return 0;
        }
        break;
    case WM_CONTEXTMENU:
        self.ShowMenu({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, EditorProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void BuildOutput::ShowMenu(POINT point)
{
    if (point.x == -1 && point.y == -1) { // opened with the keyboard
        const auto caret = sci_(SCI_GETCURRENTPOS);
        point = {static_cast<LONG>(sci_(SCI_POINTXFROMPOSITION, 0, caret)),
                 static_cast<LONG>(sci_(SCI_POINTYFROMPOSITION, 0, caret) + sci_(SCI_TEXTHEIGHT))};
        ClientToScreen(editor_, &point);
    }
    HMENU menu = CreatePopupMenu();
    const auto add = [menu](UINT id, const wchar_t* text, bool enabled) {
        AppendMenuW(menu, MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED), id, text);
    };
    add(SCI_COPY, L"&Copy\tCtrl+C", !sci_(SCI_GETSELECTIONEMPTY));
    add(SCI_SELECTALL, L"Select &All\tCtrl+A", true);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    add(kMenuFind, L"&Find...\tCtrl+F", true);
    add(kMenuAll, L"&Show All Projects\tEsc", !project_.empty());
    const auto command = static_cast<UINT>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr));
    DestroyMenu(menu);
    if (command == SCI_COPY) {
        SendMessageW(editor_, WM_COPY, 0, 0); // without hidden lines
    } else if (command == SCI_SELECTALL) {
        sci_(SCI_SELECTALL);
    } else if (command == kMenuFind) {
        ShowFind();
    } else if (command == kMenuAll) {
        Notify(kShowAll);
    }
}

void BuildOutput::SetFont(HFONT font, UINT dpi)
{
    LOGFONTW info{};
    if (GetObjectW(font, sizeof(info), &info)) {
        pointSize_ = std::max(8, MulDiv(std::abs(info.lfHeight), 72, static_cast<int>(dpi)));
    }
    // With the first version of per-monitor DPI, Windows tells only the top-level window.
    SendMessageW(editor_, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), 0);
    find_.SetFont(font, dpi);
    ApplyColors();
    Layout();
}

void BuildOutput::ApplyTheme()
{
    ApplyColors();
    Theme::ApplyToControl(editor_); // the scroll bars
    find_.ApplyTheme();
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void BuildOutput::ApplyColors()
{
    ApplyStyles(sci_, Language::None, pointSize_);
    const Palette& palette = Theme::Colors();
    for (size_t i = 0; i < kOutputKinds; ++i) {
        const COLORREF color = Theme::IsHighContrast()
                                   ? (static_cast<OutputKind>(i) == OutputKind::Error ? palette.error : palette.text)
                                   : (Theme::IsDark() ? colors_.dark : colors_.light)[i];
        sci_(SCI_STYLESETFORE, kFirstStyle + i, static_cast<sptr_t>(color));
    }
}

void BuildOutput::SetColors(OutputColors colors)
{
    colors_  = std::move(colors);
    matcher_ = OutputMatcher(colors_.rules);
    ApplyColors();
    ReadLines(0);
}

void BuildOutput::Move(const RECT& area)
{
    MoveWindow(hwnd_, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top),
               TRUE);
}

void BuildOutput::Layout()
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int top = findVisible_ ? find_.Height() : 0;
    if (findVisible_) {
        MoveWindow(find_.Handle(), 0, 0, client.right, top, TRUE);
    }
    MoveWindow(editor_, 0, top, client.right, std::max(0, static_cast<int>(client.bottom) - top), TRUE);
}

void BuildOutput::Clear()
{
    KillTimer(hwnd_, kSearchTimer);
    project_.clear();
    projectName_.clear();
    lines_.clear();
    filtered_ = false; // SCI_CLEARALL shows all lines
    search_.Reset();
    sci_(SCI_SETREADONLY, 0);
    sci_(SCI_CLEARALL);
    sci_(SCI_SETREADONLY, 1);
    sci_(SCI_SETSCROLLWIDTH, 1); // it grows with what is shown
    UpdateStatus();
}

void BuildOutput::Append(const std::wstring& text)
{
    const std::string bytes = ToUtf8(text);
    const sptr_t end   = sci_(SCI_GETLENGTH);
    const bool follow  = !filtered_ && sci_(SCI_GETCURRENTPOS) == end;
    const bool followProject =
        !project_.empty() && !LinesFiltered() &&
        LastLine() == std::optional(sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(sci_(SCI_GETCURRENTPOS))));
    const sptr_t first = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(end));
    sci_(SCI_SETREADONLY, 0);
    sci_(SCI_APPENDTEXT, bytes.size(), bytes.data());
    sci_(SCI_SETREADONLY, 1);
    ReadLines(first);
    if (filtered_) { // those with matches appear with the next search
        const bool matches = LinesFiltered();
        const auto shown   = [&](sptr_t line) { return !matches && InProject(line); };
        const auto count   = static_cast<sptr_t>(lines_.size());
        for (sptr_t line = first; line < count;) {
            const bool show = shown(line);
            sptr_t next = line + 1;
            while (next < count && shown(next) == show) {
                ++next;
            }
            sci_(show ? SCI_SHOWLINES : SCI_HIDELINES, static_cast<uptr_t>(line), next - 1);
            line = next;
        }
    }
    if (findVisible_ && !find_.Text().empty()) {
        SetTimer(hwnd_, kSearchTimer, kSearchDelay, nullptr);
    }
    if (follow) {
        sci_(SCI_DOCUMENTEND);
    } else if (followProject) {
        GoToLine(*LastLine(), true);
    }
}

// --- One project ---

void BuildOutput::ShowProject(const BuildTimeline::Project& project)
{
    if (project_ != project.number) {
        project_     = project.number;
        projectName_ = project.name;
        Search();
    }
    // A line that the search has left out cannot be the goal.
    std::optional<sptr_t> last;
    std::optional<sptr_t> error;
    std::optional<sptr_t> red;
    for (sptr_t line = 0; line < static_cast<sptr_t>(lines_.size()); ++line) {
        const LineInfo& info = lines_[static_cast<size_t>(line)];
        if (info.project != project_ || !sci_(SCI_GETLINEVISIBLE, static_cast<uptr_t>(line))) {
            continue;
        }
        last = line;
        if (!error && info.error) {
            error = line;
        }
        if (!red && info.kind == OutputKind::Error) {
            red = line;
        }
    }
    const std::optional<sptr_t> problem = error ? error : red;
    if (project.state == BuildTimeline::State::Failed && problem) {
        GoToLine(*problem, false);
    } else if (last) {
        GoToLine(*last, true);
    }
}

void BuildOutput::ShowAll()
{
    if (project_.empty()) {
        return;
    }
    project_.clear();
    projectName_.clear();
    Search();
    GoToLine(sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(sci_(SCI_GETCURRENTPOS))), false);
}

/// Sets the caret there and shows the line with some of those around it, or as the last one.
void BuildOutput::GoToLine(sptr_t line, bool atEnd)
{
    sci_(SCI_GOTOLINE, static_cast<uptr_t>(line));
    const sptr_t rows  = std::max<sptr_t>(1, sci_(SCI_LINESONSCREEN));
    const sptr_t above = atEnd ? rows - 1 : rows / 3;
    const sptr_t top   = sci_(SCI_VISIBLEFROMDOCLINE, static_cast<uptr_t>(line)) - above;
    sci_(SCI_SETFIRSTVISIBLELINE, static_cast<uptr_t>(std::max<sptr_t>(0, top)));
}

/// Of the project, if there is only one.
std::optional<sptr_t> BuildOutput::LastLine() const
{
    for (auto line = static_cast<sptr_t>(lines_.size()); line-- > 0;) {
        if (InProject(line)) {
            return line;
        }
    }
    return {};
}

bool BuildOutput::InProject(sptr_t line) const
{
    return project_.empty() || lines_[static_cast<size_t>(line)].project == project_;
}

// --- Search ---

void BuildOutput::SetFindVisible(bool visible)
{
    if (findVisible_ == visible) {
        return;
    }
    findVisible_ = visible;
    ShowWindow(find_.Handle(), visible ? SW_SHOWNA : SW_HIDE);
    Layout();
    Search();
}

void BuildOutput::ShowFind()
{
    if (!findVisible_) {
        SetFindVisible(true);
        Notify(kFindToggled);
    }
    const sptr_t start = sci_(SCI_GETSELECTIONSTART);
    const sptr_t end   = sci_(SCI_GETSELECTIONEND);
    const std::wstring selected = end - start <= 200 ? FromUtf8(TextOf(sci_, start, end)) : std::wstring();
    if (!selected.empty() && selected.find(L'\n') == std::wstring::npos && selected != find_.Text()) {
        find_.SetText(selected); // searches as well
    }
    find_.Focus();
}

void BuildOutput::CloseFind()
{
    if (IsChild(find_.Handle(), GetFocus())) {
        SetFocus(editor_);
    }
    SetFindVisible(false);
    Notify(kFindToggled);
}

bool BuildOutput::OnEscape()
{
    if (IsChild(find_.Handle(), GetFocus())) {
        if (find_.Text().empty()) {
            CloseFind();
        } else {
            find_.SetText({});
        }
        return true;
    }
    if (!project_.empty()) {
        Notify(kShowAll);
        return true;
    }
    return false;
}

void BuildOutput::OnQueryChanged()
{
    Search();
    if (!search_.Empty()) {
        search_.SelectFromSelection();
        UpdateStatus();
    }
}

void BuildOutput::FindNext(bool forward)
{
    if (find_.Text().empty()) {
        ShowFind();
        return;
    }
    Search(); // there can be more output by now
    if (search_.Empty()) {
        MessageBeep(MB_OK);
        return;
    }
    search_.SelectNext(forward);
    UpdateStatus();
}

/// Also shows the right lines.
void BuildOutput::Search()
{
    KillTimer(hwnd_, kSearchTimer);
    search_.Run(find_, findVisible_, [this](sptr_t line) { return InProject(line); });
    UpdateFilter();
    UpdateStatus();
}

/// Whether only lines with matches are shown.
bool BuildOutput::LinesFiltered() const
{
    return findVisible_ && find_.FilterLines() && !search_.InvalidRegex() && !find_.Text().empty();
}

void BuildOutput::UpdateFilter()
{
    const bool matches = LinesFiltered();
    if (matches || !project_.empty()) {
        std::vector<bool> shown = matches ? search_.MatchingLines() : std::vector<bool>(lines_.size(), true);
        for (size_t line = 0; line < lines_.size(); ++line) {
            shown[line] = shown[line] && InProject(static_cast<sptr_t>(line));
        }
        filtered_   = true;
        shownLines_ = ShowLines(sci_, shown);
    } else if (filtered_) {
        filtered_ = false;
        sci_(SCI_SHOWLINES, 0, sci_(SCI_GETLINECOUNT) - 1);
        sci_(SCI_SCROLLCARET);
    }
}

void BuildOutput::UpdateStatus()
{
    std::wstring status; // what matters most comes first, as the end is cut off in a narrow pane
    const auto add = [&status](const std::wstring& text) {
        if (!text.empty()) {
            status += (status.empty() ? L"" : L" \u00B7 ") + text;
        }
    };
    add(search_.Status(find_));
    if (LinesFiltered()) {
        add(std::format(L"{} of {} lines", shownLines_, std::ranges::count_if(lines_, [this](const LineInfo& line) {
                            return project_.empty() || line.project == project_;
                        })));
    }
    add(project_.empty() ? std::wstring() : project_ + L"> " + projectName_);
    find_.SetStatus(status, search_.Problem(find_));
}

// --- Lines ---

std::wstring BuildOutput::Line(sptr_t line) const
{
    std::string text(static_cast<size_t>(sci_(SCI_LINELENGTH, static_cast<uptr_t>(line))), '\0');
    sci_(SCI_GETLINE, static_cast<uptr_t>(line), text.data());
    return FromUtf8(text);
}

/// Finds out about all lines from this one on, and colors them.
void BuildOutput::ReadLines(sptr_t first)
{
    const sptr_t count = sci_(SCI_GETLINECOUNT);
    lines_.resize(static_cast<size_t>(count));
    sci_(SCI_STARTSTYLING, static_cast<uptr_t>(sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(first))));
    for (sptr_t line = first; line < count; ++line) { // each one goes on where the last one ended
        const std::wstring text = Line(line);
        LineInfo& info = lines_[static_cast<size_t>(line)];
        info = {std::wstring(BuildNumber(text)), matcher_.Match(text), IsBuildError(text)};
        sci_(SCI_SETSTYLING, static_cast<uptr_t>(sci_(SCI_LINELENGTH, static_cast<uptr_t>(line))),
             kFirstStyle + static_cast<sptr_t>(info.kind));
    }
}

std::optional<BuildMessage> BuildOutput::MessageAtCaret() const
{
    return ParseBuildMessage(Line(sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(sci_(SCI_GETCURRENTPOS)))));
}
