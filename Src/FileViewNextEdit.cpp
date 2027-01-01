// The change that Claude suggests next, after what the user has changed: the old words are marked, the new line is beside them
// or the new lines are below, until the user takes it.

#include "FileView.h"

#include <algorithm>
#include <filesystem>
#include <tuple>
#include <utility>

#include "ClaudeKey.h"
#include "ClaudeKeyDialog.h"

namespace {

constexpr UINT kPause          = 800; // ms without a change; a bit longer than that of Continue()
constexpr int kMaxFailures     = 3;   // one after the other, before Claude is not asked by itself any more
constexpr size_t kMaxDismissed = 50;

} // namespace

void FileView::SetNextEdit(bool byItself)
{
    editByItself_ = byItself;
    editFailures_ = 0;
    if (!byItself) {
        KillTimer(hwnd_, kEditTimer);
    }
}

void FileView::SuggestEdit()
{
    if (HasText() && language_ == Language::Cpp && sci_(SCI_GETREADONLY)) {
        Notify(kReadOnly);
    } else if (CanSuggest() && (claude::HasKey() || AskForClaudeKey(GetAncestor(hwnd_, GA_ROOT)))) {
        SetFocus(editor_);
        AskForEdit(true);
    }
}

/// After a pause, if the user wants that.
void FileView::EditSoon()
{
    if (editByItself_ && editFailures_ < kMaxFailures && CanSuggest() && claude::HasKey()) {
        SetTimer(hwnd_, kEditTimer, kPause, nullptr);
    }
}

/// @param asked  By the user, who is told what happens.
void FileView::AskForEdit(bool asked)
{
    KillTimer(hwnd_, kEditTimer);
    if (!CanSuggest() || linesFiltered_ || sci_(SCI_GETSELECTIONS) != 1 || !sci_(SCI_GETSELECTIONEMPTY) || GetFocus() != editor_) {
        return;
    }
    if (!asked) {
        if (list_.Open()) {
            EditSoon();
            return;
        }
        if (continuation_ || claude_.Running()) { // OnContinued() comes back to it if there is nothing
            return;
        }
    }
    std::string text = Text();
    std::vector<LineChange> changes = recent_.Changes(text);
    if (changes.empty() && !asked) {
        return;
    }
    DropContinuation();
    DropNextEdit();
    editText_    = std::move(text);
    editChanges_ = std::move(changes);
    editBefore_  = recent_.Before();
    editCaret_   = sci_(SCI_GETCURRENTPOS);
    editAsked_   = asked;
    editClient_.Start(nextedit::RequestFor(EditPlace(), editBefore_, editChanges_), hwnd_, kEditMessage);
    if (asked) {
        Tell(L"Claude looks for the next change ... Escape cancels");
    }
}

/// What Claude was asked about.
continuation::Place FileView::EditPlace() const
{
    continuation::Place place{ToUtf8(std::filesystem::path(path_).filename().wstring()), editText_, static_cast<size_t>(editCaret_), {}, {}};
    if (knowledge_.header) {
        std::tie(place.otherName, place.other) = knowledge_.header();
    }
    return place;
}

void FileView::OnEditFound(WPARAM run)
{
    claude::Answer answer;
    if (!editClient_.Take(run, answer) || editStale_ || !HasText()) {
        return;
    }
    if (!answer.error.empty() && !answer.cutOff) {
        if (editAsked_) {
            Tell(answer.error);
        } else if (++editFailures_ == kMaxFailures) {
            Tell(answer.error + L" (Claude is not asked for changes by itself any more, until Ctrl+Shift+Enter works)");
        }
        return;
    }
    editFailures_ = 0;
    std::optional<nextedit::Edit> edit;
    if (!answer.cutOff) {
        edit = nextedit::EditOf(answer.text, EditPlace(), editBefore_, editChanges_);
    }
    if (edit && !editAsked_ && std::ranges::find(dismissed_, DismissalOf(*edit)) != dismissed_.end()) {
        edit.reset();
    }
    if (!edit) {
        if (editAsked_) {
            Tell(L"Claude sees no change that follows here");
        }
        return;
    }
    nextEdit_ = std::move(edit);
    ShowNextEdit();
    TellNextEdit();
}

/// The lines and what would take their place, wherever they are by then.
std::string FileView::DismissalOf(const nextedit::Edit& edit) const
{
    const nextedit::Replacement change = nextedit::ReplacementFor(edit, editText_, "\n");
    return editText_.substr(change.begin, change.end - change.begin) + '\0' + change.text;
}

/// Whether the place is on the screen.
bool FileView::NextEditVisible() const
{
    const auto line    = static_cast<uptr_t>(std::min<sptr_t>(static_cast<sptr_t>(nextEdit_->line), sci_(SCI_GETLINECOUNT) - 1));
    const sptr_t shown = sci_(SCI_VISIBLEFROMDOCLINE, line) - sci_(SCI_GETFIRSTVISIBLELINE);
    return sci_(SCI_GETLINEVISIBLE, line) && shown >= 0 && shown < sci_(SCI_LINESONSCREEN);
}

void FileView::TellNextEdit()
{
    const std::wstring line = std::to_wstring(nextEdit_->line + 1);
    if (!NextEditVisible()) {
        Tell(L"Claude suggests a change in line " + line + L": Tab goes there, Escape dismisses it");
    } else if (nextEdit_->lines.empty()) {
        Tell(L"Tab removes what is marked from line " + line + L" on, Escape dismisses that");
    } else {
        Tell(L"Tab takes the change in line " + line + L", Escape dismisses it");
    }
}

void FileView::ShowNextEdit()
{
    ClearNextEdit();
    const nextedit::Edit& edit = *nextEdit_;
    const bool pairs = edit.lines.size() == edit.count; // each new line belongs to an old one
    std::vector<nextedit::Spans> marks(edit.lines.size());
    const sptr_t indicator = sci_(SCI_GETINDICATORCURRENT);
    sci_(SCI_SETINDICATORCURRENT, kOldIndicator);
    for (size_t i = 0; i < edit.count; ++i) {
        const sptr_t start = sci_(SCI_POSITIONFROMLINE, edit.line + i);
        const std::string old = TextOf(start, sci_(SCI_GETLINEENDPOSITION, edit.line + i));
        nextedit::Spans spans{{std::min(old.find_first_not_of(" \t"), old.size()), old.size()}};
        if (pairs) {
            std::tie(spans, marks[i]) = nextedit::Differences(old, edit.lines[i]);
        }
        for (const auto& [begin, end] : spans) {
            sci_(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(start) + begin, static_cast<sptr_t>(end - begin));
        }
    }
    sci_(SCI_SETINDICATORCURRENT, static_cast<uptr_t>(indicator));
    nextEditShown_ = true;
    if (edit.lines.empty()) {
        return;
    }

    std::string shown;
    std::string styles; // one for each byte
    const auto width = static_cast<size_t>(sci_(SCI_GETTABWIDTH));
    for (size_t i = 0; i < edit.lines.size(); ++i) {
        if (i > 0) {
            shown += '\n';
            styles += static_cast<char>(kNewStyle);
        }
        size_t column = 0; // a tab has no width in there
        for (size_t at = 0; at < edit.lines[i].size(); ++at) {
            const char c       = edit.lines[i][at];
            const size_t count = c == '\t' ? width - column % width : 1;
            const bool marked  = std::ranges::any_of(marks[i], [at](const auto& span) { return at >= span.first && at < span.second; });
            shown.append(count, c == '\t' ? ' ' : c);
            styles.append(count, static_cast<char>(marked ? kNewWordStyle : kNewStyle));
            column += count;
        }
    }
    if (edit.count == 1 && edit.lines.size() == 1 && !sci_(SCI_GETWRAPMODE)) { // beside the old one, if there is room
        const std::string beside = "  \xE2\x86\x92  " + shown.substr(std::min(shown.find_first_not_of(' '), shown.size())) + "  ";
        RECT client{};
        GetClientRect(editor_, &client);
        const sptr_t end = sci_(SCI_GETLINEENDPOSITION, edit.line);
        if (sci_(SCI_POINTXFROMPOSITION, 0, end) + sci_(SCI_TEXTWIDTH, kNewStyle, beside.c_str()) < client.right) {
            sci_(SCI_EOLANNOTATIONSETTEXT, edit.line, beside.c_str());
            sci_(SCI_EOLANNOTATIONSETSTYLE, edit.line, kNewStyle);
            sci_(SCI_SETCARETLINEFRAME, static_cast<uptr_t>(std::max(Scale(1), 1))); // filled, it would hide the color of the new line
            return;
        }
    }
    const size_t below = edit.line + edit.count;
    const uptr_t line  = below > 0 ? below - 1 : 0;
    sci_(SCI_ANNOTATIONSETTEXT, line, shown.c_str());
    sci_(SCI_ANNOTATIONSETSTYLES, line, styles.c_str());
}

void FileView::ClearNextEdit()
{
    if (std::exchange(nextEditShown_, false)) {
        const sptr_t indicator = sci_(SCI_GETINDICATORCURRENT);
        sci_(SCI_SETINDICATORCURRENT, kOldIndicator);
        sci_(SCI_INDICATORCLEARRANGE, 0, sci_(SCI_GETLENGTH));
        sci_(SCI_SETINDICATORCURRENT, static_cast<uptr_t>(indicator));
        sci_(SCI_EOLANNOTATIONCLEARALL);
        sci_(SCI_ANNOTATIONCLEARALL);
        sci_(SCI_SETCARETLINEFRAME, 0);
    }
}

/// Also what Claude is still asked for, and what the status bar tells about it.
void FileView::DropNextEdit()
{
    KillTimer(hwnd_, kEditTimer);
    const bool told = nextEdit_ || (editClient_.Running() && editAsked_);
    editClient_.Cancel();
    nextEdit_.reset();
    ClearNextEdit();
    if (told) {
        Tell({});
    }
}

/// The user does not want it. It does not come again by itself.
void FileView::DismissNextEdit()
{
    if (nextEdit_) {
        if (dismissed_.size() >= kMaxDismissed) {
            dismissed_.erase(dismissed_.begin());
        }
        dismissed_.push_back(DismissalOf(*nextEdit_));
    }
    DropNextEdit();
}

/// The caret or the text has changed.
void FileView::UpdateNextEdit()
{
    const bool typed = std::exchange(editStale_, false);
    if (nextEdit_ || editClient_.Running()) {
        const sptr_t caret = sci_(SCI_GETCURRENTPOS);
        if (typed || !sci_(SCI_GETSELECTIONEMPTY) ||
            sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(caret)) != sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(editCaret_))) {
            DropNextEdit();
        }
    }
    if (typed) {
        EditSoon();
    }
}

/// Goes there first if the place cannot be seen.
void FileView::TakeNextEdit()
{
    if (!NextEditVisible()) {
        const sptr_t line = std::min<sptr_t>(static_cast<sptr_t>(nextEdit_->line), sci_(SCI_GETLINECOUNT) - 1);
        sci_(SCI_ENSUREVISIBLE, static_cast<uptr_t>(line));
        editCaret_ = sci_(SCI_GETLINEINDENTPOSITION, static_cast<uptr_t>(line)); // so that UpdateNextEdit() keeps it
        sci_(SCI_SETEMPTYSELECTION, static_cast<uptr_t>(editCaret_));
        sci_(SCI_CHOOSECARETX);
        sci_(SCI_VERTICALCENTRECARET);
        sci_(SCI_SCROLLCARET);
        TellNextEdit();
        return;
    }
    const sptr_t mode = sci_(SCI_GETEOLMODE);
    const nextedit::Replacement change =
        nextedit::ReplacementFor(*nextEdit_, editText_, mode == SC_EOL_LF ? "\n" : mode == SC_EOL_CR ? "\r" : "\r\n");
    DropNextEdit();
    sci_(SCI_BEGINUNDOACTION);
    sci_(SCI_SETTARGETRANGE, change.begin, static_cast<sptr_t>(change.end));
    sci_(SCI_REPLACETARGET, change.text.size(), change.text.data());
    sci_(SCI_ENDUNDOACTION);
    sci_(SCI_SETEMPTYSELECTION, change.caret);
    sci_(SCI_CHOOSECARETX);
    sci_(SCI_SCROLLCARET);
}
