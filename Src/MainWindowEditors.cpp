// The files in the main window and in windows of their own.

#include "MainWindow.h"

#include <algorithm>
#include <utility>

#include "Theme.h"
#include "resource.h"

namespace {

constexpr int kFloatWidth  = 480; // at 96 DPI, the least of a window that is new
constexpr int kFloatHeight = 360;
constexpr int kFloatShift  = 32;  // from where the file was, and from one window to the next

bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return EqualNoCase(a.native(), b.native());
}

} // namespace

// --- Which one ---

/// For the active document; the one in the main window for all that have a tab there.
Editor& MainWindow::EditorOf(const Document& document)
{
    for (const std::unique_ptr<Editor>& editor : fileWindows_) {
        if (document.floating && SamePath(editor->document, document.path)) {
            return *editor;
        }
    }
    return mainEditor_;
}

Editor* MainWindow::EditorWith(HWND control) const
{
    const auto found = std::ranges::find_if(editors_, [control](const Editor* editor) {
        return control && (editor->Contains(control) || editor->file.Handle() == control || editor->tabs.Handle() == control);
    });
    return found == editors_.end() ? nullptr : *found;
}

/// nullptr if it is the window of a panel.
Editor* MainWindow::EditorIn(const FloatingPanel& window) const
{
    const auto found = std::ranges::find(editors_, &window, [](const Editor* editor) { return &editor->window; });
    return found == editors_.end() ? nullptr : *found;
}

void MainWindow::FollowFocus()
{
    const HWND focus = GetFocus();
    if (focus == std::exchange(followedFocus_, focus)) {
        return;
    }
    if (const Editor* editor = EditorWith(focus); editor && editor != editor_) {
        ActivateDocument(documents_.Find(editor->document), false);
    }
}

void MainWindow::FocusEditor(Editor& editor)
{
    if (!Designing(editor) && !editor.file.HasText()) {
        return;
    }
    if (&editor == &mainEditor_ && maximized_ && *maximized_ != Zone::Files) {
        RestorePanels();
    }
    SetFocus(Designing(editor) ? editor.designer.ViewHandle() : editor.file.Handle());
}

/// The one with a tab in the main window that is shown or was so last.
size_t MainWindow::DockedDocument() const
{
    const std::vector<Document>& all = documents_.All();
    if (const size_t shown = documents_.Find(mainEditor_.document); shown != Documents::kNone && !all[shown].floating) {
        return shown;
    }
    const std::vector<size_t> order = documents_.ByUse();
    const auto found = std::ranges::find_if(order, [&all](size_t index) { return !all[index].floating; });
    return found == order.end() ? Documents::kNone : *found;
}

/// Something was typed into a file and is not in EditedFiles yet.
bool MainWindow::Typed() const
{
    return std::ranges::any_of(editors_, [](const Editor* editor) { return editor->file.Changed(); });
}

void MainWindow::LockFiles(bool lock)
{
    filesLocked_ = lock;
    for (Editor* editor : editors_) {
        editor->file.SetLocked(lock);
    }
}

// --- Windows of their own ---

/// The controls are children of the parent.
bool MainWindow::CreateEditor(Editor& editor, HWND parent)
{
    if (!editor.file.Create(parent, kFileId) || !editor.tabs.Create(parent, kFileTabsId, {L"Design", L"Text"}) ||
        !editor.designer.Create(parent, kDesignerId, kFormPanelId, *this)) {
        return false;
    }
    editor.file.SetFindOperator([this, &editor](size_t position) {
        return &editor == editor_ ? OperatorAt(position) : std::nullopt;
    });
    editor.file.SetKnowledge(KnowledgeFor(editor));
    return true;
}

/// With a window that is not visible yet. Returns nullptr if that fails.
Editor* MainWindow::AddEditor(const Document& document)
{
    RECT bounds{};
    if (const auto known = std::ranges::find_if(
            floatingFiles_, [&document](const Settings::FloatingFile& file) { return SamePath(file.path, document.path); });
        known != floatingFiles_.end()) {
        bounds = known->bounds;
    } else {
        GetWindowRect(mainEditor_.file.Handle(), &bounds);
        bounds.right  = std::max<LONG>(bounds.right, bounds.left + Scale(kFloatWidth));
        bounds.bottom = std::max<LONG>(bounds.bottom, bounds.top + Scale(kFloatHeight));
        const int shift = Scale(kFloatShift) * static_cast<int>(1 + fileWindows_.size());
        OffsetRect(&bounds, shift, shift);
    }
    auto editor = std::make_unique<Editor>();
    if (!editor->window.Create(hwnd_, document.path.filename().c_str(), Settings::OntoMonitor(bounds), *this) ||
        !CreateEditor(*editor, editor->window.Handle())) {
        return nullptr;
    }
    editor->document = document.path;
    editor->design   = view_.designer;
    editor->tabs.SetActive(editor->design ? 0 : 1);
    ShowWindow(editor->tabs.Handle(), SW_HIDE); // until ShowDesignerIn() needs them
    editor->file.SetZoom(editor_->file.Zoom());
    editor->file.SetMiniMapWidth(editor_->file.MiniMapWidth());
    editor->file.SetMiniMap(view_.miniMap);
    editor->file.SetOptions(view_.text);
    editor->file.SetLocked(filesLocked_);
    editor->file.ApplyTheme();
    editor->designer.SetStructureHeight(editor_->designer.StructureHeight());
    editor->designer.SetAids(view_.formGrid, view_.formGuidelines);
    editor->designer.SetLocked(view_.lockControls);
    editor->file.SetAssistance(view_.suggestions, view_.quickInfo);
    editor->file.SetCloseBrackets(view_.closeBrackets);
    editor->file.SetContinue(view_.claudeContinues);
    editor->file.SetNextEdit(view_.claudeSuggestsEdits);
    editor->designer.ShowNonVisual(!iconsHidden_);
    editor->designer.ApplyTheme();

    // The properties of a form are where those of the other ones are.
    const HWND panel  = editor->designer.PanelHandle();
    const HWND beside = mainEditor_.designer.PanelHandle();
    const FloatingPanel& properties = floats_[static_cast<size_t>(Panel::Properties)];
    SetParent(panel, GetParent(beside));
    editor->designer.SetPanelFont(panelFonts_[static_cast<size_t>(Panel::Properties)],
                                  properties.Handle() ? properties.Dpi() : dpi_);
    RECT area{};
    GetWindowRect(beside, &area);
    MapWindowPoints(nullptr, GetParent(beside), reinterpret_cast<POINT*>(&area), 2);
    editor->designer.MovePanel(area);
    EnableWindow(panel, IsWindowEnabled(beside)); // see EnableCovered()

    editors_.push_back(editor.get());
    fileWindows_.push_back(std::move(editor));
    OnFloatLayout(editors_.back()->window);
    return editors_.back();
}

/// Makes the windows of the files that are to have one, and removes those of the files that were docked or closed.
void MainWindow::UpdateEditors()
{
    for (size_t i = fileWindows_.size(); i-- > 0;) {
        Editor& editor = *fileWindows_[i];
        const Document* document = documents_.At(documents_.Find(editor.document));
        if (document && document->floating) {
            continue;
        }
        RememberFloat(editor, !document);
        if (GetActiveWindow() == editor.window.Handle()) {
            SetActiveWindow(hwnd_); // Windows might choose another program otherwise
        }
        ShowWindow(editor.window.Handle(), SW_HIDE);
        editor.designer.SetVisible(false, false);
        if (editor_ == &editor) {
            editor_ = &mainEditor_;
        }
        std::erase(editors_, &editor);
        closedWindows_.push_back(std::move(fileWindows_[i]));
        fileWindows_.erase(fileWindows_.begin() + static_cast<std::ptrdiff_t>(i));
        PostMessageW(hwnd_, kClosedMessage, 0, 0); // this may be in the middle of one of its messages
    }
    for (size_t i = 0; i < documents_.All().size(); ++i) {
        Document& document = *documents_.At(i);
        if (document.floating && &EditorOf(document) == &mainEditor_ && !AddEditor(document)) {
            document.floating = false;
        }
    }
}

/// What the ones without the active document show, with what has changed there because of another file.
void MainWindow::ShowOtherEditors()
{
    for (Editor* editor : std::vector(editors_)) {
        if (editor == editor_) {
            continue;
        }
        const Document* document = documents_.At(editor == &mainEditor_ ? DockedDocument() : documents_.Find(editor->document));
        if (document) {
            const bool another = editor->file.Path() != document->path.native();
            ShowDocumentIn(*editor, *document);
            ShowDesignerIn(*editor);
            if (another && document->designed && Designing(*editor)) {
                editor->designer.Reveal(*document->designed);
            }
        } else {
            editor->document.clear();
            editor->file.Clear();
            ShowDesignerIn(*editor);
        }
    }
}

/// Once the files are in them.
void MainWindow::ShowEditorWindows()
{
    for (const std::unique_ptr<Editor>& editor : fileWindows_) {
        if (started_ && !IsWindowVisible(editor->window.Handle())) {
            ShowWindow(editor->window.Handle(), SW_SHOWNA);
        }
    }
}

/// The text or the designer, with the tabs of a form file below.
void MainWindow::LayoutEditor(Editor& editor, RECT area)
{
    if (FormShown(editor)) {
        const LONG top = std::max<LONG>(area.top, area.bottom - editor.tabs.Height());
        MoveWindow(editor.tabs.Handle(), area.left, top, std::max(0L, area.right - area.left), area.bottom - top, TRUE);
        area.bottom = top;
    }
    editor.file.Move(area);
    editor.designer.MoveView(area);
}

void MainWindow::FloatDocument(size_t index)
{
    const Document* document = documents_.At(index);
    if (!document || document->floating) {
        return;
    }
    const std::filesystem::path path = document->path;
    FinishEditing();
    RestorePanels(); // so that a new window gets the usual size
    ActivateDocument(documents_.Find(path), false);
    KeepState(*editor_);
    if (Document* present = documents_.At(documents_.Find(path))) {
        present->floating = true;
        present->preview  = false;
        ShowSelection();
        FocusFile();
        SaveView();
    }
}

void MainWindow::DockDocument(size_t index)
{
    const Document* document = documents_.At(index);
    if (!document || !document->floating) {
        return;
    }
    const std::filesystem::path path = document->path;
    FinishEditing();
    ActivateDocument(documents_.Find(path), false);
    KeepState(*editor_);
    if (Document* present = documents_.At(documents_.Find(path))) {
        present->floating = false;
        ShowSelection();
        SetFocus(hwnd_);
        FocusFile();
    }
}

/// Whether the file had a window of its own when it was closed.
bool MainWindow::FloatWanted(const std::filesystem::path& file) const
{
    return std::ranges::any_of(floatingFiles_, [&file](const Settings::FloatingFile& known) {
        return known.floating && SamePath(known.path, file);
    });
}

/// Where the window is, and whether the file gets it again when it is opened the next time.
void MainWindow::RememberFloat(const Editor& editor, bool floating)
{
    const RECT bounds = editor.window.Bounds();
    const auto known  = std::ranges::find_if(floatingFiles_, [&editor](const Settings::FloatingFile& file) {
        return SamePath(file.path, editor.document);
    });
    if (known == floatingFiles_.end() || known->floating != floating || !EqualRect(&known->bounds, &bounds)) {
        Settings::SaveFloatingFile({editor.document, bounds, floating});
        floatingFiles_ = Settings::LoadFloatingFiles();
    }
}
