#pragma once

#include <windows.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ClaudeClient.h"
#include "CodeStyles.h"
#include "CompletionList.h"
#include "Debugger.h"
#include "FindBar.h"
#include "LineDiff.h"
#include "MiniMap.h"
#include "NextEdit.h"
#include "Outline.h"
#include "SymbolBar.h"
#include "TextFile.h"
#include "TextSearch.h"
#include "TextTip.h"
#include "VersionControl.h"

/// Shows the content of a file with Scintilla and lets the user change it, or shows the reason why
/// there is none. It writes nothing: the parent takes the changed text, in the encoding of the file,
/// and has the steps to undo.
///
/// As in ClipWatch there is a search bar above the text, and a minimap on the right. Dragging the left
/// edge of the minimap changes its width. A C++ file has a bar with its symbols at the top, if there are any.
class FileView : private FindBar::Owner, private SymbolBar::Owner, private CompletionList::Owner {
public:
    /// The parent gets WM_COMMAND with this code when the search bar was opened or closed.
    static constexpr int kFindToggled = 1;
    /// And with this one when the selection or the zoom has changed.
    static constexpr int kStatusChanged = 2;
    /// The user has changed the text.
    static constexpr int kEdited = 3;
    /// Now TakeEdit() returns one step to undo, and another one has begun.
    static constexpr int kStepDone = 4;
    /// The user tries to change a text that cannot be changed now, see ReadOnlyReason().
    static constexpr int kReadOnly = 5;
    /// The text has lost the focus.
    static constexpr int kLeft = 6;
    /// There is something to tell, see Message().
    static constexpr int kMessage = 7;
    /// A click with Ctrl on the name or the #include at the caret, to go to what it stands for.
    static constexpr int kFollow = 8;
    /// The user has chosen a symbol in the bar, see ChosenSymbol().
    static constexpr int kSymbolChosen = 9;
    /// A click beside a line, for a breakpoint there. The caret is in it now.
    static constexpr int kBreakpoint = 10;
    /// The symbols were read again, as the text is another one.
    static constexpr int kSymbolsRead = 11;
    /// The text has changed, and nothing for a moment since. The step to undo may still go on.
    static constexpr int kSettled = 12;

    static constexpr int kMinMiniMapWidth = 30; ///< At 96 DPI, as all widths of the minimap.
    static constexpr int kMaxMiniMapWidth = 300; ///< There the text is about as large as in the editor.

    static constexpr int kMinZoom = -10; ///< In points, as Scintilla limits it.
    static constexpr int kMaxZoom = 60;
    static constexpr int kLarger  = 2; ///< Points more than the font of the window: usually 11, as in C++Builder.

    /// Registers the window classes, also those of Scintilla; once, before the first Create().
    static bool Register(HINSTANCE instance);
    /// After the last window is gone.
    static void Unregister();

    bool Create(HWND parent, int id);
    HWND Handle() const { return hwnd_; }

    /// Reads the file and shows it, unless it is the one that is shown already. An open search goes
    /// on in the new file.
    void Show(const std::wstring& path);
    /// Shows a text of the file that is not saved yet. If the file is shown already, only what differs
    /// is replaced, and the place in it stays; with the focus the caret goes to the change.
    /// Returns whether it was shown already, so that the breakpoints have followed their lines.
    bool Show(const std::wstring& path, const std::string& bytes);
    /// Whether the file can be changed at all; false for one in an archive.
    void SetEditable(bool editable);
    /// For a while, such as during loading.
    void SetLocked(bool locked);
    std::wstring ReadOnlyReason() const;

    /// The bytes of the file before and after a change by the user.
    struct Edit {
        std::string before;
        std::string after;
    };
    /// What has changed since the last call, or since the file is shown.
    std::optional<Edit> TakeEdit();
    /// Whether there is something to take.
    bool Changed() const { return changed_; }
    const std::wstring& Path() const { return path_; }
    /// Shows the reason why there is no file, under a title that stands for its path.
    void ShowProblem(const std::wstring& title, const std::wstring& problem);
    /// Selects the place and scrolls to it.
    void Reveal(const TextPosition& position);
    /// Likewise, in bytes from the start of the text.
    void Reveal(size_t begin, size_t end);
    /// Moves a declaration as one step to undo, along with its breakpoints, and goes there. Returns false if the text cannot
    /// be changed.
    bool Rearrange(const outline::Change& change);
    /// Where the user is in the text, for coming back to the file.
    struct State {
        sptr_t anchor = 0;
        sptr_t caret = 0;
        sptr_t line = 0; ///< The first one that is to be seen.
        int offset = 0;  ///< Scrolled to the right, in pixels.
        std::vector<sptr_t> folded;
    };
    State GetState() const;
    /// The file may have changed in the meantime.
    void Restore(const State& state);
    /// What the lines are compared with, until another file is shown; nullptr if there is nothing. Those that differ are
    /// marked on the left and on the minimap.
    void SetOriginal(std::shared_ptr<const vc::Original> original);
    /// Goes to the next or the previous of them. Returns false if there is none.
    bool GoToChange(bool forward);
    /// Of the debugger, until another file is shown. They move along with the text.
    ///
    /// @param lines  From 1.
    /// @param bound  Those of them where the program stops.
    void SetBreakpoints(const std::vector<size_t>& lines, const std::vector<size_t>& bound);
    /// Where they are now.
    std::vector<size_t> Breakpoints() const;
    /// Whether the language of the text has them.
    bool CanBreak() const { return HasText() && language_ == Language::Cpp; }
    /// @param line   Where the program is stopped, from 1; nothing if it is not or if that is elsewhere.
    /// @param inner  The line is the next one that it executes, not one with a call that has not returned yet.
    void SetExecution(std::optional<size_t> line, bool inner);
    /// Tells what an expression has as its value; nothing if there is none.
    using Evaluate = std::function<std::optional<debug::Variable>(const std::wstring& expression)>;
    /// For what is under the mouse, while a program is stopped; otherwise nullptr.
    void SetEvaluate(Evaluate evaluate);
    /// The selection if it is short, otherwise the name at a position with the objects before it, such as "a->b[2].c".
    std::string ExpressionAt(sptr_t position) const;

    /// Hides the view.
    void Clear();
    bool Visible() const { return !path_.empty(); }
    /// For a while, although a file is shown, since the designer takes its place.
    void SetHidden(bool hidden);
    /// In bytes from the start of the text.
    size_t CaretPosition() const { return static_cast<size_t>(sci_(SCI_GETCURRENTPOS)); }
    /// In UTF-8, as the user sees it now.
    std::string Text() const { return TextOf(0, sci_(SCI_GETLENGTH)); }
    /// The same as a line and a column, without a length.
    TextPosition Caret() const;
    /// False as well if the file cannot be shown.
    bool HasText() const { return Visible() && file_.error.empty(); }
    /// Language, encoding and line ends for the status bar; empty if there is no text.
    std::wstring Description() const;
    /// Where the encoding is in that: the first character and the one after the last.
    std::pair<size_t, size_t> EncodingPlace() const;
    /// The encoding of the file, without its text.
    const TextFile& Encoding() const { return file_; }
    /// The bytes of the file, without what was typed since the last step.
    const std::string& Bytes() const { return base_; }
    /// Shows the same bytes again after the user has chosen another encoding, at the same place in the text.
    void Reread();
    /// Whether the text is all there and may be written, also in another encoding.
    bool CanRecode() const { return HasText() && editable_ && !locked_ && exact_; }
    /// Line and column of the caret or of the selection, and how much is selected; empty if there is
    /// no text.
    std::wstring SelectionText() const;
    /// Line and column of the caret, from 1 and in characters as in the status bar.
    std::pair<size_t, size_t> CaretPlace() const;
    /// What is selected; several selections one after the other.
    std::wstring SelectedText() const;
    bool HasSelection() const { return !sci_(SCI_GETSELECTIONEMPTY); }
    /// From the first selected byte to the one after the last.
    std::pair<size_t, size_t> SelectionRange() const
    {
        return {static_cast<size_t>(sci_(SCI_GETSELECTIONSTART)), static_cast<size_t>(sci_(SCI_GETSELECTIONEND))};
    }
    /// From 0.
    size_t LineAt(size_t position) const { return static_cast<size_t>(sci_(SCI_LINEFROMPOSITION, position)); }

    /// What to do with the selection, or with the line or the comment at the caret.
    enum class CommentCommand { ToggleLines, AddBlock, RemoveBlock };
    void Comment(CommentCommand command);
    /// Whether the language of the text has such comments and the text can be changed.
    bool CanComment(CommentCommand command) const;
    /// Why a command did nothing, or which key is to follow; empty if that is over.
    const std::wstring& Message() const { return note_; }
    /// Another command has come after Ctrl+K.
    void CancelChord() { SetChord(false); }

    void SetFont(HFONT font, UINT dpi);
    void SetOptions(const TextOptions& options);
    /// Takes over the colors of the theme.
    void ApplyTheme();
    /// In points, added to the size of the font.
    int Zoom() const { return static_cast<int>(sci_(SCI_GETZOOM)); }
    void SetZoom(int points) { sci_(SCI_SETZOOM, static_cast<uptr_t>(points)); }
    /// Relative to the size without zoom.
    int ZoomPercent() const;
    /// Tells which bytes of the text belong to the operator at a place; nothing if there is no function for it to go to.
    using FindOperator = std::function<std::optional<std::pair<size_t, size_t>>(size_t position)>;
    void SetFindOperator(FindOperator find) { findOperator_ = std::move(find); }

    /// What the parent knows about a place in a C++ text, in bytes, see Completion.h.
    struct Knowledge {
        std::function<symbols::Completions(size_t position, bool asked)> complete;
        std::function<symbols::Call(size_t position)> call;
        std::function<symbols::Meaning(size_t position)> meaning;
        /// The headers to include for the name at a place.
        std::function<symbols::MissingHeaders(size_t position)> missing;
        /// Of a declaration in any file.
        std::function<symbols::Description(const std::filesystem::path& path, size_t at, const std::string& name)> describe;
        /// Whether files are still being read, so that something may be missing.
        std::function<bool()> reading;
        /// Name and text of the header for a source; both empty if there is none.
        std::function<std::pair<std::string, std::string>()> header;
    };
    void SetKnowledge(Knowledge knowledge);
    /// @param suggest    The list and the parameters open while the user types; otherwise only when asked for.
    /// @param quickInfo  A name under the mouse shows its declaration.
    void SetAssistance(bool suggest, bool quickInfo);
    /// Whether typing an opening bracket or quote in C++, Pascal or PowerShell adds the closing one.
    void SetCloseBrackets(bool close);
    /// Opens the list of what can be typed at the caret.
    void Suggest();
    bool CanSuggest() const;
    /// Shows the parameters of the function whose brackets the caret is in.
    void ShowParameters();
    bool HasParameters() const;
    /// Asks Claude for the code that follows at the caret, and before that for the key if there is none.
    void Continue();
    /// Whether Claude is asked without that, when the user pauses.
    void SetContinue(bool byItself);
    /// Asks Claude for the change that follows from what the user has changed.
    void SuggestEdit();
    /// Likewise, after each change.
    void SetNextEdit(bool byItself);

    /// Below the caret, in screen coordinates, for a menu.
    POINT MenuPoint() const;
    /// Opens a menu above the point, in screen coordinates.
    void ShowZoomMenu(POINT point);
    void Move(const RECT& area);

    /// Shown instead of the vertical scroll bar.
    void SetMiniMap(bool show);
    void SetMiniMapWidth(int width);
    int MiniMapWidth() const { return miniMapWidth_; }

    /// Opens the search bar; a selection within one line becomes the text to search for.
    void ShowFind();
    void HideFind();
    bool FindVisible() const { return findVisible_; }
    /// Whether the file has symbols and thus the bar for them.
    bool SymbolsVisible() const { return symbolsVisible_; }
    /// Whether the text has changed since they were read.
    bool SymbolsStale() const { return symbolsStale_; }
    /// Opens the list in the bar.
    void ShowSymbols();
    /// Closes it and everything else that is in front of the text, such as after the window has moved.
    void CloseSymbols()
    {
        symbolBar_.Close();
        CloseAssistance();
    }
    const TextPosition& ChosenSymbol() const { return chosenSymbol_; }
    /// Selects the next or the previous match; opens the search bar if there is nothing to search for.
    void FindNext(bool forward);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK EditorProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                       DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void OnNotify(const NMHDR& header);

    void OnQueryChanged() override;
    void OnFindNext(bool forward) override { FindNext(forward); }
    void OnCloseFind() override { HideFind(); }

    void OnSymbolChosen(const TextPosition& position) override;
    void OnLeaveSymbols() override;
    void OnListSymbols() override;
    void UpdateSymbols();
    void UpdateSymbolCaret();

    bool CreateControls();
    void Layout();
    void SetFile(const std::wstring& path, TextFile file, std::string bytes);
    void SetText();
    bool ReplaceText(const TextFile& file, const std::string& bytes);
    sptr_t PositionOf(const TextPosition& position) const;
    void UpdateReadOnly();
    void OnTyped(const SCNotification& change);
    void OnInsertCheck(const SCNotification& change);
    void OnNewLine();
    bool OnCommentKey(WPARAM key, LPARAM data);
    void SetChord(bool begun);
    void Tell(const std::wstring& note);
    void ShowEditMenu(POINT point);
    void AddInclude(const symbols::Header& header);
    struct Range {
        sptr_t start = 0;
        sptr_t end = 0;
        bool operator==(const Range&) const = default;
    };
    std::optional<Range> LinkAt(POINT point);
    std::optional<Range> OperatorAt(sptr_t position);
    void SetLink(const std::optional<Range>& link);
    void UpdateLink();
    void FollowLink();
    std::optional<LRESULT> OnLinkMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void Notify(int code) const;

    // While typing, see FileViewCompletion.cpp
    void OnCompletionChosen() override;
    TextTip::Content OnDescribe(const symbols::Completion& item) override;
    void OnCharacter(int character);
    void OnCaretMoved(bool scrolled);
    bool OnAssistKey(WPARAM key);
    void OnAssistTimer();
    void AssistSoon(bool& due);
    void CloseAssistance();
    void FindSuggestions(bool asked);
    void ShowSuggestions(std::vector<symbols::Completion> items, bool asked);
    void UpdateSuggestions();
    bool Commit(bool always);
    TextTip::Content Describe(const std::string& declaration, const std::filesystem::path& path, size_t at,
                              const std::string& name) const;
    void UpdateCall(bool asked);
    void ShowCall();
    void CloseCall();
    void OnHover(sptr_t position);
    bool ShowValue(sptr_t position);
    void UpdateDwellTime();
    RECT PlaceOf(sptr_t position) const;

    // Brackets and quotes, see FileViewBrackets.cpp
    bool CanClose() const;
    bool NeedsCloser(sptr_t typed) const;
    void CloseTyped(int character);
    bool SkipCloser(WPARAM character);
    bool DeletePair();
    bool SplitBraces(const std::string& indent);
    void MovePairs(const SCNotification& change);
    void ForgetPairs();

    // What Claude suggests, see FileViewContinuation.cpp
    void ContinueSoon();
    void AskToContinue(bool asked);
    void OnContinued(WPARAM run);
    void ShowContinuation();
    void ClearContinuation();
    void DropContinuation();
    void UpdateContinuation();
    void TakeContinuation();

    // The next change that Claude suggests, see FileViewNextEdit.cpp
    void EditSoon();
    void AskForEdit(bool asked);
    continuation::Place EditPlace() const;
    void OnEditFound(WPARAM run);
    std::string DismissalOf(const nextedit::Edit& edit) const;
    bool NextEditVisible() const;
    void TellNextEdit();
    void ShowNextEdit();
    void ClearNextEdit();
    void DropNextEdit();
    void DismissNextEdit();
    void UpdateNextEdit();
    void TakeNextEdit();

    void UpdateMargins();
    void UpdateChanges();
    sptr_t CharactersBefore(sptr_t position) const;
    void HighlightBraces();
    void HighlightSelectedWord();

    void Search();
    void ClearSearch();
    void UpdateFindStatus();
    void UpdateLineFilter();
    void ToggleFilter(sptr_t line);
    std::string TextOf(sptr_t start, sptr_t end) const { return ::TextOf(sci_, start, end); }

    bool OnMiniMapEdge(POINT point) const;
    void DragMiniMapEdge(int x);
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    static constexpr UINT_PTR kAssistTimer = 4; ///< The others are in FileView.cpp.
    static constexpr UINT_PTR kContinueTimer = 5;
    static constexpr UINT_PTR kEditTimer = 6;
    static constexpr UINT kContinueMessage = WM_APP + 1; ///< See claude::Client.
    static constexpr UINT kEditMessage = WM_APP + 3;
    static constexpr int kDwellTime = 500;      ///< Of the mouse on a name, in ms.

    HWND hwnd_ = nullptr;
    HWND editor_ = nullptr;
    HWND message_ = nullptr; ///< In place of the editor if there is no text.
    Sci sci_;
    SymbolBar symbolBar_; ///< Above the search bar.
    FindBar find_;
    MiniMap miniMap_;
    int pointSize_ = 9 + kLarger;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    std::wstring path_; ///< Empty if nothing is shown.
    TextFile file_;     ///< Its text is only in the control.
    std::optional<size_t> unsaved_; ///< Hash of the text if it does not come from the disk.
    std::string base_;              ///< The bytes of the file without what the user has changed since.
    std::optional<std::string> step_; ///< The bytes at the end of a step, while the next one begins.
    bool changed_  = false;         ///< The user has changed the text since base_.
    bool setting_  = false;         ///< The text is changed here, not by the user.
    bool editable_ = false;
    bool locked_   = false;
    bool hidden_   = false;
    bool exact_    = false;         ///< Encoding the text again gives the same bytes.
    Language language_ = Language::None;

    std::shared_ptr<const vc::Original> original_;
    std::vector<LineChange> changes_; ///< In the order of the text.

    FindOperator findOperator_;
    struct Asked {
        sptr_t position = 0;
        std::optional<Range> link;
    };
    std::optional<Asked> asked_;    ///< The last answer, as long as the mouse is there.
    std::optional<Range> link_;     ///< Under the mouse while Ctrl is held; Ctrl+click goes there.
    struct Press {
        WPARAM wParam = 0;
        LPARAM lParam = 0;
        Range link;
    };
    std::optional<Press> pressed_;  ///< The mouse button on a link, which can still become a selection.
    bool chord_ = false;            ///< Ctrl+K was pressed, and its second key is to follow.
    std::wstring note_;

    bool symbolsVisible_ = false;
    bool symbolsStale_ = false; ///< The text has changed since they were read.
    TextPosition chosenSymbol_;

    Knowledge knowledge_;
    bool suggest_ = true;
    bool suggestDue_ = false; ///< With the next kAssistTimer.
    bool callDue_ = false;
    CompletionList list_;
    symbols::Completions suggestions_;
    std::string found_;       ///< The letters of the word that these were found with.
    std::string filter_;      ///< Those that it has now.
    TextTip callTip_;
    symbols::Call call_;
    size_t signature_ = 0;    ///< The one that is shown.
    bool signatureChosen_ = false; ///< By the user.
    std::vector<std::optional<symbols::Description>> descriptions_; ///< Of the signatures, as far as they were shown.
    TextTip hoverTip_;
    bool quickInfo_ = true;
    Evaluate evaluate_;

    struct Pair {
        sptr_t open = 0;
        sptr_t close = 0;
    };
    std::vector<Pair> pairs_; ///< Around the caret, closed by themselves, from the outer to the inner one.
    bool closeBrackets_ = true;

    claude::Client claude_;
    struct Continuation {
        sptr_t at = 0;
        std::string code;
    };
    std::optional<Continuation> continuation_; ///< What Claude suggests to insert at the caret.
    std::optional<sptr_t> continuationLine_;   ///< Where it is shown.
    sptr_t continueAt_ = 0;         ///< The caret when Claude was asked.
    bool continueAsked_ = false;    ///< By the user.
    bool continueByItself_ = false;
    bool continueFailed_ = false;   ///< The last time by itself.

    claude::Client editClient_;
    nextedit::Recent recent_;
    std::optional<nextedit::Edit> nextEdit_; ///< What Claude suggests to change.
    bool nextEditShown_ = false;
    std::string editText_;          ///< This and the next ones are what Claude was asked with.
    std::string editBefore_;
    std::vector<LineChange> editChanges_;
    sptr_t editCaret_ = 0;
    bool editAsked_ = false;        ///< By the user.
    bool editStale_ = false;        ///< The text has changed since the last UpdateNextEdit().
    bool editByItself_ = false;
    int editFailures_ = 0;          ///< One after the other, by itself.
    std::vector<std::string> dismissed_; ///< In this file, see DismissalOf().

    bool findVisible_ = false;
    bool searchStale_ = false;   ///< The text has changed since the last search.
    bool linesFiltered_ = false; ///< Lines without a match are hidden.
    bool filterPaused_ = false;  ///< All lines are shown after a double click, although the filter is on.
    TextSearch search_;
    sptr_t shownLines_ = 0;      ///< Left by the filter.

    bool miniMapVisible_ = true;
    int miniMapWidth_ = 60;
    RECT miniMapEdge_{};         ///< Where the mouse changes the width.
    bool resizing_ = false;      ///< The mouse drags it.
    int resizeOffset_ = 0;       ///< Cursor to edge, in pixels.
};
