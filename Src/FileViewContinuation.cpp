// The code that Claude suggests behind the caret, in gray until the user takes it.

#include "FileView.h"

#include <algorithm>
#include <filesystem>
#include <tuple>
#include <utility>

#include "ClaudeKey.h"
#include "ClaudeKeyDialog.h"
#include "Continuation.h"

namespace {

constexpr UINT kPause = 700; // ms without a key, before Claude is asked by itself

} // namespace

void FileView::SetContinue(bool byItself)
{
    continueByItself_ = byItself;
    continueFailed_   = false;
    if (!byItself) {
        KillTimer(hwnd_, kContinueTimer);
    }
}

void FileView::Continue()
{
    if (HasText() && language_ == Language::Cpp && sci_(SCI_GETREADONLY)) {
        Notify(kReadOnly);
    } else if (CanSuggest() && (claude::HasKey() || AskForClaudeKey(GetAncestor(hwnd_, GA_ROOT)))) {
        SetFocus(editor_);
        AskToContinue(true);
    }
}

/// After a pause, if the user wants that.
void FileView::ContinueSoon()
{
    if (continueByItself_ && !continueFailed_ && !continuation_ && claude::HasKey()) {
        SetTimer(hwnd_, kContinueTimer, kPause, nullptr);
    }
}

/// @param asked  By the user, who is told what happens.
void FileView::AskToContinue(bool asked)
{
    KillTimer(hwnd_, kContinueTimer);
    if (!CanSuggest() || sci_(SCI_GETSELECTIONS) != 1 || !sci_(SCI_GETSELECTIONEMPTY) || GetFocus() != editor_) {
        return;
    }
    const sptr_t caret = sci_(SCI_GETCURRENTPOS);
    if (!asked) { // only at the end of a line, but for what closes brackets and quotes
        const sptr_t line = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(caret));
        if (TextOf(caret, sci_(SCI_GETLINEENDPOSITION, static_cast<uptr_t>(line))).find_first_not_of(" \t)]};\"'") != std::string::npos) {
            return;
        }
    }
    DropContinuation();
    DropNextEdit();
    const std::string text = Text();
    continuation::Place place{ToUtf8(std::filesystem::path(path_).filename().wstring()), text, static_cast<size_t>(caret), {}, {}};
    if (knowledge_.header) {
        std::tie(place.otherName, place.other) = knowledge_.header();
    }
    continueAt_     = caret;
    continueAsked_ = asked;
    claude_.Start(continuation::RequestFor(place), hwnd_, kContinueMessage);
    if (asked) {
        Tell(L"Claude continues the code ... Escape cancels");
    }
}

void FileView::OnContinued(WPARAM run)
{
    claude::Answer answer;
    if (!claude_.Take(run, answer)) {
        return;
    }
    if (!answer.error.empty()) {
        continueFailed_ = !continueAsked_; // it would fail again after each pause
        Tell(continueAsked_ ? answer.error : answer.error + L" (Claude is not asked by itself any more, until Ctrl+Enter works)");
        return;
    }
    continueFailed_ = false;
    std::string code;
    if (HasText() && sci_(SCI_GETCURRENTPOS) == continueAt_) {
        code = continuation::CodeOf(answer.text, answer.cutOff, Text(), static_cast<size_t>(continueAt_));
    }
    if (code.empty()) {
        if (continueAsked_) {
            Tell(L"Claude has nothing to add here");
        } else {
            EditSoon();
        }
        return;
    }
    continuation_ = Continuation{continueAt_, std::move(code)};
    ShowContinuation();
    if (continueAsked_) {
        Tell(L"Tab takes the code, Escape dismisses it");
    }
}

/// The first line behind the caret, if that is at the end of its line, and the others below it.
void FileView::ShowContinuation()
{
    ClearContinuation();
    const sptr_t line = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(continuation_->at));
    const sptr_t end  = sci_(SCI_GETLINEENDPOSITION, static_cast<uptr_t>(line));
    std::string shown;
    size_t column = 0; // a tab has no width in there
    const auto width = static_cast<size_t>(sci_(SCI_GETTABWIDTH));
    for (const char c : continuation_->code) {
        const size_t count = c == '\t' ? width - column % width : 1;
        shown.append(count, c == '\t' ? ' ' : c);
        column = c == '\n' ? 0 : column + count;
    }
    if (TextOf(continuation_->at, end).find_first_not_of(" \t") == std::string::npos) {
        const size_t first = std::min(shown.find('\n'), shown.size());
        if (first > 0) {
            sci_(SCI_EOLANNOTATIONSETTEXT, static_cast<uptr_t>(line), shown.substr(0, first).c_str());
            sci_(SCI_EOLANNOTATIONSETSTYLE, static_cast<uptr_t>(line), kContinuationStyle);
        }
        shown.erase(0, first + 1);
    } else { // below the caret
        shown.insert(0, static_cast<size_t>(sci_(SCI_GETCOLUMN, static_cast<uptr_t>(continuation_->at))), ' ');
    }
    if (!shown.empty()) {
        sci_(SCI_ANNOTATIONSETTEXT, static_cast<uptr_t>(line), shown.c_str());
        sci_(SCI_ANNOTATIONSETSTYLE, static_cast<uptr_t>(line), kContinuationStyle);
    }
    continuationLine_ = line;
}

void FileView::ClearContinuation()
{
    if (continuationLine_) {
        sci_(SCI_EOLANNOTATIONCLEARALL);
        sci_(SCI_ANNOTATIONCLEARALL);
        continuationLine_.reset();
    }
}

/// Also what Claude is still asked for.
void FileView::DropContinuation()
{
    KillTimer(hwnd_, kContinueTimer);
    claude_.Cancel();
    continuation_.reset();
    ClearContinuation();
}

/// The caret or the text has changed. The code stays as long as the user types the same.
void FileView::UpdateContinuation()
{
    const sptr_t caret = sci_(SCI_GETCURRENTPOS);
    if (claude_.Running() && caret != continueAt_) {
        claude_.Cancel();
        if (continueAsked_) {
            Tell({});
        }
    }
    if (!continuation_ || caret == continuation_->at) {
        return;
    }
    const sptr_t typed = caret - continuation_->at;
    if (typed > 0 && static_cast<size_t>(typed) < continuation_->code.size() && sci_(SCI_GETSELECTIONEMPTY) &&
        TextOf(continuation_->at, caret) == continuation_->code.substr(0, static_cast<size_t>(typed))) {
        continuation_->at = caret;
        continuation_->code.erase(0, static_cast<size_t>(typed));
        ShowContinuation();
    } else {
        DropContinuation();
    }
}

void FileView::TakeContinuation()
{
    const sptr_t at  = continuation_->at;
    std::string code = std::move(continuation_->code);
    DropContinuation();
    if (const sptr_t mode = sci_(SCI_GETEOLMODE); mode != SC_EOL_LF) {
        std::string lines;
        for (const char c : code) {
            if (c == '\n') {
                lines += mode == SC_EOL_CR ? "\r" : "\r\n";
            } else {
                lines += c;
            }
        }
        code = std::move(lines);
    }
    sci_(SCI_BEGINUNDOACTION);
    sci_(SCI_SETTARGETRANGE, static_cast<uptr_t>(at), at);
    const sptr_t length = sci_(SCI_REPLACETARGET, code.size(), code.data());
    sci_(SCI_ENDUNDOACTION);
    sci_(SCI_SETEMPTYSELECTION, static_cast<uptr_t>(at + length));
    sci_(SCI_CHOOSECARETX);
    sci_(SCI_SCROLLCARET);
    Tell({});
}
