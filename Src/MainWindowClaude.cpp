// The commands that change code, most of them with the help of Claude, see ClaudeTasks.h.

#include "MainWindow.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <string>
#include <utility>

#include "ClaudeClient.h"
#include "ClaudeDialog.h"
#include "ClaudeKey.h"
#include "ClaudeKeyDialog.h"
#include "ClaudeTasks.h"
#include "RenameDialog.h"
#include "Settings.h"
#include "TextFile.h"
#include "Xml.h"
#include "resource.h"

static_assert(IDM_CLAUDE_MODEL_FIRST + std::size(claude::kModels) == IDM_CLAUDE_MODEL_LAST + 1);

/// In the menu, with the names of the models.
void MainWindow::ShowClaudeModel()
{
    const HMENU menu = GetMenu(hwnd_);
    for (size_t i = 0; i < std::size(claude::kModels); ++i) {
        const claude::Model& model = claude::kModels[i];
        const std::wstring text = std::wstring(model.name) + L" (" + model.note + L")";
        const UINT id = IDM_CLAUDE_MODEL_FIRST + static_cast<UINT>(i);
        ModifyMenuW(menu, id, MF_BYCOMMAND | MF_STRING, id, text.c_str());
    }
    CheckMenuRadioItem(menu, IDM_CLAUDE_MODEL_FIRST, IDM_CLAUDE_MODEL_LAST,
                       IDM_CLAUDE_MODEL_FIRST + static_cast<UINT>(Settings::LoadClaudeModel()), MF_BYCOMMAND);
}

/// Whether the C++ text that is shown can be changed by a command.
bool MainWindow::CanChangeCode() const
{
    const FileView& file = editor_->file;
    return !Designing() && file.HasText() && symbols::IsCppFile(file.Path()) && file.ReadOnlyReason().empty();
}

/// The present text in UTF-8, also if it is not saved yet; nothing if it cannot be read.
std::optional<std::string> MainWindow::ReadCode(const std::filesystem::path& file)
{
    std::string bytes;
    if (!OnReadForm(file, bytes)) {
        return std::nullopt;
    }
    TextFile text = DecodeTextFile(file, std::move(bytes));
    return text.error.empty() ? std::optional(std::move(text.text)) : std::nullopt;
}

/// Asks for the key if there is none.
bool MainWindow::HasClaudeKey()
{
    return claude::HasKey() || AskForClaudeKey(hwnd_);
}

/// One of the commands from IDM_REFACTOR_RENAME to IDM_DOCUMENT_CODE.
void MainWindow::ChangeCode(int command)
{
    if (!CanChangeCode()) {
        return;
    }
    FinishEditing();
    ShowUsualStatus();
    CommitText();
    try {
        const std::string text = editor_->file.Text();
        if (ReadCode(editor_->file.Path()) != text) { // the places in it would be wrong
            throw editor_->file.Path() + L" was changed by another program. Open it again first.";
        }
        if (command != IDM_REFACTOR_RENAME && !HasClaudeKey()) {
            return;
        }
        if (const auto changes = AskForChanges(command, text)) {
            const TextPosition caret = editor_->file.Caret();
            ApplyChanges(*changes);
            if (command == IDM_REFACTOR_RENAME) { // where the user was, not at the first change
                editor_->file.Reveal(caret);
            }
        }
    } catch (const std::wstring& reason) {
        SetStatus(reason);
        MessageBeep(MB_OK);
    }
}

/// Lets the user choose what a command changes. Throws the reason if it cannot do anything here.
///
/// @param text  Of the file that is shown.
std::optional<std::vector<refactoring::FileChange>> MainWindow::AskForChanges(int command, const std::string& text)
{
    const std::filesystem::path path = editor_->file.Path();
    const auto [begin, end] = editor_->file.SelectionRange();
    const size_t caret = editor_->file.CaretPosition();
    const std::shared_ptr<const symbols::Snapshot> snapshot = symbols_.Get();
    const auto read = [this](const std::filesystem::path& file) { return ReadCode(file); };
    const auto checkOwner = [this](const symbols::Subject& subject) {
        if (const auto file = refactoring::FileBelow(subject, symbolSources_.systemFolders)) {
            throw FromUtf8(subject.label) + L" belongs to C++Builder, as it is declared in " + file->filename().wstring() + L".";
        }
    };
    ClaudeCommand ask;
    std::unique_ptr<claude::Task> task;
    switch (command) {
    case IDM_REFACTOR_RENAME: {
        symbols::Unsaved unsaved = UnsavedSymbols();
        symbols::Subject subject = symbols::SubjectAt(*snapshot, unsaved, path, text, caret);
        if (subject.word.empty() || subject.word == "operator") {
            throw std::wstring(L"There is no name at the caret");
        }
        if (!subject.local && subject.keys.empty()) {
            throw L"Cannot find the declaration of " + FromUtf8(subject.word) + (symbols_.Busy() ? L" yet, as the files are still being read" : L"");
        }
        refactoring::AddOverrides(*snapshot, unsaved, subject, read);
        checkOwner(subject);
        RenameCommand rename;
        rename.complete = !symbols_.Busy();
        rename.search   = ReferenceJob(std::move(subject), std::move(unsaved));
        rename.read     = read;
        rename.needKey  = [](HWND owner) { return claude::HasKey() || AskForClaudeKey(owner); };
        return AskForName(hwnd_, std::move(rename));
    }
    case IDM_REFACTOR_SIGNATURE: {
        symbols::Unsaved unsaved = UnsavedSymbols();
        auto signature = std::make_unique<claude::SignatureTask>(*snapshot, unsaved, path, text, caret, read);
        checkOwner(signature->Subject());
        ask.title   = L"Change Signature";
        ask.label   = L"New declaration, or in words what is to change. Enter asks Claude, Shift+Enter begins another line.";
        ask.input   = signature->Declaration();
        ask.code    = true;
        ask.state   = L"Looking for the uses ...";
        ask.search  = ReferenceJob(signature->Subject(), std::move(unsaved));
        ask.onFound = [target = signature.get(), busy = symbols_.Busy()](const std::vector<ReferenceSearch::File>& files) {
            target->SetReferences(files);
            return target->Summary() + (busy ? L" The files are still being read, so some uses may be missing." : L"");
        };
        task = std::move(signature);
        break;
    }
    case IDM_REFACTOR_EXTRACT:
        ask.title = L"Extract Function";
        ask.label = L"Name of the new function, or a hint; without one Claude chooses the name. Enter asks Claude.";
        ask.state = L"The selected code moves into a function of its own.";
        task = std::make_unique<claude::ExtractTask>(*snapshot, path, text, begin, end, read);
        break;
    default: {
        using Kind = claude::CommentTask::Kind;
        const Kind kind = command == IDM_DOCUMENT_SYMBOL ? Kind::Symbol : command == IDM_DOCUMENT_FILE ? Kind::File : Kind::Code;
        auto comments = std::make_unique<claude::CommentTask>(kind, *snapshot, path, text,
                                                              kind == Kind::Symbol ? std::pair(caret, caret) : std::pair(begin, end), read);
        ask.title  = (kind == Kind::Code ? L"Comment " : L"Document ") + comments->Label();
        ask.label  = L"What Claude should know or do differently, if there is something. Enter asks again.";
        ask.atOnce = true;
        task = std::move(comments);
        break;
    }
    }
    ask.task = task.get();
    return AskClaude(hwnd_, std::move(ask));
}

/// Puts the changes into the files as one step to undo. They are saved like all other ones.
void MainWindow::ApplyChanges(const std::vector<refactoring::FileChange>& changes)
{
    const refactoring::FileChange* own = nullptr;
    try {
        if (loader_.Running() && !loader_.Request().add) {
            throw xml::Error(L"Wait until the file is loaded, or cancel that with Escape.");
        }
        std::vector<EditedFiles::Edit> edits;
        for (const refactoring::FileChange& change : changes) {
            const std::wstring name = change.path.filename().wstring();
            std::string before = edited_.Open(change.path);
            const TextFile file = DecodeTextFile(change.path, before);
            if (!file.error.empty() || file.text != change.before) {
                throw xml::Error(name + L" has changed in the meantime.");
            }
            if (Encodable(change.after, file.codePage) != change.after) {
                throw xml::Error(L"The changes have characters that the encoding of " + name + L" does not have.");
            }
            std::string after = EncodeTextFile(change.after, file);
            if (after != before) {
                edits.push_back({change.path, std::move(before), std::move(after)});
            }
            if (EqualNoCase(change.path.native(), editor_->file.Path())) {
                own = &change;
            }
        }
        if (edits.empty()) {
            return;
        }
        edited_.Change(std::move(edits));
    } catch (const xml::Error& error) {
        MessageBoxW(hwnd_, error.Message().c_str(), L"Changes to the Code", MB_OK | MB_ICONERROR);
        return;
    }
    if (own) {
        ShowFile(*editor_, own->path, editor_->editable);
        if (Document* document = documents_.At(documents_.Find(own->path))) {
            document->preview = false;
        }
    }
    ShowOtherEditors();
    MarkModified();
    UpdateTitle();
    ShowFileStatus();
    SetStatus(changes.size() == 1 ? L"Changed " + changes.front().path.filename().wstring()
                                  : L"Changed " + std::to_wstring(changes.size()) + L" files; Undo takes all of it back");
}
