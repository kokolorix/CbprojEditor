#include "FileView.h"

#include <commctrl.h>
#include <windowsx.h>
#include <SciLexer.h>

#include <algorithm>
#include <functional>
#include <cstdlib>
#include <cmath>
#include <format>
#include <string>

#include "CommentCode.h"
#include "SymbolSearch.h"
#include "Theme.h"
#include "UnitCode.h"
#include "Xml.h"
#include "resource.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorFileView";
constexpr int kEditorId  = 100;
constexpr int kMiniMapId = 101;
constexpr int kFindId    = 102;
constexpr int kSymbolsId = 103;
constexpr UINT kToggleFilterMessage = WM_APP; // the line in wParam
constexpr UINT_PTR kSearchTimer = 1;
constexpr UINT kSearchDelay = 200; // ms after a change
constexpr UINT_PTR kSymbolTimer = 2;
constexpr UINT kSymbolDelay = 400;
constexpr UINT_PTR kChangeTimer = 3;
constexpr UINT kChangeDelay = 250;
constexpr sptr_t kMaxSymbolText = 4 * 1024 * 1024; // larger files have no list of symbols

constexpr int kFoldMarginWidth = 14; // at 96 DPI
constexpr int kChangeMarginWidth = 5;
constexpr int kBreakpointMarginWidth = 16;
constexpr int kMiniMapGrip     = 4;  // at 96 DPI; at its left edge the mouse changes the width
constexpr int kMinEditorWidth  = 80; // at 96 DPI
constexpr int kVisibleSlop     = 4;  // lines between a match and the edge of the view
constexpr sptr_t kMaxWordSearch = 8 * 1024 * 1024; // the selected word is not marked in larger files
constexpr int kMaxWordMatches   = 5000;
constexpr wchar_t kSeparator[]  = L"  |  "; // in the status bar

bool IsAscii(std::string_view text)
{
    return std::ranges::none_of(text, [](char c) { return static_cast<unsigned char>(c) >= 0x80; });
}

/// The line that includes a header.
std::wstring IncludeText(const symbols::Header& header)
{
    return L"#include " + (header.system ? L"<" + FromUtf8(header.name) + L">" : L"\"" + FromUtf8(header.name) + L"\"");
}

/// The bytes that are different: where they begin and how many there are in each text. It does not
/// split a character.
struct Difference {
    size_t begin = 0;
    size_t before = 0;
    size_t after = 0;
};

Difference Compare(std::string_view a, std::string_view b)
{
    const auto inside = [](std::string_view text, size_t at) { // of a character in UTF-8
        return at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80;
    };
    size_t begin = static_cast<size_t>(std::ranges::mismatch(a, b).in1 - a.begin());
    while (begin > 0 && (inside(a, begin) || inside(b, begin))) {
        --begin;
    }
    const size_t most = std::min(a.size(), b.size()) - begin;
    size_t end = 0;
    while (end < most && a[a.size() - 1 - end] == b[b.size() - 1 - end]) {
        ++end;
    }
    while (end > 0 && inside(a, a.size() - end)) {
        --end;
    }
    return {begin, a.size() - end - begin, b.size() - end - begin};
}

} // namespace

bool FileView::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return Scintilla_RegisterClasses(instance) != 0 && RegisterClassExW(&wc) != 0 &&
           SymbolBar::Register(instance) && FindBar::Register(instance) && MiniMap::Register(instance) &&
           CompletionList::Register(instance);
}

void FileView::Unregister()
{
    Scintilla_ReleaseResources();
}

bool FileView::Create(HWND parent, int id)
{
    return CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, nullptr, WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           this) != nullptr;
}

bool FileView::CreateControls()
{
    HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!symbolBar_.Create(hwnd_, kSymbolsId, *this) || !find_.Create(hwnd_, kFindId, *this)) {
        return false;
    }
    editor_ = CreateWindowExW(0, L"Scintilla", L"File", WS_CHILD | WS_TABSTOP | WS_CLIPCHILDREN, 0, 0, 0, 0, hwnd_,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEditorId)), instance, nullptr);
    message_ = CreateWindowExW(0, WC_STATICW, nullptr, WS_CHILD | SS_CENTER | SS_NOPREFIX, 0, 0, 0, 0, hwnd_, nullptr,
                               instance, nullptr);
    if (!editor_ || !message_ || !miniMap_.Create(hwnd_, kMiniMapId, editor_) || !list_.Create(hwnd_, *this) ||
        !callTip_.Create(hwnd_) || !hoverTip_.Create(hwnd_)) {
        return false;
    }
    SetWindowSubclass(editor_, EditorProc, 0, reinterpret_cast<DWORD_PTR>(this));
    sci_    = Sci(editor_);
    search_ = TextSearch(sci_);
    ConfigureEditor(sci_, pointSize_);
    sci_(SCI_SETVISIBLEPOLICY, VISIBLE_SLOP | VISIBLE_STRICT, kVisibleSlop);
    sci_(SCI_SETYCARETPOLICY, CARET_SLOP | CARET_STRICT | CARET_EVEN, kVisibleSlop);
    sci_(SCI_SETVSCROLLBAR, !miniMapVisible_);
    return true;
}

LRESULT CALLBACK FileView::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<FileView*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<FileView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT FileView::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_CREATE:
        return CreateControls() ? 0 : -1;
    case WM_DESTROY:
        claude_.Cancel();
        editClient_.Cancel();
        list_.Destroy();
        callTip_.Destroy();
        hoverTip_.Destroy();
        return 0;
    case WM_SIZE:
        Layout();
        return 0;
    case WM_SETFOCUS:
        SetFocus(editor_);
        return 0;
    case WM_NOTIFY:
        if (const auto& header = *reinterpret_cast<const NMHDR*>(lParam); header.hwndFrom == editor_) {
            OnNotify(header);
        }
        return 0;
    case kContinueMessage:
        OnContinued(wParam);
        return 0;
    case kEditMessage:
        OnEditFound(wParam);
        return 0;
    case kToggleFilterMessage:
        ToggleFilter(static_cast<sptr_t>(wParam));
        return 0;
    case WM_TIMER:
        if (wParam == kSearchTimer) {
            KillTimer(hwnd_, kSearchTimer);
            if (findVisible_ && searchStale_ && HasText()) {
                Search();
            }
        } else if (wParam == kSymbolTimer) {
            UpdateSymbols();
            Notify(kSettled);
        } else if (wParam == kChangeTimer) {
            UpdateChanges();
        } else if (wParam == kAssistTimer) {
            OnAssistTimer();
        } else if (wParam == kContinueTimer) {
            AskToContinue(false);
        } else if (wParam == kEditTimer) {
            AskForEdit(false);
        }
        return 0;
    case WM_CTLCOLORSTATIC: // the message
        return Theme::ColorText(wParam);
    case WM_ERASEBKGND: { // seen only as the line before the minimap
        RECT client{};
        GetClientRect(hwnd_, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client, Theme::Brush(Theme::Colors().face));
        return TRUE;
    }
    case WM_LBUTTONDOWN:
        if (const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; OnMiniMapEdge(point)) {
            SetCapture(hwnd_);
            resizing_     = true;
            resizeOffset_ = point.x - miniMapEdge_.left;
        }
        return 0;
    case WM_MOUSEMOVE:
        if (resizing_) {
            DragMiniMapEdge(GET_X_LPARAM(lParam));
        }
        return 0;
    case WM_LBUTTONUP:
        if (resizing_) {
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        resizing_ = false;
        return 0;
    case WM_SETCURSOR: {
        POINT point{};
        GetCursorPos(&point);
        ScreenToClient(hwnd_, &point);
        if (reinterpret_cast<HWND>(wParam) == hwnd_ && LOWORD(lParam) == HTCLIENT && OnMiniMapEdge(point)) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return TRUE;
        }
        break;
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

LRESULT CALLBACK FileView::EditorProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<FileView*>(data);
    if (const std::optional<LRESULT> result = self.OnLinkMessage(msg, wParam, lParam)) {
        return *result;
    }
    switch (msg) {
    case WM_GETDLGCODE:
        if (self.chord_) { // whatever follows Ctrl+K, Escape as well
            return DLGC_WANTALLKEYS;
        }
        // Scintilla wants all keys. While nothing can be typed, Tab goes to the next pane and Escape
        // to the window.
        if (self.sci_(SCI_GETREADONLY)) {
            return DLGC_WANTARROWS | DLGC_WANTCHARS;
        }
        break;
    case WM_CHAR: // Scintilla would insert the control character of a key that has no command
        if (wParam < ' ' || wParam == 0x7F || self.SkipCloser(wParam)) {
            return 0;
        }
        break;
    case WM_CONTEXTMENU:
        self.ShowEditMenu({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_KILLFOCUS:
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
        self.SetChord(false);
        self.CloseAssistance();
        break;
    // Scintilla would copy the hidden lines as well.
    case WM_KEYDOWN:
        if (self.OnAssistKey(wParam) || self.OnCommentKey(wParam, lParam)) {
            // The character of the key is in the queue already and does not belong to the text.
            MSG character{};
            PeekMessageW(&character, hwnd, WM_CHAR, WM_DEADCHAR, PM_REMOVE);
            return 0;
        }
        if (wParam == VK_BACK && GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_SHIFT) >= 0 && GetKeyState(VK_MENU) >= 0 &&
            self.DeletePair()) {
            return 0;
        }
        if (wParam == VK_ESCAPE && !self.sci_(SCI_GETREADONLY)) { // as IsDialogMessageW does it otherwise
            PostMessageW(GetParent(self.hwnd_), WM_COMMAND, IDCANCEL, 0);
        }
        if (self.linesFiltered_ && (wParam == 'C' || wParam == VK_INSERT) && GetKeyState(VK_CONTROL) < 0 &&
            GetKeyState(VK_SHIFT) >= 0 && GetKeyState(VK_MENU) >= 0) {
            CopyVisibleLines(self.sci_, self.hwnd_);
            return 0;
        }
        break;
    case WM_MOUSEWHEEL:
        if (self.list_.Open()) {
            self.list_.OnWheel(wParam, lParam);
            return 0;
        }
        break;
    case WM_COPY:
        if (self.linesFiltered_) {
            CopyVisibleLines(self.sci_, self.hwnd_);
            return 0;
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, EditorProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

/// The text of a file, with the encoding in which a change is to be written.
static TextFile Read(const std::wstring& path, std::string bytes)
{
    TextFile file = DecodeTextFile(path, std::move(bytes));
    // C++Builder reads its sources as ANSI if nothing tells otherwise, so that is how to write the first
    // letter beyond ASCII.
    const Language language = LanguageOf(path);
    if ((language == Language::Cpp || language == Language::Pascal || language == Language::Form) && !file.chosen &&
        !file.byteOrderMark && file.codePage == CP_UTF8 && IsAscii(file.text)) {
        file.codePage = GetACP();
    }
    return file;
}

bool FileView::Show(const std::wstring& path, const std::string& bytes)
{
    const size_t hash = std::hash<std::string>()(bytes);
    if (path == path_ && unsaved_ == hash) {
        return true;
    }
    TextFile file = Read(path, bytes);
    const bool kept = path == path_ && HasText() && ReplaceText(file, bytes);
    if (kept) {
        base_    = bytes;
        changed_ = false;
        step_.reset();
    } else {
        SetFile(path, std::move(file), bytes);
    }
    unsaved_ = hash;
    return kept;
}

void FileView::Show(const std::wstring& path)
{
    if (path == path_ && !unsaved_) {
        return;
    }
    if (path.find(L"$(") != std::wstring::npos) {
        ShowProblem(path, L"The path contains an MSBuild macro.");
        return;
    }
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    std::string bytes;
    if (std::wstring error = ReadFileBytes(path, bytes); error.empty()) {
        TextFile file = Read(path, bytes);
        SetFile(path, std::move(file), std::move(bytes));
    } else {
        ShowProblem(path, error);
    }
    SetCursor(previous);
}

void FileView::ShowProblem(const std::wstring& title, const std::wstring& problem)
{
    TextFile file;
    file.error = problem;
    SetFile(title, std::move(file), {});
}

void FileView::SetFile(const std::wstring& path, TextFile file, std::string bytes)
{
    path_     = path;
    original_.reset();
    unsaved_.reset();
    file_     = std::move(file);
    language_ = LanguageOf(path);
    base_     = std::move(bytes);
    exact_ = file_.error.empty() && EncodeTextFile(file_.text, file_) == base_;
    SetText();

    const bool failed = !file_.error.empty();
    if (failed) {
        SetWindowTextW(message_, (L"\n" + path + L"\n\n" + file_.error).c_str());
    }
    if (failed && GetFocus() == editor_) {
        SetFocus(GetParent(hwnd_));
    }
    ShowWindow(message_, failed ? SW_SHOWNA : SW_HIDE);
    ShowWindow(editor_, failed ? SW_HIDE : SW_SHOWNA);
    ShowWindow(miniMap_.Handle(), !failed && miniMapVisible_ ? SW_SHOWNA : SW_HIDE);
    ShowWindow(hwnd_, hidden_ ? SW_HIDE : SW_SHOWNA);
}

void FileView::SetHidden(bool hidden)
{
    hidden_ = hidden;
    CloseAssistance();
    ShowWindow(hwnd_, hidden || !Visible() ? SW_HIDE : SW_SHOWNA);
}

/// Moves the text of the file into the control.
void FileView::SetText()
{
    search_.Reset();
    linesFiltered_ = false; // SCI_CLEARALL shows all lines
    filterPaused_  = false;
    link_.reset();
    asked_.reset();
    pressed_.reset();
    pairs_.clear();
    CloseAssistance();
    changed_       = false;
    step_.reset();
    KillTimer(hwnd_, kSearchTimer);
    setting_ = true;
    sci_(SCI_SETREADONLY, 0);
    sci_(SCI_CLEARALL);
    sci_(SCI_MARKERDELETEALL, static_cast<uptr_t>(-1)); // the first line would keep them
    ApplyLanguage(sci_, language_, pointSize_);
    miniMap_.Reset();
    sci_(SCI_ADDTEXT, file_.text.size(), file_.text.data());
    // The Tab key indents with what the file has.
    size_t tabs   = 0;
    size_t spaces = 0;
    for (size_t at = 0; at != std::string::npos && tabs + spaces < 500; at = file_.text.find('\n', at)) {
        at += at > 0 || file_.text.starts_with('\n') ? 1 : 0;
        const std::string_view line = std::string_view(file_.text).substr(at, 2);
        tabs += line.starts_with('\t');
        spaces += line == "  ";
    }
    sci_(SCI_SETUSETABS, tabs >= spaces);
    recent_.Reset(std::exchange(file_.text, {}));
    dismissed_.clear();
    sci_(SCI_SETEOLMODE, file_.lineEnds == LineEnds::Lf   ? SC_EOL_LF
                         : file_.lineEnds == LineEnds::Cr ? SC_EOL_CR
                                                          : SC_EOL_CRLF);
    sci_(SCI_EMPTYUNDOBUFFER);
    setting_ = false;
    UpdateReadOnly();

    sci_(SCI_SETSCROLLWIDTH, 1); // grows with the lines that are shown
    sci_(SCI_GOTOPOS, 0);
    sci_(SCI_SETFIRSTVISIBLELINE, 0);
    sci_(SCI_SETXOFFSET, 0);
    UpdateMargins();
    UpdateSymbols();
    UpdateChanges();
    if (findVisible_) {
        Search();
    }
}

/// Puts another text of the same file in place of the present one, also if its encoding is another one. Returns false if
/// there is no text.
bool FileView::ReplaceText(const TextFile& file, const std::string& bytes)
{
    if (!file.error.empty()) {
        return false;
    }
    // ASCII alone does not tell that the encoding is another one now.
    if (!IsAscii(file.text) || file.chosen || file_.chosen || file.byteOrderMark || file_.byteOrderMark) {
        file_.codePage      = file.codePage;
        file_.byteOrderMark = file.byteOrderMark;
    }
    file_.chosen = file.chosen;
    exact_       = EncodeTextFile(file.text, file_) == bytes;
    const std::string present = Text();
    const Difference difference = Compare(present, file.text);
    file_.lineEnds = file.lineEnds;
    if (difference.before == 0 && difference.after == 0) {
        UpdateReadOnly();
        return true;
    }
    DropNextEdit();
    const sptr_t line = sci_(SCI_GETFIRSTVISIBLELINE);
    CloseAssistance();
    // Scintilla would put the marks of all lines that are replaced on the first one.
    std::vector<size_t> breakpoints;
    std::vector<bool> stops;
    for (const size_t number : Breakpoints()) {
        breakpoints.push_back(number - 1);
        stops.push_back((sci_(SCI_MARKERGET, number - 1) & 1 << kBreakpointMarker) != 0);
    }
    setting_ = true;
    sci_(SCI_SETREADONLY, 0);
    sci_(SCI_SETTARGETRANGE, difference.begin, static_cast<sptr_t>(difference.begin + difference.before));
    sci_(SCI_REPLACETARGET, difference.after, file.text.data() + difference.begin);
    sci_(SCI_EMPTYUNDOBUFFER);
    setting_ = false;
    if (!breakpoints.empty()) {
        std::vector<size_t> all = FollowLines(present, file.text, breakpoints);
        std::vector<size_t> bound;
        for (size_t i = 0; i < all.size(); ++i) {
            ++all[i]; // they count from 1
            if (stops[i]) {
                bound.push_back(all[i]);
            }
        }
        SetBreakpoints(all, bound);
    }
    UpdateReadOnly();
    if (GetFocus() == editor_) {
        sci_(SCI_GOTOPOS, difference.begin + difference.after);
    } else {
        sci_(SCI_SETFIRSTVISIBLELINE, static_cast<uptr_t>(line));
    }
    if (findVisible_) {
        Search();
    }
    return true;
}

void FileView::Reread()
{
    if (!HasText()) {
        return;
    }
    const TextPosition caret = Caret();
    State state = GetState();
    if (ReplaceText(Read(path_, base_), base_)) {
        state.caret = state.anchor = PositionOf(caret); // a character may have another number of bytes now
        Restore(state);
        Notify(kStatusChanged);
    }
}

// --- For the debugger ---

void FileView::SetBreakpoints(const std::vector<size_t>& lines, const std::vector<size_t>& bound)
{
    sci_(SCI_MARKERDELETEALL, kBreakpointMarker);
    sci_(SCI_MARKERDELETEALL, kUnboundMarker);
    if (!CanBreak()) {
        return;
    }
    for (const size_t line : lines) {
        if (line > 0) {
            const bool stops = std::ranges::find(bound, line) != bound.end();
            sci_(SCI_MARKERADD, line - 1, stops ? kBreakpointMarker : kUnboundMarker);
        }
    }
}

std::vector<size_t> FileView::Breakpoints() const
{
    constexpr int kMask = 1 << kBreakpointMarker | 1 << kUnboundMarker;
    std::vector<size_t> lines;
    for (sptr_t line = sci_(SCI_MARKERNEXT, 0, kMask); line >= 0; line = sci_(SCI_MARKERNEXT, static_cast<uptr_t>(line) + 1, kMask)) {
        lines.push_back(static_cast<size_t>(line) + 1);
    }
    return lines;
}

void FileView::SetExecution(std::optional<size_t> line, bool inner)
{
    for (const int marker : {kExecutionMarker, kExecutionLine, kCallerMarker, kCallerLine}) {
        sci_(SCI_MARKERDELETEALL, static_cast<uptr_t>(marker));
    }
    if (line && *line > 0 && HasText()) {
        sci_(SCI_MARKERADD, *line - 1, inner ? kExecutionMarker : kCallerMarker);
        sci_(SCI_MARKERADD, *line - 1, inner ? kExecutionLine : kCallerLine);
    }
}

void FileView::SetEvaluate(Evaluate evaluate)
{
    evaluate_ = std::move(evaluate);
    hoverTip_.Close();
    UpdateDwellTime();
}

// --- Editing ---

void FileView::SetEditable(bool editable)
{
    editable_ = editable;
    UpdateReadOnly();
}

void FileView::SetLocked(bool locked)
{
    locked_ = locked;
    UpdateReadOnly();
}

/// Hidden lines could be changed without being seen, so there is no editing while there are some.
void FileView::UpdateReadOnly()
{
    sci_(SCI_SETREADONLY, !HasText() || !editable_ || locked_ || !exact_ || linesFiltered_);
}

std::wstring FileView::ReadOnlyReason() const
{
    return locked_          ? L"Wait until the files are loaded, or cancel that with Escape"
           : !editable_     ? L"A file in an archive cannot be changed"
           : !exact_        ? L"The file has characters that its encoding does not have, and cannot be changed"
           : linesFiltered_ ? L"Only the lines with matches are shown; a double click shows all of them for editing"
                            : L"";
}

std::optional<FileView::Edit> FileView::TakeEdit()
{
    if (!changed_) {
        return std::nullopt;
    }
    std::string after = step_ ? std::move(*step_) : EncodeTextFile(Text(), file_);
    step_.reset();
    changed_ = false;
    if (after == base_) {
        return std::nullopt;
    }
    unsaved_ = std::hash<std::string>()(after);
    Edit edit{std::move(base_), after};
    base_ = std::move(after);
    return edit;
}

/// Scintilla tells where a new step begins, such as after the caret was moved.
void FileView::OnTyped(const SCNotification& change)
{
    if (changed_ && (change.modificationType & SC_STARTACTION)) {
        std::string before = Text();
        const auto at     = static_cast<size_t>(change.position);
        const auto length = static_cast<size_t>(change.length);
        if (change.modificationType & SC_MOD_INSERTTEXT) {
            before.erase(at, length);
        } else {
            before.insert(at, change.text, length);
        }
        step_ = EncodeTextFile(before, file_);
        Notify(kStepDone);
        step_.reset();
    }
    changed_   = true;
    editStale_ = true;
    if (!note_.empty()) {
        Tell({});
    }
    if (findVisible_) {
        SetTimer(hwnd_, kSearchTimer, kSearchDelay, nullptr);
    }
    Notify(kEdited);
}

/// What the encoding of the file does not have is a question mark at once, not only after saving.
void FileView::OnInsertCheck(const SCNotification& change)
{
    const std::string_view text(change.text, static_cast<size_t>(change.length));
    if (const std::string possible = Encodable(text, file_.codePage); possible != text) {
        sci_(SCI_CHANGEINSERTION, possible.size(), possible.data());
        MessageBeep(MB_OK);
    }
}

/// Indents a new line like the one before.
void FileView::OnNewLine()
{
    if (sci_(SCI_GETSELECTIONS) != 1) {
        return;
    }
    const sptr_t caret = sci_(SCI_GETCURRENTPOS);
    const sptr_t line  = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(caret));
    if (line == 0 || caret != sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line))) {
        return;
    }
    const std::string above = TextOf(sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line - 1)),
                                     sci_(SCI_GETLINEENDPOSITION, static_cast<uptr_t>(line - 1)));
    const std::string indent = above.substr(0, std::min(above.find_first_not_of(" \t"), above.size()));
    if (!SplitBraces(indent)) {
        sci_(SCI_REPLACESEL, 0, indent.c_str());
    }
}

POINT FileView::MenuPoint() const
{
    const auto caret = sci_(SCI_GETCURRENTPOS);
    POINT point{static_cast<LONG>(sci_(SCI_POINTXFROMPOSITION, 0, caret)),
                static_cast<LONG>(sci_(SCI_POINTYFROMPOSITION, 0, caret) + sci_(SCI_TEXTHEIGHT))};
    ClientToScreen(editor_, &point);
    return point;
}

/// Ctrl+§, and Ctrl+K with C or U after it, with or without Ctrl. Returns whether the key is one of them.
bool FileView::OnCommentKey(WPARAM key, LPARAM data)
{
    if (key == VK_CONTROL || key == VK_SHIFT || key == VK_MENU) {
        return false;
    }
    const bool control = GetKeyState(VK_CONTROL) < 0;
    const bool others  = GetKeyState(VK_SHIFT) < 0 || GetKeyState(VK_MENU) < 0; // AltGr is Ctrl+Alt
    if (chord_) {
        if (key == 'K' && (HIWORD(data) & KF_REPEAT)) { // still held down
            return true;
        }
        SetChord(false);
        if (!others && (key == 'C' || key == 'U')) {
            Comment(key == 'C' ? CommentCommand::AddBlock : CommentCommand::RemoveBlock);
        } else if (key != VK_ESCAPE) {
            MessageBeep(MB_OK);
        }
        return true;
    }
    if (!control || others) {
        return false;
    }
    if (key == 'K') {
        SetChord(true);
        return true;
    }
    // The key left of the 1 has the § on a Swiss keyboard; on others it is the same key.
    constexpr UINT kLeftOfOne = 0x29;
    if ((HIWORD(data) & (KF_EXTENDED | 0xFF)) == kLeftOfOne ||
        MapVirtualKeyW(static_cast<UINT>(key), MAPVK_VK_TO_CHAR) == L'\u00A7') {
        Comment(CommentCommand::ToggleLines);
        return true;
    }
    return false;
}

void FileView::SetChord(bool begun)
{
    if (chord_ != begun) {
        chord_ = begun;
        Tell(begun ? L"Ctrl+K: C makes a block comment, U removes it" : L"");
    }
}

void FileView::Tell(const std::wstring& note)
{
    note_ = note;
    Notify(kMessage);
}

bool FileView::CanComment(CommentCommand command) const
{
    return HasText() && !sci_(SCI_GETREADONLY) &&
           (command == CommentCommand::ToggleLines ? comments::HasLine(language_) : comments::HasBlock(language_));
}

void FileView::Comment(CommentCommand command)
{
    if (!HasText()) {
        return;
    }
    if (sci_(SCI_GETREADONLY)) {
        Notify(kReadOnly);
        return;
    }
    const auto count = static_cast<size_t>(sci_(SCI_GETSELECTIONS));
    std::vector<comments::Range> ranges;
    for (size_t i = 0; i < count; ++i) {
        ranges.push_back({static_cast<size_t>(sci_(SCI_GETSELECTIONNSTART, i)),
                          static_cast<size_t>(sci_(SCI_GETSELECTIONNEND, i))});
    }
    const std::string text = Text();
    const auto [edits, problem] = command == CommentCommand::ToggleLines ? comments::ToggleLines(language_, text, ranges)
                                  : command == CommentCommand::AddBlock  ? comments::AddBlock(language_, text, ranges)
                                                                         : comments::RemoveBlock(language_, text, ranges);
    if (edits.empty()) {
        Tell(problem.empty() ? L"There is nothing to comment out" : problem);
        MessageBeep(MB_OK);
        return;
    }

    // One change for all of them, as each one is reported.
    const size_t begin = edits.front().at;
    const size_t end   = edits.back().at + edits.back().removed;
    std::string changed;
    size_t at = begin;
    for (const comments::Edit& edit : edits) {
        changed.append(text, at, edit.at - at);
        changed += edit.inserted;
        at = edit.at + edit.removed;
    }
    std::vector<std::pair<sptr_t, sptr_t>> selections; // caret and anchor
    for (size_t i = 0; i < count; ++i) {
        const sptr_t caret  = sci_(SCI_GETSELECTIONNCARET, i);
        const sptr_t anchor = sci_(SCI_GETSELECTIONNANCHOR, i);
        const auto moved = [&edits](sptr_t position, bool after) {
            return static_cast<sptr_t>(comments::Moved(static_cast<size_t>(position), edits, after));
        };
        selections.emplace_back(moved(caret, caret >= anchor), moved(anchor, anchor >= caret));
    }
    const auto main = static_cast<uptr_t>(sci_(SCI_GETMAINSELECTION));
    sci_(SCI_BEGINUNDOACTION);
    sci_(SCI_SETTARGETRANGE, begin, static_cast<sptr_t>(end));
    sci_(SCI_REPLACETARGET, changed.size(), changed.data());
    sci_(SCI_ENDUNDOACTION);
    for (size_t i = 0; i < count; ++i) {
        const auto& [caret, anchor] = selections[i];
        sci_(i == 0 ? SCI_SETSELECTION : SCI_ADDSELECTION, static_cast<uptr_t>(caret), anchor);
    }
    sci_(SCI_SETMAINSELECTION, main);
    sci_(SCI_CHOOSECARETX);
    sci_(SCI_SCROLLCARET);
    if (!note_.empty()) {
        Tell({});
    }
}

/// Inserts the line as one step to undo. The caret and what is to be seen stay.
void FileView::AddInclude(const symbols::Header& header)
{
    code::Insertion line;
    try {
        line = code::IncludeFor(Text(), CaretPosition(), header.name, header.system);
    } catch (const xml::Error& error) {
        Tell(error.Message());
        return;
    }
    const sptr_t top    = sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(sci_(SCI_DOCLINEFROMVISIBLE, static_cast<uptr_t>(sci_(SCI_GETFIRSTVISIBLELINE)))));
    const sptr_t before = sci_(SCI_GETLINECOUNT);
    sci_(SCI_BEGINUNDOACTION);
    sci_(SCI_INSERTTEXT, line.at, line.text.c_str());
    sci_(SCI_ENDUNDOACTION);
    if (static_cast<sptr_t>(line.at) <= top && top > 0) {
        sci_(SCI_LINESCROLL, 0, sci_(SCI_GETLINECOUNT) - before);
    }
    Tell(L"Added " + IncludeText(header));
}

void FileView::ShowEditMenu(POINT point)
{
    if (point.x == -1 && point.y == -1) { // opened with the keyboard
        point = MenuPoint();
    }
    const bool writable = !sci_(SCI_GETREADONLY);
    const bool selected = !sci_(SCI_GETSELECTIONEMPTY);
    HMENU menu = CreatePopupMenu();
    const auto add = [menu](UINT id, const wchar_t* text, bool enabled) {
        AppendMenuW(menu, MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED), id, text);
    };
    constexpr UINT kAddInclude = 50000; // and following, for this menu only
    symbols::MissingHeaders missing;
    if (language_ == Language::Cpp && writable && knowledge_.missing) {
        missing = knowledge_.missing(CaretPosition());
        for (size_t i = 0; i < missing.headers.size(); ++i) {
            add(kAddInclude + static_cast<UINT>(i), (L"Add " + IncludeText(missing.headers[i])).c_str(), true);
        }
        if (!missing.unknown.empty()) {
            add(0, (L"Still looking for the header of " + FromUtf8(missing.unknown)).c_str(), false);
        }
        if (!missing.headers.empty() || !missing.unknown.empty()) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
    }
    add(IDM_EDIT_UNDO, L"&Undo\tCtrl+Z", writable);
    add(IDM_EDIT_REDO, L"&Redo\tCtrl+Y", writable);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    add(SCI_CUT, L"Cu&t\tCtrl+X", writable && selected);
    add(SCI_COPY, L"&Copy\tCtrl+C", selected);
    add(SCI_PASTE, L"&Paste\tCtrl+V", writable && sci_(SCI_CANPASTE));
    add(SCI_CLEAR, L"&Delete\tDel", writable && selected);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    add(SCI_SELECTALL, L"Select &All\tCtrl+A", true);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    if (language_ == Language::Cpp) {
        add(IDM_EDIT_SUGGEST, L"Suggestions\tCtrl+Space", CanSuggest());
        add(IDM_CLAUDE_CONTINUE, L"Contin&ue with Claude\tCtrl+Enter", CanSuggest());
        add(IDM_CLAUDE_EDIT, L"Ne&xt Change with Claude\tCtrl+Shift+Enter", CanSuggest());
        add(IDM_EDIT_PARAMETERS, L"Parameters\tCtrl+Shift+Space", HasParameters());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        add(IDM_GO_TO_SYMBOL, L"&Go to Definition or Declaration\tAlt+G", true);
        add(IDM_FIND_REFERENCES, L"Find &References\tShift+Alt+F", true);
        if (evaluate_) {
            add(IDM_DEBUG_RUN_TO, L"Run to C&ursor\tF4", true);
            add(IDM_DEBUG_WATCH, L"Add &Watch", true);
        }
        add(IDM_GO_TO_OTHER_FILE, L"Switch between Header and S&ource\tAlt+O", true);
        add(IDM_GO_TO_FORM, L"Switch between &Form and Source\tF12", true);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        const auto addPopup = [&](const wchar_t* title, std::initializer_list<std::pair<UINT, const wchar_t*>> entries) {
            HMENU inner = CreatePopupMenu(); // the menu destroys it
            for (const auto& [id, text] : entries) {
                const bool enabled = writable && (selected || id != IDM_REFACTOR_EXTRACT);
                AppendMenuW(inner, MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED), id, text);
            }
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(inner), title);
        };
        addPopup(L"Refac&tor", {{IDM_REFACTOR_RENAME, L"&Rename...\tShift+Alt+R"},
                                {IDM_REFACTOR_SIGNATURE, L"&Change Signature...\tShift+Alt+C"},
                                {IDM_REFACTOR_EXTRACT, L"&Extract Function...\tShift+Alt+E"}});
        addPopup(L"D&ocument with Claude", {{IDM_DOCUMENT_SYMBOL, L"&Symbol...\tShift+Alt+D"},
                                            {IDM_DOCUMENT_FILE, L"&File..."},
                                            {IDM_DOCUMENT_CODE, L"&Comment Code..."}});
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    add(IDM_CHAT_SELECTION, L"Send Selection to Claude", selected);
    if (language_ == Language::Cpp) {
        add(IDM_CHAT_FUNCTION, L"Send Function to Claude", true);
    }
    add(IDM_CHAT_FILE, L"Send File to Claude", true);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    add(IDM_HELP_TOPIC, L"C++Builder &Help\tF1", true);
    const auto command = static_cast<UINT>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr));
    DestroyMenu(menu);
    if (command >= kAddInclude && command - kAddInclude < missing.headers.size()) {
        AddInclude(missing.headers[command - kAddInclude]);
    } else if (command == IDM_DEBUG_RUN_TO || command == IDM_DEBUG_WATCH || command == IDM_EDIT_UNDO || command == IDM_EDIT_REDO || command == IDM_HELP_TOPIC ||
        command == IDM_GO_TO_SYMBOL || command == IDM_FIND_REFERENCES || command == IDM_GO_TO_OTHER_FILE ||
        command == IDM_GO_TO_FORM || command == IDM_CHAT_SELECTION || command == IDM_CHAT_FUNCTION ||
        command == IDM_CHAT_FILE || (command >= IDM_REFACTOR_RENAME && command <= IDM_DOCUMENT_CODE)) {
        SendMessageW(GetParent(hwnd_), WM_COMMAND, command, 0);
    } else if (command == IDM_EDIT_SUGGEST) {
        Suggest();
    } else if (command == IDM_CLAUDE_CONTINUE) {
        Continue();
    } else if (command == IDM_CLAUDE_EDIT) {
        SuggestEdit();
    } else if (command == IDM_EDIT_PARAMETERS) {
        ShowParameters();
    } else if (command == SCI_COPY) {
        SendMessageW(editor_, WM_COPY, 0, 0); // without hidden lines
    } else if (command != 0) {
        sci_(command);
    }
}

// --- Ctrl+click ---

std::optional<FileView::Range> FileView::OperatorAt(sptr_t position)
{
    if (!asked_ || asked_->position != position) {
        asked_ = Asked{position, std::nullopt};
        if (const auto found = findOperator_ ? findOperator_(static_cast<size_t>(position)) : std::nullopt) {
            asked_->link = Range{static_cast<sptr_t>(found->first), static_cast<sptr_t>(found->second)};
        }
    }
    return asked_->link;
}

/// The name or the operator at the point, or all of an #include. Nothing in a comment or a string, or for a keyword.
std::optional<FileView::Range> FileView::LinkAt(POINT point)
{
    if (language_ != Language::Cpp || !HasText()) {
        return std::nullopt;
    }
    const sptr_t position = sci_(SCI_CHARPOSITIONFROMPOINTCLOSE, static_cast<uptr_t>(point.x), point.y);
    if (position < 0) {
        return std::nullopt;
    }
    const sptr_t line  = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(position));
    const sptr_t first = sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line));
    const std::string text = TextOf(first, sci_(SCI_GETLINEENDPOSITION, static_cast<uptr_t>(line)));
    const auto at = static_cast<size_t>(position - first);
    if (at >= text.size()) {
        return std::nullopt;
    }
    size_t word = text.find_first_not_of(" \t");
    const bool directive = text[word] == '#';
    if (directive) {
        word = text.find_first_not_of(" \t", word + 1);
        if (word != std::string::npos && text.compare(word, 7, "include") == 0) {
            const size_t open  = text.find_first_of("<\"", word);
            const size_t close = open == std::string::npos ? open : text.find(text[open] == '<' ? '>' : '"', open + 1);
            return close != std::string::npos && at >= open && at <= close
                       ? std::optional(Range{first + static_cast<sptr_t>(open), first + static_cast<sptr_t>(close + 1)})
                       : std::nullopt;
        }
    }
    const sptr_t style = sci_(SCI_GETSTYLEINDEXAT, static_cast<uptr_t>(position));
    const Range range{sci_(SCI_WORDSTARTPOSITION, static_cast<uptr_t>(position), 1),
                      sci_(SCI_WORDENDPOSITION, static_cast<uptr_t>(position), 1)};
    if (style == SCE_C_OPERATOR || (style == SCE_C_WORD && TextOf(range.start, range.end) == "operator")) {
        return OperatorAt(position);
    }
    if (style != SCE_C_IDENTIFIER && style != SCE_C_PREPROCESSOR && style != SCE_C_GLOBALCLASS && style != SCE_C_WORD2) {
        return std::nullopt;
    }
    const auto letter = [](char c) { return IsCharAlphaA(c) || c == '_' || static_cast<unsigned char>(c) >= 0x80; };
    if (range.start >= range.end || !letter(text[static_cast<size_t>(range.start - first)]) ||
        (directive && range.start == first + static_cast<sptr_t>(word))) {
        return std::nullopt;
    }
    return range;
}

void FileView::SetLink(const std::optional<Range>& link)
{
    if (link == link_) {
        return;
    }
    const sptr_t indicator = sci_(SCI_GETINDICATORCURRENT);
    sci_(SCI_SETINDICATORCURRENT, kLinkIndicator);
    if (link_) {
        sci_(SCI_INDICATORCLEARRANGE, 0, sci_(SCI_GETLENGTH));
    }
    if (link) {
        sci_(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(link->start), link->end - link->start);
    }
    sci_(SCI_SETINDICATORCURRENT, static_cast<uptr_t>(indicator));
    link_ = link;
}

/// What is under the mouse, if only Ctrl is held.
void FileView::UpdateLink()
{
    POINT point{};
    GetCursorPos(&point);
    const bool over = WindowFromPoint(point) == editor_;
    ScreenToClient(editor_, &point);
    const bool control = GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_SHIFT) >= 0 && GetKeyState(VK_MENU) >= 0;
    SetLink(over && control ? LinkAt(point) : std::nullopt);
}

void FileView::FollowLink()
{
    const Range link = pressed_->link;
    pressed_.reset();
    ReleaseCapture();
    SetLink(std::nullopt);
    sci_(SCI_SETEMPTYSELECTION, static_cast<uptr_t>(link.start)); // where Back returns to
    sci_(SCI_CHOOSECARETX);
    Notify(kFollow);
}

/// The mouse with Ctrl goes to what a name stands for. In Scintilla it adds a selection, which remains so if the mouse is
/// dragged or if there is no name.
///
/// @return Nothing if Scintilla is to get the message.
std::optional<LRESULT> FileView::OnLinkMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    const auto point = [lParam] { return POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; };
    switch (msg) {
    case WM_LBUTTONDOWN:
        if ((wParam & (MK_CONTROL | MK_SHIFT)) == MK_CONTROL && GetKeyState(VK_MENU) >= 0) {
            if (const std::optional<Range> link = LinkAt(point())) {
                SetChord(false);
                SetFocus(editor_);
                pressed_ = Press{wParam, lParam, *link};
                SetCapture(editor_);
                return 0;
            }
        }
        break;
    case WM_MOUSEMOVE:
        if (pressed_) {
            const Press press = *pressed_;
            if (std::abs(GET_X_LPARAM(lParam) - GET_X_LPARAM(press.lParam)) < GetSystemMetrics(SM_CXDRAG) &&
                std::abs(GET_Y_LPARAM(lParam) - GET_Y_LPARAM(press.lParam)) < GetSystemMetrics(SM_CYDRAG)) {
                return 0;
            }
            pressed_.reset();
            SetLink(std::nullopt);
            DefSubclassProc(editor_, WM_LBUTTONDOWN, press.wParam, press.lParam);
            break;
        }
        if (link_ || (wParam & MK_CONTROL)) {
            const LRESULT result = DefSubclassProc(editor_, msg, wParam, lParam);
            if (wParam & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)) {
                SetLink(std::nullopt);
            } else {
                UpdateLink();
            }
            if (link_) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
            }
            return result;
        }
        break;
    case WM_LBUTTONUP:
        if (pressed_) {
            FollowLink();
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        pressed_.reset();
        break;
    case WM_SETCURSOR:
        if (link_ && LOWORD(lParam) == HTCLIENT) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (!(HIWORD(lParam) & KF_REPEAT)) {
            asked_.reset(); // the text or the symbols may be other ones now
        }
        if (wParam == VK_CONTROL) {
            if (!link_ && !(HIWORD(lParam) & KF_REPEAT)) {
                UpdateLink();
            }
        } else {
            SetLink(std::nullopt);
        }
        break;
    case WM_KEYUP:
    case WM_MOUSELEAVE:
    case WM_MOUSEWHEEL:
    case WM_KILLFOCUS:
        SetLink(std::nullopt);
        break;
    default:
        break;
    }
    return std::nullopt;
}

/// The end of the line if it is shorter.
sptr_t FileView::PositionOf(const TextPosition& position) const
{
    const sptr_t line  = std::min(static_cast<sptr_t>(position.line), sci_(SCI_GETLINECOUNT) - 1);
    const sptr_t first = sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line));
    const sptr_t last  = sci_(SCI_GETLINEENDPOSITION, static_cast<uptr_t>(line));
    const sptr_t found = sci_(SCI_POSITIONRELATIVECODEUNITS, static_cast<uptr_t>(first),
                              static_cast<sptr_t>(position.column)); // 0 beyond the end of the text
    return found < first ? last : std::min(found, last);
}

void FileView::Reveal(const TextPosition& position)
{
    if (!HasText()) {
        return;
    }
    if (linesFiltered_) { // the line may be hidden
        filterPaused_ = true;
        UpdateLineFilter();
        UpdateFindStatus();
    }
    const sptr_t start = PositionOf(position);
    const sptr_t line  = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(start));
    const sptr_t end   = sci_(SCI_POSITIONRELATIVECODEUNITS, static_cast<uptr_t>(start),
                              static_cast<sptr_t>(position.length));
    sci_(SCI_ENSUREVISIBLEENFORCEPOLICY, static_cast<uptr_t>(line));
    sci_(SCI_SETSEL, static_cast<uptr_t>(start), std::max(start, end));
    sci_(SCI_SCROLLRANGE, static_cast<uptr_t>(std::max(start, end)), start);
}

void FileView::Reveal(size_t begin, size_t end)
{
    if (!HasText()) {
        return;
    }
    if (linesFiltered_) { // the line may be hidden
        filterPaused_ = true;
        UpdateLineFilter();
        UpdateFindStatus();
    }
    sci_(SCI_ENSUREVISIBLEENFORCEPOLICY, static_cast<uptr_t>(sci_(SCI_LINEFROMPOSITION, begin)));
    sci_(SCI_SETSEL, end, static_cast<sptr_t>(begin));
    sci_(SCI_SCROLLRANGE, end, static_cast<sptr_t>(begin));
}

bool FileView::Rearrange(const outline::Change& change)
{
    if (!HasText() || sci_(SCI_GETREADONLY)) {
        Notify(kReadOnly);
        return false;
    }
    // Scintilla would leave them where the text was replaced.
    std::vector<std::pair<int, size_t>> markers; // with the place where the line begins then
    for (const int marker : {kBreakpointMarker, kUnboundMarker}) {
        for (sptr_t line = sci_(SCI_MARKERNEXT, 0, sptr_t{1} << marker); line >= 0;
             line = sci_(SCI_MARKERNEXT, static_cast<uptr_t>(line) + 1, sptr_t{1} << marker)) {
            markers.emplace_back(marker, change.Moved(static_cast<size_t>(sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line)))));
        }
    }
    sci_(SCI_BEGINUNDOACTION);
    sci_(SCI_SETTARGETRANGE, change.begin, static_cast<sptr_t>(change.end));
    sci_(SCI_REPLACETARGET, change.text.size(), change.text.data());
    sci_(SCI_ENDUNDOACTION);
    for (const int marker : {kBreakpointMarker, kUnboundMarker}) {
        sci_(SCI_MARKERDELETEALL, static_cast<uptr_t>(marker));
    }
    for (const auto& [marker, place] : markers) {
        sci_(SCI_MARKERADD, static_cast<uptr_t>(sci_(SCI_LINEFROMPOSITION, place)), marker);
    }
    Reveal(change.at, change.at);
    return true;
}

FileView::State FileView::GetState() const
{
    State state;
    state.anchor = sci_(SCI_GETANCHOR);
    state.caret  = sci_(SCI_GETCURRENTPOS);
    state.line   = sci_(SCI_DOCLINEFROMVISIBLE, static_cast<uptr_t>(sci_(SCI_GETFIRSTVISIBLELINE)));
    state.offset = static_cast<int>(sci_(SCI_GETXOFFSET));
    for (sptr_t line = sci_(SCI_CONTRACTEDFOLDNEXT, 0); line >= 0;
         line = sci_(SCI_CONTRACTEDFOLDNEXT, static_cast<uptr_t>(line + 1))) {
        state.folded.push_back(line);
    }
    return state;
}

void FileView::Restore(const State& state)
{
    if (!HasText()) {
        return;
    }
    if (!state.folded.empty() && !linesFiltered_) {
        sci_(SCI_COLOURISE, 0, -1); // which tells where the text can be folded
        for (const sptr_t line : state.folded) {
            if (sci_(SCI_GETFOLDLEVEL, static_cast<uptr_t>(line)) & SC_FOLDLEVELHEADERFLAG) {
                sci_(SCI_FOLDLINE, static_cast<uptr_t>(line), SC_FOLDACTION_CONTRACT);
            }
        }
    }
    const sptr_t length = sci_(SCI_GETLENGTH);
    sci_(SCI_SETSELECTION, static_cast<uptr_t>(std::min(state.caret, length)), std::min(state.anchor, length));
    sci_(SCI_CHOOSECARETX);
    if (!linesFiltered_) {
        const sptr_t line = std::min(state.line, sci_(SCI_GETLINECOUNT) - 1);
        sci_(SCI_SETFIRSTVISIBLELINE, static_cast<uptr_t>(sci_(SCI_VISIBLEFROMDOCLINE, static_cast<uptr_t>(line))));
        sci_(SCI_SETXOFFSET, static_cast<uptr_t>(state.offset));
    }
}

TextPosition FileView::Caret() const
{
    const sptr_t position = sci_(SCI_GETCURRENTPOS);
    const sptr_t line     = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(position));
    const sptr_t first    = sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line));
    return {static_cast<size_t>(line), static_cast<size_t>(sci_(SCI_COUNTCODEUNITS, static_cast<uptr_t>(first), position)), 0};
}

void FileView::Clear()
{
    if (!Visible()) {
        return;
    }
    if (IsChild(hwnd_, GetFocus())) {
        SetFocus(GetParent(hwnd_));
    }
    path_.clear();
    original_.reset();
    unsaved_.reset();
    file_ = {};
    base_.clear();
    language_ = Language::None;
    SetText();
    ShowWindow(hwnd_, SW_HIDE);
}

std::pair<size_t, size_t> FileView::EncodingPlace() const
{
    const std::wstring text = Description();
    const size_t begin = std::min(text.find(kSeparator), text.size());
    const size_t end   = std::min(text.rfind(kSeparator), text.size());
    return begin < end ? std::pair(begin + std::size(kSeparator) - 1, end) : std::pair(text.size(), text.size());
}

std::wstring FileView::Description() const
{
    if (!HasText()) {
        return {};
    }
    const wchar_t* lineEnds = file_.lineEnds == LineEnds::CrLf ? L"CRLF"
                              : file_.lineEnds == LineEnds::Lf ? L"LF"
                              : file_.lineEnds == LineEnds::Cr ? L"CR"
                                                               : L"Mixed line ends";
    return LanguageName(language_) + std::wstring(kSeparator) + EncodingName(file_) + kSeparator + lineEnds;
}

void FileView::Notify(int code) const
{
    SendMessageW(GetParent(hwnd_), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(hwnd_), code),
                 reinterpret_cast<LPARAM>(hwnd_));
}

/// The index of Scintilla has the characters before the line, so only the line itself is counted.
sptr_t FileView::CharactersBefore(sptr_t position) const
{
    const auto line  = static_cast<uptr_t>(sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(position)));
    const auto start = static_cast<uptr_t>(sci_(SCI_POSITIONFROMLINE, line));
    return sci_(SCI_INDEXPOSITIONFROMLINE, line, SC_LINECHARACTERINDEX_UTF32) +
           sci_(SCI_COUNTCHARACTERS, start, position);
}

std::pair<size_t, size_t> FileView::CaretPlace() const
{
    const sptr_t caret = sci_(SCI_GETCURRENTPOS);
    const sptr_t line  = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(caret));
    const sptr_t start = sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line));
    return {static_cast<size_t>(line) + 1,
            static_cast<size_t>(sci_(SCI_COUNTCHARACTERS, static_cast<uptr_t>(start), caret)) + 1};
}

std::wstring FileView::SelectedText() const
{
    std::string text(static_cast<size_t>(sci_(SCI_GETSELTEXT)) + 1, '\0'); // with the terminator
    sci_(SCI_GETSELTEXT, 0, text.data());
    return FromUtf8(text.c_str());
}

/// As in ClipWatch: lines and columns count from 1, and a tab is one column.
std::wstring FileView::SelectionText() const
{
    if (!HasText()) {
        return {};
    }
    const auto lineOf   = [this](sptr_t position) { return sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(position)); };
    const auto startOf  = [this](sptr_t line) { return sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line)); };
    const auto columnOf = [&](sptr_t position) {
        return sci_(SCI_COUNTCHARACTERS, static_cast<uptr_t>(startOf(lineOf(position))), position) + 1;
    };
    const auto counted = [](sptr_t count, const wchar_t* noun) {
        return std::format(L"{} {}{}", count, noun, count == 1 ? L"" : L"s");
    };

    // All of them together: a rectangle or Ctrl+click makes several.
    sptr_t first      = 0;
    sptr_t last       = 0;
    sptr_t characters = 0;
    sptr_t lines      = 0;
    sptr_t ranges     = 0;
    const sptr_t count = sci_(SCI_GETSELECTIONS);
    for (sptr_t i = 0; i < count; ++i) {
        const sptr_t start = sci_(SCI_GETSELECTIONNSTART, static_cast<uptr_t>(i));
        const sptr_t end   = sci_(SCI_GETSELECTIONNEND, static_cast<uptr_t>(i));
        if (end <= start) {
            continue;
        }
        first = ranges == 0 ? start : std::min(first, start);
        last  = std::max(last, end);
        ++ranges;
        characters += CharactersBefore(end) - CharactersBefore(start);
        // A selection that ends at the start of a line has nothing of it.
        const sptr_t endLine = lineOf(end);
        lines += endLine - lineOf(start) + (startOf(endLine) == end ? 0 : 1);
    }

    if (ranges == 0) {
        const sptr_t caret = sci_(SCI_GETCURRENTPOS);
        return std::format(L"Ln {}, Col {}", lineOf(caret) + 1, columnOf(caret));
    }
    std::wstring text = std::format(L"Ln {}, Col {}\u2013", lineOf(first) + 1, columnOf(first));
    if (lineOf(first) == lineOf(last)) {
        text += std::to_wstring(columnOf(last));
    } else {
        text.insert(text.size() - 1, L" ");
        text += std::format(L" Ln {}, Col {}", lineOf(last) + 1, columnOf(last));
    }
    return text + L"  (" + (ranges > 1 ? counted(ranges, L"selection") + L", " : L"") +
           counted(characters, L"character") + L", " + counted(lines, L"line") + L")";
}

int FileView::ZoomPercent() const
{
    const int zoomed = std::max(pointSize_ + Zoom(), 2); // Scintilla draws nothing smaller
    return (zoomed * 100 + pointSize_ / 2) / pointSize_;
}

void FileView::ShowZoomMenu(POINT point)
{
    enum : UINT { kIn = 1, kOut, kPercent = 100 };
    constexpr int kPercents[]{50, 75, 100, 150, 200};
    // Scintilla zooms by points, so this is the nearest size.
    const auto pointsFor = [this](int percent) {
        return static_cast<int>(std::lround(pointSize_ * (percent - 100) / 100.0));
    };
    const int zoom = Zoom();
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (zoom < kMaxZoom ? MF_ENABLED : MF_GRAYED), kIn, L"Zoom &In\tCtrl++");
    AppendMenuW(menu, MF_STRING | (zoom > kMinZoom ? MF_ENABLED : MF_GRAYED), kOut, L"Zoom &Out\tCtrl+-");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (const int percent : kPercents) {
        const std::wstring text = std::format(L"&{}%{}", percent, percent == 100 ? L"\tCtrl+0" : L"");
        const UINT id = kPercent + static_cast<UINT>(percent);
        AppendMenuW(menu, MF_STRING, id, text.c_str());
        if (pointsFor(percent) == zoom) {
            CheckMenuRadioItem(menu, id, id, id, MF_BYCOMMAND);
        }
    }
    const auto command = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_BOTTOMALIGN,
                                                          point.x, point.y, 0, hwnd_, nullptr));
    DestroyMenu(menu);
    if (command == kIn || command == kOut) {
        SetZoom(zoom + (command == kIn ? 1 : -1));
    } else if (command > kPercent) {
        SetZoom(pointsFor(static_cast<int>(command - kPercent)));
    }
}

void FileView::SetFont(HFONT font, UINT dpi)
{
    // From the message font, in points and thus independent of the DPI.
    LOGFONTW info{};
    if (GetObjectW(font, sizeof(info), &info)) {
        pointSize_ = std::max(8, MulDiv(std::abs(info.lfHeight), 72, static_cast<int>(dpi))) + kLarger;
    }
    dpi_ = dpi;
    SendMessageW(message_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    // With the first version of per-monitor DPI, Windows tells only the top-level window.
    SendMessageW(editor_, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), 0);
    ApplyStyles(sci_, language_, pointSize_);
    miniMap_.Reset();
    symbolBar_.SetFont(font, dpi);
    CloseAssistance();
    list_.SetFont(font, dpi);
    callTip_.SetFont(font, dpi);
    hoverTip_.SetFont(font, dpi);
    find_.SetFont(font, dpi);
    UpdateMargins();
    Layout();
}

void FileView::SetOptions(const TextOptions& options)
{
    ApplyOptions(sci_, options);
    miniMap_.Reset(); // for the width of the tabs
}

void FileView::ApplyTheme()
{
    ApplyStyles(sci_, language_, pointSize_);
    miniMap_.Reset();
    Theme::ApplyToControl(editor_); // the scroll bars
    symbolBar_.ApplyTheme();
    list_.ApplyTheme();
    callTip_.ApplyTheme();
    hoverTip_.ApplyTheme();
    find_.ApplyTheme();
    InvalidateRect(message_, nullptr, TRUE);
}

void FileView::Move(const RECT& area)
{
    MoveWindow(hwnd_, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top),
               TRUE);
}

void FileView::Layout()
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int width  = client.right;
    const int bar    = symbolsVisible_ ? symbolBar_.Height() : 0;
    const int top    = bar + (findVisible_ ? find_.Height() : 0);
    const int height = std::max(0L, client.bottom - top);
    const bool editDue = KillTimer(hwnd_, kEditTimer) != FALSE; // the bar with the symbols can appear right after typing
    CloseAssistance();
    if (editDue) {
        EditSoon();
    }
    if (symbolsVisible_) {
        MoveWindow(symbolBar_.Handle(), 0, 0, width, bar, TRUE);
    }
    if (findVisible_) {
        MoveWindow(find_.Handle(), 0, bar, width, top - bar, TRUE);
    }
    MoveWindow(message_, 0, top, width, height, TRUE);
    if (!miniMapVisible_) {
        miniMapEdge_ = {};
        MoveWindow(editor_, 0, top, width, height, TRUE);
        return;
    }
    // In a narrow view the minimap gives way first, but not completely.
    const int map  = std::min(Scale(miniMapWidth_), std::max(Scale(kMinMiniMapWidth), width - Scale(kMinEditorWidth)));
    const int edge = std::max(0, width - map - 1);
    MoveWindow(editor_, 0, top, edge, height, TRUE);
    MoveWindow(miniMap_.Handle(), edge + 1, top, map, height, TRUE);
    miniMap_.SetGrip(Scale(kMiniMapGrip));
    miniMapEdge_ = {edge, top, edge + 1 + Scale(kMiniMapGrip), top + height};
}

void FileView::OnNotify(const NMHDR& header)
{
    const auto& notification = reinterpret_cast<const SCNotification&>(header);
    switch (header.code) {
    case SCN_UPDATEUI:
        if (notification.updated & (SC_UPDATE_SELECTION | SC_UPDATE_CONTENT)) {
            ForgetPairs();
            HighlightBraces();
            HighlightSelectedWord();
            UpdateSymbolCaret();
            Notify(kStatusChanged);
        }
        if (notification.updated & SC_UPDATE_CONTENT) {
            UpdateMargins();
        }
        OnCaretMoved((notification.updated & (SC_UPDATE_V_SCROLL | SC_UPDATE_H_SCROLL)) != 0);
        break;
    case SCN_PAINTED: // after everything that changes the visible lines
        miniMap_.Update();
        break;
    case SCN_MODIFIED:
        if (notification.modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)) {
            MovePairs(notification);
            miniMap_.Reset();
            searchStale_ = true;
            symbolsStale_ = true;
            SetTimer(hwnd_, kSymbolTimer, kSymbolDelay, nullptr);
            if (original_) {
                SetTimer(hwnd_, kChangeTimer, kChangeDelay, nullptr);
            }
            if (!setting_) {
                OnTyped(notification);
            }
        } else if ((notification.modificationType & SC_MOD_INSERTCHECK) && !setting_) {
            OnInsertCheck(notification);
        }
        break;
    case SCN_CHARADDED:
        if (notification.ch == (sci_(SCI_GETEOLMODE) == SC_EOL_CR ? '\r' : '\n')) {
            OnNewLine();
        }
        CloseTyped(notification.ch);
        OnCharacter(notification.ch);
        break;
    case SCN_MARGINCLICK:
        if (notification.margin == static_cast<int>(kBreakpointMargin)) {
            sci_(SCI_GOTOPOS, static_cast<uptr_t>(notification.position));
            Notify(kBreakpoint);
        }
        break;
    case SCN_DWELLSTART:
        OnHover(notification.position);
        break;
    case SCN_DWELLEND:
        hoverTip_.Close();
        break;
    case SCN_MODIFYATTEMPTRO:
        Notify(kReadOnly);
        break;
    case SCN_FOCUSOUT:
        CloseAssistance();
        Notify(kLeft);
        break;
    case SCN_DOUBLECLICK:
        if (linesFiltered_ || filterPaused_) { // once Scintilla is done with the click
            PostMessageW(hwnd_, kToggleFilterMessage, static_cast<WPARAM>(notification.line), 0);
        }
        break;
    case SCN_ZOOM:
        UpdateMargins();
        Notify(kStatusChanged);
        break;
    default:
        break;
    }
}

/// Makes room for the digits of the last line, at least three.
void FileView::UpdateMargins()
{
    const std::string digits(std::max<size_t>(3, std::to_string(sci_(SCI_GETLINECOUNT)).size()), '9');
    sci_(SCI_SETMARGINWIDTHN, kBreakpointMargin, CanBreak() ? Scale(kBreakpointMarginWidth) : 0);
    sci_(SCI_SETMARGINWIDTHN, kChangeMargin, HasText() ? Scale(kChangeMarginWidth) : 0);
    sci_(SCI_SETMARGINWIDTHN, kNumberMargin, sci_(SCI_TEXTWIDTH, STYLE_LINENUMBER, ("_" + digits).c_str()));
    // Unfolding would show lines that the filter hides.
    sci_(SCI_SETMARGINWIDTHN, kFoldMargin, linesFiltered_ ? 0 : Scale(kFoldMarginWidth));
}

void FileView::SetOriginal(std::shared_ptr<const vc::Original> original)
{
    if (original && !HasText()) {
        return;
    }
    if (original == original_ || (original && original_ && original->text == original_->text)) {
        original_ = std::move(original); // it may treat the text in another way, but that is rare
        return;
    }
    original_ = std::move(original);
    UpdateChanges();
}

/// Compares the text and sets the marks. Until the next time they move along with their lines.
void FileView::UpdateChanges()
{
    KillTimer(hwnd_, kChangeTimer);
    changes_ = original_ ? CompareLines(original_->text, original_->normalize(Text())) : std::vector<LineChange>();
    sci_(SCI_MARKERDELETEALL, kAddedMarker);
    sci_(SCI_MARKERDELETEALL, kModifiedMarker);
    sci_(SCI_MARKERDELETEALL, kRemovedMarker);
    const auto last = static_cast<size_t>(sci_(SCI_GETLINECOUNT) - 1);
    for (const LineChange& change : changes_) {
        if (change.afterCount == 0) {
            sci_(SCI_MARKERADD, std::min(change.after, last), kRemovedMarker);
        }
        for (size_t i = 0; i < change.afterCount; ++i) {
            sci_(SCI_MARKERADD, change.after + i, change.beforeCount == 0 ? kAddedMarker : kModifiedMarker);
        }
    }
    InvalidateRect(miniMap_.Handle(), nullptr, FALSE);
    if (original_ || !changes_.empty()) {
        Notify(kStatusChanged);
    }
}

bool FileView::GoToChange(bool forward)
{
    if (!HasText() || !original_) {
        return false;
    }
    UpdateChanges(); // the last keys may not be in them yet
    const auto caret = static_cast<size_t>(sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(sci_(SCI_GETCURRENTPOS))));
    const auto last  = static_cast<size_t>(sci_(SCI_GETLINECOUNT) - 1);
    const auto place = [last](const LineChange& change) { return std::min(change.after, last); };
    if (forward) {
        const auto next = std::ranges::upper_bound(changes_, caret, {}, place);
        if (next == changes_.end()) {
            return false;
        }
        Reveal({place(*next), 0, 0});
    } else {
        const auto next = std::ranges::lower_bound(changes_, caret, {}, place);
        if (next == changes_.begin()) {
            return false;
        }
        Reveal({place(*(next - 1)), 0, 0});
    }
    // Not at the edge of the window, where the lines after it would not be seen.
    sci_(SCI_VERTICALCENTRECARET);
    return true;
}

void FileView::HighlightBraces()
{
    const auto isBrace = [this](sptr_t position) {
        const auto c = static_cast<char>(sci_(SCI_GETCHARAT, static_cast<uptr_t>(position)));
        return c != '\0' && std::string_view("()[]{}").find(c) != std::string_view::npos;
    };
    sptr_t caret = sci_(SCI_GETCURRENTPOS);
    if (!isBrace(caret) && caret > 0 && isBrace(caret - 1)) {
        --caret;
    }
    if (!isBrace(caret)) {
        sci_(SCI_BRACEHIGHLIGHT, static_cast<uptr_t>(INVALID_POSITION), INVALID_POSITION);
        return;
    }
    const sptr_t match = sci_(SCI_BRACEMATCH, static_cast<uptr_t>(caret));
    if (match == INVALID_POSITION) {
        sci_(SCI_BRACEBADLIGHT, static_cast<uptr_t>(caret));
    } else {
        sci_(SCI_BRACEHIGHLIGHT, static_cast<uptr_t>(caret), match);
    }
}

/// Marks the other occurrences if the selection is one whole word.
void FileView::HighlightSelectedWord()
{
    const sptr_t length = sci_(SCI_GETLENGTH);
    sci_(SCI_SETINDICATORCURRENT, kWordIndicator);
    sci_(SCI_INDICATORCLEARRANGE, 0, length);

    const sptr_t start = sci_(SCI_GETSELECTIONSTART);
    const sptr_t end   = sci_(SCI_GETSELECTIONEND);
    if (length > kMaxWordSearch || sci_(SCI_GETSELECTIONS) != 1 || end - start < 2 || end - start > 200 ||
        sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(start)) != sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(end)) ||
        !sci_(SCI_ISRANGEWORD, static_cast<uptr_t>(start), end)) {
        return;
    }
    const std::string word = TextOf(start, end);

    sci_(SCI_SETSEARCHFLAGS, SCFIND_MATCHCASE | SCFIND_WHOLEWORD);
    sptr_t position = 0;
    for (int count = 0; count < kMaxWordMatches; ++count) {
        sci_(SCI_SETTARGETRANGE, static_cast<uptr_t>(position), length);
        const sptr_t from = sci_(SCI_SEARCHINTARGET, word.size(), word.c_str());
        if (from < 0) {
            break;
        }
        position = sci_(SCI_GETTARGETEND);
        sci_(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(from), position - from);
    }
}

// --- Symbols ---

/// Reads them from the text as it is now. The bar is there only if there are some.
void FileView::UpdateSymbols()
{
    KillTimer(hwnd_, kSymbolTimer);
    symbolsStale_ = false;
    const bool possible = HasText() && symbols::IsCppFile(path_) && sci_(SCI_GETLENGTH) <= kMaxSymbolText;
    symbolBar_.SetSymbols(possible ? symbols::Parse(path_, Text()) : nullptr);
    UpdateSymbolCaret();
    if (const bool show = !symbolBar_.Empty(); show != symbolsVisible_) {
        if (!show && symbolBar_.HasFocus()) {
            OnLeaveSymbols();
        }
        symbolsVisible_ = show;
        ShowWindow(symbolBar_.Handle(), show ? SW_SHOWNA : SW_HIDE);
        Layout();
    }
    Notify(kSymbolsRead);
}

/// After a change of the text this waits until the symbols are read again.
void FileView::UpdateSymbolCaret()
{
    if (!symbolsStale_) {
        const sptr_t caret = sci_(SCI_GETCURRENTPOS);
        symbolBar_.SetCaret(static_cast<size_t>(caret),
                            static_cast<size_t>(sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(caret))));
    }
}

void FileView::ShowSymbols()
{
    if (symbolsVisible_) {
        symbolBar_.Focus();
    }
}

void FileView::OnListSymbols()
{
    if (symbolsStale_) {
        UpdateSymbols();
    }
}

void FileView::OnLeaveSymbols()
{
    SetFocus(HasText() ? editor_ : GetParent(hwnd_));
}

void FileView::OnSymbolChosen(const TextPosition& position)
{
    chosenSymbol_ = position;
    Notify(kSymbolChosen);
}

// --- Search ---

void FileView::ShowFind()
{
    if (!HasText()) {
        return;
    }
    if (!findVisible_) {
        findVisible_ = true;
        Layout();
        ShowWindow(find_.Handle(), SW_SHOWNA);
        SendMessageW(GetParent(hwnd_), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(hwnd_), kFindToggled),
                     reinterpret_cast<LPARAM>(hwnd_));
    }
    const sptr_t start = sci_(SCI_GETSELECTIONSTART);
    const sptr_t end   = sci_(SCI_GETSELECTIONEND);
    std::wstring selected;
    if (sci_(SCI_GETSELECTIONS) == 1 && end - start <= 200) {
        selected = FromUtf8(TextOf(start, end));
    }
    if (!selected.empty() && selected.find_first_of(L"\r\n") == std::wstring::npos && selected != find_.Text()) {
        find_.SetText(selected); // searches as well
    } else {
        Search();
    }
    find_.Focus();
}

void FileView::HideFind()
{
    if (!findVisible_) {
        return;
    }
    const bool focused = IsChild(hwnd_, GetFocus());
    findVisible_  = false;
    filterPaused_ = false;
    ClearSearch();
    UpdateLineFilter();
    if (focused) {
        SetFocus(HasText() ? editor_ : GetParent(hwnd_));
    }
    ShowWindow(find_.Handle(), SW_HIDE);
    Layout();
    SendMessageW(GetParent(hwnd_), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(hwnd_), kFindToggled),
                 reinterpret_cast<LPARAM>(hwnd_));
}

/// Goes to the first match from the selection on, so that typing on stays at a match that still fits.
void FileView::OnQueryChanged()
{
    filterPaused_ = false;
    Search();
    if (!search_.Empty()) {
        search_.SelectFromSelection();
        UpdateFindStatus();
    }
}

/// Forgets the matches and their marks.
void FileView::ClearSearch()
{
    search_.Clear();
    InvalidateRect(miniMap_.Handle(), nullptr, FALSE);
}

/// Finds all matches; the selection stays as it is.
void FileView::Search()
{
    searchStale_ = false;
    search_.Run(find_, findVisible_); // F3 works without the bar, but nothing would remove the marks
    InvalidateRect(miniMap_.Handle(), nullptr, FALSE);
    UpdateLineFilter();
    UpdateFindStatus();
}

void FileView::FindNext(bool forward)
{
    if (!HasText()) {
        return;
    }
    if (find_.Text().empty()) {
        ShowFind();
        return;
    }
    if (search_.Empty() || searchStale_) {
        Search();
    }
    if (search_.Empty()) {
        MessageBeep(MB_OK);
        return;
    }
    search_.SelectNext(forward);
    UpdateFindStatus();
}

void FileView::UpdateFindStatus()
{
    if (!HasText()) { // the message below says why
        find_.SetStatus({}, false);
        return;
    }
    std::wstring status = search_.Status(find_);
    if (linesFiltered_) {
        status += std::format(L" \u00B7 {} of {} lines", shownLines_, sci_(SCI_GETLINECOUNT));
    } else if (filterPaused_) {
        status += L" \u00B7 all lines (double click filters)";
    }
    find_.SetStatus(status, search_.Problem(find_));
}

/// Hides the lines without a match while the option is on and there is something to search for.
void FileView::UpdateLineFilter()
{
    const bool filter =
        findVisible_ && find_.FilterLines() && !filterPaused_ && !search_.InvalidRegex() && !find_.Text().empty();
    if (filter) {
        if (!linesFiltered_) {
            // Folded lines are hidden lines, too, so everything is unfolded first. For that, and so
            // that no fold is found later on, the lexer has to know the whole text.
            linesFiltered_ = true;
            sci_(SCI_COLOURISE, 0, -1);
            sci_(SCI_FOLDALL, SC_FOLDACTION_EXPAND);
            UpdateMargins();
            UpdateReadOnly();
        }
        shownLines_ = ShowLines(sci_, search_.MatchingLines());
    } else if (linesFiltered_) {
        linesFiltered_ = false;
        sci_(SCI_SHOWLINES, 0, sci_(SCI_GETLINECOUNT) - 1);
        UpdateMargins();
        UpdateReadOnly();
        sci_(SCI_SCROLLCARET);
    }
}

/// Switches between the lines with matches and all lines. The line stays where it is in the view.
void FileView::ToggleFilter(sptr_t line)
{
    const auto shownAt = [this, line] { return sci_(SCI_VISIBLEFROMDOCLINE, static_cast<uptr_t>(line)); };
    const sptr_t row = shownAt() - sci_(SCI_GETFIRSTVISIBLELINE);
    filterPaused_ = !filterPaused_;
    UpdateLineFilter();
    sci_(SCI_SETFIRSTVISIBLELINE, static_cast<uptr_t>(std::max<sptr_t>(0, shownAt() - row)));
    UpdateFindStatus();
}

// --- Minimap ---

void FileView::SetMiniMap(bool show)
{
    miniMapVisible_ = show;
    sci_(SCI_SETVSCROLLBAR, !show); // the minimap shows the position and scrolls as well
    ShowWindow(miniMap_.Handle(), show && HasText() ? SW_SHOWNA : SW_HIDE);
    Layout();
}

void FileView::SetMiniMapWidth(int width)
{
    miniMapWidth_ = std::clamp(width, kMinMiniMapWidth, kMaxMiniMapWidth);
    Layout();
}

bool FileView::OnMiniMapEdge(POINT point) const
{
    return PtInRect(&miniMapEdge_, point) != FALSE;
}

void FileView::DragMiniMapEdge(int x)
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int widest = client.right - Scale(kMinEditorWidth);
    const int width  = std::min<int>(client.right - (x - resizeOffset_) - 1, widest);
    SetMiniMapWidth(MulDiv(width, USER_DEFAULT_SCREEN_DPI, static_cast<int>(dpi_)));
}
