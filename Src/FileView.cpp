#include "FileView.h"

#include <commctrl.h>

#include <algorithm>
#include <cstdlib>
#include <string>

#include "Theme.h"

namespace {

constexpr int kFoldMarginWidth = 14; // at 96 DPI
constexpr sptr_t kMaxWordSearch = 8 * 1024 * 1024; // the selected word is not marked in larger files
constexpr int kMaxWordMatches   = 5000;

} // namespace

bool FileView::Register(HINSTANCE instance)
{
    return Scintilla_RegisterClasses(instance) != 0;
}

void FileView::Unregister()
{
    Scintilla_ReleaseResources();
}

bool FileView::Create(HWND parent, int id)
{
    HINSTANCE instance = GetModuleHandleW(nullptr);
    editor_ = CreateWindowExW(0, L"Scintilla", L"File", WS_CHILD | WS_TABSTOP | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
    message_ = CreateWindowExW(0, WC_STATICW, nullptr, WS_CHILD | SS_CENTER | SS_NOPREFIX, 0, 0, 0, 0, parent, nullptr,
                               instance, nullptr);
    if (!editor_ || !message_) {
        return false;
    }
    SetWindowSubclass(editor_, EditorProc, 0, reinterpret_cast<DWORD_PTR>(this));
    sci_ = Sci(editor_);
    ConfigureEditor(sci_, pointSize_);
    return true;
}

LRESULT CALLBACK FileView::EditorProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self)
{
    switch (msg) {
    case WM_GETDLGCODE:
        // Scintilla wants all keys. While nothing can be typed, Tab goes to the next pane and Escape
        // to the window.
        if (reinterpret_cast<const FileView*>(self)->sci_(SCI_GETREADONLY)) {
            return DLGC_WANTARROWS | DLGC_WANTCHARS;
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
    path_ = path;
    if (path.find(L"$(") != std::wstring::npos) {
        file_ = {};
        file_.error = L"The path contains an MSBuild macro.";
    } else {
        const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        file_ = ReadTextFile(path);
        SetCursor(previous);
    }
    language_ = LanguageOf(path);
    SetText();

    const bool failed = !file_.error.empty();
    if (failed) {
        SetWindowTextW(message_, (L"\n" + path + L"\n\n" + file_.error).c_str());
    }
    ShowWindow(message_, failed ? SW_SHOWNA : SW_HIDE);
    ShowWindow(editor_, failed ? SW_HIDE : SW_SHOWNA);
}

/// Moves the text of the file into the control.
void FileView::SetText()
{
    sci_(SCI_SETREADONLY, 0);
    sci_(SCI_CLEARALL);
    ApplyLanguage(sci_, language_, pointSize_);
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
}

void FileView::Clear()
{
    if (!Visible()) {
        return;
    }
    if (GetFocus() == editor_) {
        SetFocus(GetParent(editor_));
    }
    path_.clear();
    file_ = {};
    language_ = Language::None;
    SetText();
    ShowWindow(editor_, SW_HIDE);
    ShowWindow(message_, SW_HIDE);
}

std::wstring FileView::Description() const
{
    if (!Visible() || !file_.error.empty()) {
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
    SendMessageW(editor_, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), 0);
    ApplyLanguage(sci_, language_, pointSize_);
    UpdateMargins();
}

void FileView::ApplyTheme()
{
    ApplyStyles(sci_, language_, pointSize_);
    Theme::ApplyToControl(editor_); // the scroll bars
    InvalidateRect(message_, nullptr, TRUE);
}

void FileView::Move(const RECT& area)
{
    const int width  = std::max(0L, area.right - area.left);
    const int height = std::max(0L, area.bottom - area.top);
    MoveWindow(editor_, area.left, area.top, width, height, TRUE);
    MoveWindow(message_, area.left, area.top, width, height, TRUE);
}

void FileView::OnNotify(const NMHDR& header)
{
    switch (header.code) {
    case SCN_UPDATEUI:
        if (reinterpret_cast<const SCNotification&>(header).updated & (SC_UPDATE_SELECTION | SC_UPDATE_CONTENT)) {
            HighlightBraces();
            HighlightSelectedWord();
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
    sci_(SCI_SETMARGINWIDTHN, 1, MulDiv(kFoldMarginWidth, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI));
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
    std::string word(static_cast<size_t>(end - start) + 1, '\0'); // with the terminator
    Sci_TextRangeFull range{{start, end}, word.data()};
    sci_(SCI_GETTEXTRANGEFULL, 0, &range);
    word.pop_back();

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
