// The page with the outline of the file, and what it does there, such as moving a method.

#include "MainWindow.h"

#include <string>
#include <utility>

/// Reads it from the text as it is now, unless the page is hidden.
void MainWindow::UpdateOutline()
{
    if (!outlineView_.Handle() || !view_.pages.Visible(Page::Outline)) {
        return;
    }
    const FileView& file = editor_->file;
    const bool possible  = file.SymbolsVisible();
    std::string text     = possible ? file.Text() : std::string();
    if (file.Path() != outlineFile_ || text != outlineText_) {
        outlineFile_ = file.Path();
        outlineText_ = std::move(text);
        outlineView_.Set(outlineFile_, possible ? outline::Read(outlineText_, *symbols::Parse(outlineFile_, outlineText_))
                                                : outline::Outline());
    }
    outlineView_.SetCaret(file.CaretPosition());
}

/// After the caret has moved or another file is shown. After a change of the text this waits until the symbols are read.
void MainWindow::UpdateOutlineCaret()
{
    if (!outlineView_.Handle() || !view_.pages.Visible(Page::Outline)) {
        return;
    }
    if (editor_->file.Path() != outlineFile_) {
        UpdateOutline();
    } else if (!editor_->file.SymbolsStale()) {
        outlineView_.SetCaret(editor_->file.CaretPosition());
    }
}

/// Before something is done with an item: whether it is still the same one, although the text may have changed since the
/// outline was read.
bool MainWindow::OutlineCurrent()
{
    const std::wstring path = outlineFile_;
    const outline::Outline before = outlineView_.Content();
    UpdateOutline();
    if (path == outlineFile_ && outline::SameItems(before, outlineView_.Content())) {
        return true;
    }
    SetStatus(L"The file has changed in the meantime, please try it again");
    return false;
}

void MainWindow::OnOutlineItem(size_t item, bool focus)
{
    if (!OutlineCurrent()) {
        return;
    }
    ShowUsualStatus();
    RecordPlace(); // for the way back
    const size_t at = outlineView_.Content().items[item].at;
    editor_->file.Reveal(at, at);
    if (focus) {
        UncoverFiles();
        FocusFile();
        PostMessageW(hwnd_, kToFileMessage, 0, 0); // after a double click the tree takes the focus again
    }
}

void MainWindow::OnSelectOutlineItem(size_t item)
{
    if (!OutlineCurrent()) {
        return;
    }
    RecordPlace();
    const outline::Item& selected = outlineView_.Content().items[item];
    editor_->file.Reveal(selected.begin, selected.end);
    UncoverFiles();
    FocusFile();
}

void MainWindow::OnMoveOutlineItem(size_t item, size_t target, bool after)
{
    if (!OutlineCurrent()) {
        return;
    }
    const outline::Outline& content = outlineView_.Content();
    if (const std::wstring problem = outline::Problem(content, item, target, after); !problem.empty()) {
        SetStatus(problem);
        MessageBeep(MB_OK);
        return;
    }
    const outline::Change change = outline::Move(content, outlineText_, item, target, after);
    if (change.text.empty()) { // it is there already
        return;
    }
    ShowUsualStatus();
    CommitText(); // what was typed before is a step of its own
    RecordPlace();
    const std::function<void()> follow = FollowSelectedBreakpoint(*editor_);
    if (!editor_->file.Rearrange(change)) {
        return;
    }
    CommitText();
    follow();
    UpdateOutline();
    outlineView_.SetCaret(change.at, true);
}

void MainWindow::OnOutlineNote(const std::wstring& text)
{
    if (text.empty()) {
        ShowUsualStatus();
    } else {
        SetStatus(text);
    }
}

void MainWindow::OnOutlineComments(bool show)
{
    view_.outlineComments = show;
    SaveView();
}
