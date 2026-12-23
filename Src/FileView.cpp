#include "FileView.h"

#include <commctrl.h>
#include <windowsx.h>

#include <algorithm>
#include <cstdlib>
#include <format>
#include <string>

#include "Clipboard.h"
#include "Theme.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorFileView";
constexpr int kEditorId  = 100;
constexpr int kMiniMapId = 101;
constexpr int kFindId    = 102;
constexpr UINT kToggleFilterMessage = WM_APP; // the line in wParam
constexpr WORD kScintillaCopy = 13;           // of the context menu of Scintilla

constexpr int kFoldMarginWidth = 14; // at 96 DPI
constexpr int kMiniMapGrip     = 4;  // at 96 DPI; at its left edge the mouse changes the width
constexpr int kMiniMapFont     = 200; // hundredths of a point, the smallest that Scintilla draws ...
constexpr int kMiniMapFontWidth = 60; // ... up to this width at 96 DPI; above, it grows in proportion
constexpr int kMinEditorWidth  = 80; // at 96 DPI
constexpr int kVisibleSlop     = 4;  // lines between a match and the edge of the view
constexpr size_t kMaxMatches   = 100000;
constexpr size_t kNoMatch      = static_cast<size_t>(-1);
constexpr sptr_t kMaxWordSearch = 8 * 1024 * 1024; // the selected word is not marked in larger files
constexpr int kMaxWordMatches   = 5000;

} // namespace

bool FileView::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return Scintilla_RegisterClasses(instance) != 0 && RegisterClassExW(&wc) != 0 && FindBar::Register(instance);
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
    if (!find_.Create(hwnd_, kFindId, *this)) {
        return false;
    }
    editor_ = CreateWindowExW(0, L"Scintilla", L"File", WS_CHILD | WS_TABSTOP | WS_CLIPCHILDREN, 0, 0, 0, 0, hwnd_,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEditorId)), instance, nullptr);
    miniMap_ = CreateWindowExW(0, L"Scintilla", L"Minimap", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, hwnd_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMiniMapId)), instance, nullptr);
    message_ = CreateWindowExW(0, WC_STATICW, nullptr, WS_CHILD | SS_CENTER | SS_NOPREFIX, 0, 0, 0, 0, hwnd_, nullptr,
                               instance, nullptr);
    if (!editor_ || !miniMap_ || !message_) {
        return false;
    }
    SetWindowSubclass(editor_, EditorProc, 0, reinterpret_cast<DWORD_PTR>(this));
    SetWindowSubclass(miniMap_, MiniMapProc, 0, reinterpret_cast<DWORD_PTR>(this));
    sci_  = Sci(editor_);
    mini_ = Sci(miniMap_);
    ConfigureEditor(sci_, pointSize_);
    sci_(SCI_SETVISIBLEPOLICY, VISIBLE_SLOP | VISIBLE_STRICT, kVisibleSlop);
    sci_(SCI_SETYCARETPOLICY, CARET_SLOP | CARET_STRICT | CARET_EVEN, kVisibleSlop);
    sci_(SCI_SETVSCROLLBAR, !miniMapVisible_);
    // One document for both, with its text, lexer and marked matches; each has its own colors, folds
    // and selection.
    mini_(SCI_SETDOCPOINTER, 0, sci_(SCI_GETDOCPOINTER));
    ConfigureMiniMap(mini_, miniMapFont_);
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
    case kToggleFilterMessage:
        ToggleFilter(static_cast<sptr_t>(wParam));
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
    const auto& self = *reinterpret_cast<const FileView*>(data);
    switch (msg) {
    case WM_GETDLGCODE:
        // Scintilla wants all keys. While nothing can be typed, Tab goes to the next pane and Escape
        // to the window.
        if (self.sci_(SCI_GETREADONLY)) {
            return DLGC_WANTARROWS | DLGC_WANTCHARS;
        }
        break;
    // Scintilla would copy the hidden lines as well.
    case WM_KEYDOWN:
        if (self.linesFiltered_ && (wParam == 'C' || wParam == VK_INSERT) && GetKeyState(VK_CONTROL) < 0 &&
            GetKeyState(VK_SHIFT) >= 0 && GetKeyState(VK_MENU) >= 0) {
            self.CopyVisibleLines();
            return 0;
        }
        break;
    case WM_COPY:
        if (self.linesFiltered_) {
            self.CopyVisibleLines();
            return 0;
        }
        break;
    case WM_COMMAND:
        if (self.linesFiltered_ && LOWORD(wParam) == kScintillaCopy) {
            self.CopyVisibleLines();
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

void FileView::Show(const std::wstring& path)
{
    if (path == path_) {
        return;
    }
    if (path.find(L"$(") != std::wstring::npos) {
        ShowProblem(path, L"The path contains an MSBuild macro.");
        return;
    }
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    SetFile(path, ReadTextFile(path));
    SetCursor(previous);
}

void FileView::ShowProblem(const std::wstring& title, const std::wstring& problem)
{
    TextFile file;
    file.error = problem;
    SetFile(title, std::move(file));
}

void FileView::SetFile(const std::wstring& path, TextFile file)
{
    path_     = path;
    file_     = std::move(file);
    language_ = LanguageOf(path);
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
    ShowWindow(miniMap_, !failed && miniMapVisible_ ? SW_SHOWNA : SW_HIDE);
    ShowWindow(hwnd_, SW_SHOWNA);
}

/// Moves the text of the file into the control.
void FileView::SetText()
{
    matches_.clear();
    current_       = kNoMatch;
    linesFiltered_ = false; // SCI_CLEARALL shows all lines
    filterPaused_  = false;
    sci_(SCI_SETREADONLY, 0);
    sci_(SCI_CLEARALL);
    ApplyLanguage(sci_, language_, pointSize_);
    ApplyMiniMapStyles(mini_, language_, miniMapFont_);
    sci_(SCI_ADDTEXT, file_.text.size(), file_.text.data());
    file_.text = {};
    sci_(SCI_SETEOLMODE, file_.lineEnds == LineEnds::Lf   ? SC_EOL_LF
                         : file_.lineEnds == LineEnds::Cr ? SC_EOL_CR
                                                          : SC_EOL_CRLF);
    sci_(SCI_SETSAVEPOINT);
    sci_(SCI_SETREADONLY, 1);

    sci_(SCI_SETSCROLLWIDTH, 1); // grows with the lines that are shown
    sci_(SCI_GOTOPOS, 0);
    sci_(SCI_SETFIRSTVISIBLELINE, 0);
    sci_(SCI_SETXOFFSET, 0);
    UpdateMargins();
    if (findVisible_) {
        Search();
    }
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
    const sptr_t line  = std::min(static_cast<sptr_t>(position.line), sci_(SCI_GETLINECOUNT) - 1);
    const sptr_t first = sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line));
    const sptr_t start = sci_(SCI_POSITIONRELATIVECODEUNITS, static_cast<uptr_t>(first),
                              static_cast<sptr_t>(position.column));
    const sptr_t end   = sci_(SCI_POSITIONRELATIVECODEUNITS, static_cast<uptr_t>(start),
                              static_cast<sptr_t>(position.length));
    sci_(SCI_ENSUREVISIBLEENFORCEPOLICY, static_cast<uptr_t>(line));
    sci_(SCI_SETSEL, static_cast<uptr_t>(start), std::max(start, end));
    sci_(SCI_SCROLLRANGE, static_cast<uptr_t>(std::max(start, end)), start);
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
    file_ = {};
    language_ = Language::None;
    SetText();
    ShowWindow(hwnd_, SW_HIDE);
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
    return std::wstring(LanguageName(language_)) + L"  |  " + EncodingName(file_) + L"  |  " + lineEnds;
}

void FileView::SetFont(HFONT font, UINT dpi)
{
    // The size of the message font, in points and thus independent of the DPI.
    LOGFONTW info{};
    if (GetObjectW(font, sizeof(info), &info)) {
        pointSize_ = std::max(8, MulDiv(std::abs(info.lfHeight), 72, static_cast<int>(dpi)));
    }
    dpi_ = dpi;
    SendMessageW(message_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    // With the first version of per-monitor DPI, Windows tells only the top-level window.
    for (const HWND control : {editor_, miniMap_}) {
        SendMessageW(control, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), 0);
    }
    ApplyStyles(sci_, language_, pointSize_);
    ApplyMiniMapStyles(mini_, language_, miniMapFont_);
    find_.SetFont(font, dpi);
    UpdateMargins();
    Layout();
}

void FileView::SetOptions(const TextOptions& options)
{
    ApplyOptions(sci_, options);
    mini_(SCI_SETTABWIDTH, static_cast<uptr_t>(options.tabWidth)); // the rest is only for the editor
}

void FileView::ApplyTheme()
{
    ApplyStyles(sci_, language_, pointSize_);
    ApplyMiniMapStyles(mini_, language_, miniMapFont_);
    Theme::ApplyToControl(editor_); // the scroll bars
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
    const int top    = findVisible_ ? find_.Height() : 0;
    const int height = std::max(0L, client.bottom - top);
    if (findVisible_) {
        MoveWindow(find_.Handle(), 0, 0, width, top, TRUE);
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
    MoveWindow(miniMap_, edge + 1, top, map, height, TRUE);
    // The same part of each line fits at any width.
    if (const int font = std::max(kMiniMapFont, MulDiv(kMiniMapFont, map, Scale(kMiniMapFontWidth)));
        font != miniMapFont_) {
        miniMapFont_ = font;
        ApplyMiniMapStyles(mini_, language_, miniMapFont_);
    }
    UpdateMiniMap();
    miniMapEdge_ = {edge, top, edge + 1 + Scale(kMiniMapGrip), top + height};
}

void FileView::OnNotify(const NMHDR& header)
{
    const auto& notification = reinterpret_cast<const SCNotification&>(header);
    switch (header.code) {
    case SCN_UPDATEUI:
        if (notification.updated & (SC_UPDATE_SELECTION | SC_UPDATE_CONTENT)) {
            HighlightBraces();
            HighlightSelectedWord();
        }
        break;
    case SCN_PAINTED: // after everything that changes the visible lines
        UpdateMiniMap();
        break;
    case SCN_DOUBLECLICK:
        if (linesFiltered_ || filterPaused_) { // once Scintilla is done with the click
            PostMessageW(hwnd_, kToggleFilterMessage, static_cast<WPARAM>(notification.line), 0);
        }
        break;
    case SCN_ZOOM:
        UpdateMargins();
        break;
    default:
        break;
    }
}

/// Makes room for the digits of the last line, at least three.
void FileView::UpdateMargins()
{
    const std::string digits(std::max<size_t>(3, std::to_string(sci_(SCI_GETLINECOUNT)).size()), '9');
    sci_(SCI_SETMARGINWIDTHN, 0, sci_(SCI_TEXTWIDTH, STYLE_LINENUMBER, ("_" + digits).c_str()));
    // Unfolding would show lines that the filter hides.
    sci_(SCI_SETMARGINWIDTHN, 1, linesFiltered_ ? 0 : Scale(kFoldMarginWidth));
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

std::string FileView::TextOf(sptr_t start, sptr_t end) const
{
    std::string text(static_cast<size_t>(end - start) + 1, '\0'); // with the terminator
    Sci_TextRangeFull range{{start, end}, text.data()};
    sci_(SCI_GETTEXTRANGEFULL, 0, &range);
    text.pop_back();
    return text;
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
    if (matches_.empty()) {
        return;
    }
    const sptr_t from = sci_(SCI_GETSELECTIONSTART);
    const auto match  = std::ranges::lower_bound(matches_, from, {}, &Range::first);
    SelectMatch(match == matches_.end() ? 0 : static_cast<size_t>(match - matches_.begin()));
}

/// Forgets the matches and their marks.
void FileView::ClearSearch()
{
    matches_.clear();
    current_      = kNoMatch;
    invalidRegex_ = false;
    sci_(SCI_SETINDICATORCURRENT, kFindIndicator);
    sci_(SCI_INDICATORCLEARRANGE, 0, sci_(SCI_GETLENGTH));
}

/// Finds all matches; the selection stays as it is.
void FileView::Search()
{
    ClearSearch();
    const std::string query = ToUtf8(find_.Text());
    const sptr_t length     = sci_(SCI_GETLENGTH);
    sci_(SCI_SETSEARCHFLAGS, (find_.MatchCase() ? SCFIND_MATCHCASE : 0) | (find_.WholeWord() ? SCFIND_WHOLEWORD : 0) |
                                 (find_.Regex() ? SCFIND_REGEXP | SCFIND_CXX11REGEX : 0));
    sci_(SCI_SETSTATUS, SC_STATUS_OK);
    sptr_t position = 0;
    while (!query.empty() && position <= length && matches_.size() < kMaxMatches) {
        sci_(SCI_SETTARGETRANGE, static_cast<uptr_t>(position), length);
        if (sci_(SCI_SEARCHINTARGET, query.size(), query.c_str()) < 0) {
            invalidRegex_ = sci_(SCI_GETSTATUS) == SC_STATUS_WARN_REGEX;
            sci_(SCI_SETSTATUS, SC_STATUS_OK);
            break;
        }
        const sptr_t start = sci_(SCI_GETTARGETSTART);
        const sptr_t end   = sci_(SCI_GETTARGETEND);
        if (end > start) {
            matches_.emplace_back(start, end);
            position = end;
        } else if (position = sci_(SCI_POSITIONAFTER, static_cast<uptr_t>(start)); position <= start) {
            break; // an empty match, such as of "^", at the end of the text
        }
    }
    if (findVisible_) { // F3 works without the bar, but nothing would remove the marks
        for (const auto& [start, end] : matches_) {
            sci_(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(start), end - start);
        }
    }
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
    if (matches_.empty()) {
        Search();
    }
    if (matches_.empty()) {
        MessageBeep(MB_OK);
        return;
    }
    // Beside the selection, and from the end on again.
    size_t index = 0;
    if (forward) {
        const auto next = std::ranges::lower_bound(matches_, sci_(SCI_GETSELECTIONEND), {}, &Range::first);
        index = next == matches_.end() ? 0 : static_cast<size_t>(next - matches_.begin());
    } else {
        const auto after = std::ranges::upper_bound(matches_, sci_(SCI_GETSELECTIONSTART), {}, &Range::second);
        index = (after == matches_.begin() ? matches_.size() : static_cast<size_t>(after - matches_.begin())) - 1;
    }
    SelectMatch(index);
}

void FileView::SelectMatch(size_t index)
{
    current_ = index;
    const auto [start, end] = matches_[index];
    sci_(SCI_ENSUREVISIBLEENFORCEPOLICY, static_cast<uptr_t>(sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(start))));
    sci_(SCI_SETSEL, static_cast<uptr_t>(start), end);
    sci_(SCI_SCROLLRANGE, static_cast<uptr_t>(end), start);
    UpdateFindStatus();
}

void FileView::UpdateFindStatus()
{
    if (!HasText()) { // the message below says why
        find_.SetStatus({}, false);
        return;
    }
    std::wstring status;
    const bool empty = find_.Text().empty();
    if (invalidRegex_) {
        status = L"Invalid expression";
    } else if (!empty && matches_.empty()) {
        status = L"No results";
    } else if (!empty) {
        const std::wstring total = std::to_wstring(matches_.size()) + (matches_.size() < kMaxMatches ? L"" : L"+");
        status = current_ < matches_.size() ? std::format(L"{} of {}", current_ + 1, total)
                                            : total + (matches_.size() == 1 ? L" result" : L" results");
    }
    if (linesFiltered_) {
        status += std::format(L" \u00B7 {} of {} lines", shownLines_, sci_(SCI_GETLINECOUNT));
    } else if (filterPaused_) {
        status += L" \u00B7 all lines (double click filters)";
    }
    find_.SetStatus(status, invalidRegex_ || (!empty && matches_.empty()));
}

/// Hides the lines without a match while the option is on and there is something to search for.
void FileView::UpdateLineFilter()
{
    const bool filter =
        findVisible_ && find_.FilterLines() && !filterPaused_ && !invalidRegex_ && !find_.Text().empty();
    if (filter) {
        if (!linesFiltered_) {
            // Folded lines are hidden lines, too, so everything is unfolded first. For that, and so
            // that no fold is found later on, the lexer has to know the whole text.
            linesFiltered_ = true;
            sci_(SCI_COLOURISE, 0, -1);
            sci_(SCI_FOLDALL, SC_FOLDACTION_EXPAND);
            UpdateMargins();
        }
        HideUnmatchedLines();
    } else if (linesFiltered_) {
        linesFiltered_ = false;
        sci_(SCI_SHOWLINES, 0, sci_(SCI_GETLINECOUNT) - 1);
        UpdateMargins();
        sci_(SCI_SCROLLCARET);
    }
}

void FileView::HideUnmatchedLines()
{
    const sptr_t lines = sci_(SCI_GETLINECOUNT);
    std::vector<bool> shown(static_cast<size_t>(lines));
    for (const auto& [start, end] : matches_) { // a regular expression may match several lines
        const sptr_t last = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(end - 1));
        for (sptr_t line = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(start)); line <= last; ++line) {
            shown[static_cast<size_t>(line)] = true;
        }
    }
    shownLines_ = 0;
    for (sptr_t line = 0; line < lines;) {
        const bool show = shown[static_cast<size_t>(line)];
        sptr_t end = line + 1;
        while (end < lines && shown[static_cast<size_t>(end)] == show) {
            ++end;
        }
        sci_(show ? SCI_SHOWLINES : SCI_HIDELINES, static_cast<uptr_t>(line), end - 1);
        shownLines_ += show ? end - line : 0;
        line = end;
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

/// Copies the selection without the lines that the filter hides.
void FileView::CopyVisibleLines() const
{
    std::vector<Range> selections;
    for (sptr_t i = 0; i < sci_(SCI_GETSELECTIONS); ++i) {
        const auto n = static_cast<uptr_t>(i);
        selections.emplace_back(sci_(SCI_GETSELECTIONNSTART, n), sci_(SCI_GETSELECTIONNEND, n));
    }
    std::ranges::sort(selections);
    std::string text;
    for (const auto& [start, end] : selections) {
        if (!text.empty()) {
            text += "\r\n";
        }
        const sptr_t last = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(end));
        for (sptr_t line = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(start)); line <= last; ++line) {
            if (sci_(SCI_GETLINEVISIBLE, static_cast<uptr_t>(line))) {
                const sptr_t from = std::max(start, sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line)));
                text += TextOf(from, line < last ? sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line + 1)) : end);
            }
        }
    }
    if (!text.empty()) {
        CopyToClipboard(hwnd_, FromUtf8(text));
    }
}

// --- Minimap ---

void FileView::SetMiniMap(bool show)
{
    miniMapVisible_ = show;
    sci_(SCI_SETVSCROLLBAR, !show); // the minimap shows the position and scrolls as well
    ShowWindow(miniMap_, show && HasText() ? SW_SHOWNA : SW_HIDE);
    Layout();
}

void FileView::SetMiniMapWidth(int width)
{
    miniMapWidth_ = std::clamp(width, kMinMiniMapWidth, kMaxMiniMapWidth);
    Layout();
}

/// Shades the lines that the editor shows, and scrolls in proportion, so that they reach both ends.
void FileView::UpdateMiniMap()
{
    if (!miniMapVisible_) {
        return;
    }
    const sptr_t lines    = sci_(SCI_GETLINECOUNT);
    const sptr_t top      = sci_(SCI_GETFIRSTVISIBLELINE);
    const sptr_t onScreen = std::max<sptr_t>(1, sci_(SCI_LINESONSCREEN));
    const sptr_t first    = std::min(sci_(SCI_DOCLINEFROMVISIBLE, static_cast<uptr_t>(top)), lines - 1);
    const sptr_t last     = std::min(sci_(SCI_DOCLINEFROMVISIBLE, static_cast<uptr_t>(top + onScreen - 1)), lines - 1);

    // The shade is a selection: a marker would belong to the document and thus to the editor, too.
    const sptr_t start = sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(first));
    const sptr_t end   = last + 1 < lines ? sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(last + 1))
                                          : sci_(SCI_GETLENGTH);
    if (mini_(SCI_GETSELECTIONSTART) != start || mini_(SCI_GETSELECTIONEND) != end) {
        mini_(SCI_SETSELECTION, static_cast<uptr_t>(end), start);
    }
    if (scrolling_) { // stays as it is under the mouse
        return;
    }
    const sptr_t hidden = std::max<sptr_t>(0, lines - std::max<sptr_t>(1, mini_(SCI_LINESONSCREEN)));
    const sptr_t rest   = std::max<sptr_t>(1, lines - (last - first + 1));
    mini_(SCI_SETFIRSTVISIBLELINE, static_cast<uptr_t>(std::min(first * hidden / rest, hidden)));
    mini_(SCI_SETXOFFSET, 0);
}

/// Shows the line at the point in the middle of the editor.
void FileView::ScrollToMiniMapPoint(POINT point)
{
    const sptr_t position = mini_(SCI_POSITIONFROMPOINT, static_cast<uptr_t>(std::max(0L, point.x)),
                                  static_cast<sptr_t>(std::max(0L, point.y)));
    const sptr_t line     = mini_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(position));
    const sptr_t visible  = sci_(SCI_VISIBLEFROMDOCLINE, static_cast<uptr_t>(line));
    sci_(SCI_SETFIRSTVISIBLELINE, static_cast<uptr_t>(std::max<sptr_t>(0, visible - sci_(SCI_LINESONSCREEN) / 2)));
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

/// It only scrolls: no caret, no selection by the mouse, no focus.
LRESULT CALLBACK FileView::MiniMapProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<FileView*>(data);
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    switch (msg) {
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        POINT inView = point;
        MapWindowPoints(hwnd, self.hwnd_, &inView, 1);
        if (self.OnMiniMapEdge(inView)) {
            return SendMessageW(self.hwnd_, WM_LBUTTONDOWN, wParam, MAKELPARAM(inView.x, inView.y));
        }
        SetCapture(hwnd);
        self.scrolling_ = true;
        self.ScrollToMiniMapPoint(point);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (self.scrolling_) {
            self.ScrollToMiniMapPoint(point);
        }
        return 0;
    case WM_LBUTTONUP:
        if (self.scrolling_) {
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (self.scrolling_) {
            self.scrolling_ = false;
            self.UpdateMiniMap();
        }
        return 0;
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_CONTEXTMENU:
        return 0;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
        return SendMessageW(self.editor_, msg, wParam, lParam);
    case WM_SETCURSOR: {
        POINT cursor{};
        GetCursorPos(&cursor);
        ScreenToClient(self.hwnd_, &cursor);
        SetCursor(LoadCursorW(nullptr, self.OnMiniMapEdge(cursor) ? IDC_SIZEWE : IDC_ARROW));
        return TRUE;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, MiniMapProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}
