#pragma once

#include <windows.h>
#include <commctrl.h>

#include <algorithm>
#include <array>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "BuildMonitor.h"
#include "BuildOutput.h"
#include "ChangesView.h"
#include "ChatView.h"
#include "CommandLine.h"
#include "ContentSearch.h"
#include "DebugFile.h"
#include "DebugView.h"
#include "Debugger.h"
#include "DocumentTabs.h"
#include "Documents.h"
#include "EditedFiles.h"
#include "Editor.h"
#include "ExplorerView.h"
#include "FilterBar.h"
#include "Loader.h"
#include "NavigationHistory.h"
#include "PanelTitle.h"
#include "OutlineView.h"
#include "ParallelStacks.h"
#include "Places.h"
#include "ProjectTree.h"
#include "PropertyPanel.h"
#include "SavedSearches.h"
#include "ReferenceSearch.h"
#include "Refactoring.h"
#include "ReferencesView.h"
#include "ScriptRun.h"
#include "SearchesView.h"
#include "Settings.h"
#include "SettingsPage.h"
#include "StartHistory.h"
#include "StartedPrograms.h"
#include "Subversion.h"
#include "SymbolIndex.h"
#include "SymbolSearch.h"
#include "TabStrip.h"
#include "ToolCommand.h"
#include "ToolbarArea.h"
#include "Unit.h"
#include "VersionControl.h"
#include "VisualStudio.h"
#include "WorkingFiles.h"
#include "WorkingFilesView.h"

/// The application window: menu, toolbar, on the left the project tree, then the open files with their tabs,
/// and the status bar. The other pages, such as the properties, see SidePages, are on the left as well or on the right.
class MainWindow : private FilterBar::Owner,
                   private ExplorerView::Owner,
                   private SearchesView::Owner,
                   private DocumentTabs::Owner,
                   private WorkingFilesView::Owner,
                   private OutlineView::Owner,
                   private ChangesView::Owner,
                   private ChatView::Owner,
                   private FormDesigner::Owner,
                   private FloatingPanel::Owner {
public:
    MainWindow() = default;
    ~MainWindow();
    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    /// Shows the window as well, where it was the last time.
    bool Create(HINSTANCE instance, const Settings::View& view, int showCommand);
    HWND Handle() const { return hwnd_; }
    /// Moves the focus between the panes with the Tab key, also in the windows of the panels. Returns true if the message
    /// is done.
    bool HandleDialogKeys(MSG& message);
    /// Before the accelerators: those keys that mean something else on the settings page. Returns true if the message is
    /// done.
    bool HandleSettingsKeys(const MSG& message) { return settingsPage_.HandleFindKey(message); }
    /// Likewise those that mean something else while a program is being debugged.
    bool HandleDebugKeys(const MSG& message);
    /// Before each message: the commands are for the file that has the focus, in this window or in one of its own.
    void FollowFocus();
    /// After the window was closed: whether an update asks to start the program again.
    bool RestartWanted() const { return restart_; }
    /// What was open, for that.
    const std::vector<std::filesystem::path>& OpenFiles() const { return open_.files; }

    /// Reads .cbproj or .groupproj files in the background and then shows them, several in a
    /// temporary group. Until then, and on an error, the current content stays.
    ///
    /// @param place  Where to go then; without it to the last place there.
    void Open(std::vector<std::filesystem::path> files, std::optional<Place> place = std::nullopt);
    /// Likewise, but adds their projects to the current content: to the group that is open, otherwise
    /// to a temporary group that is made from it.
    ///
    /// @param place  Where to go then; without it the selection stays.
    void Add(std::vector<std::filesystem::path> files, std::optional<Place> place = std::nullopt);
    /// Shows a place in what is open, whatever its group is. A file that belongs to no project is shown
    /// as well.
    ///
    /// @param focus  Whether the file gets the focus.
    /// @param keep   Whether the file stays open when another one is selected.
    /// @return False if the file is not there; the status bar says so then.
    bool GoTo(const Place& place, bool focus = true, bool keep = true);

    /// What the program was started with.
    void Open(const CommandLine& line);
    /// Lets a window that has the group and the projects open already go to the file, also one of
    /// another process. Returns false if there is none.
    static bool HandOver(const CommandLine& line);

private:
    /// The parts of the status bar.
    enum StatusPart { kTextPart, kSelectionPart, kDescriptionPart, kZoomPart, kStatusParts };
    /// After a double click, as the tree takes the focus once more. The other messages are in MainWindow.cpp.
    static constexpr UINT kToFileMessage = WM_APP + 10;
    /// See OnReferencesFound().
    static constexpr UINT kReferencesMessage = WM_APP + 11;
    static constexpr UINT kClosedMessage = WM_APP + 12; ///< See UpdateEditors().
    static constexpr UINT kStatusMessage   = WM_APP + 13; ///< See OnStatusRead().
    static constexpr UINT kTortoiseMessage = WM_APP + 14; ///< See OnTortoiseClosed().
    static constexpr UINT kOriginalMessage = WM_APP + 15; ///< See OnOriginalsRead().
    static constexpr UINT kDebugMessage    = WM_APP + 16; ///< See OnDebugNews().
    static constexpr UINT_PTR kReferencesTimer = 9; ///< See CompleteReferences(). The others are there as well.
    static constexpr UINT kReferencesInterval  = 500; ///< ms
    // The controls of each Editor. The other ones are in MainWindow.cpp.
    static constexpr int kFileId      = 105;
    static constexpr int kFileTabsId  = 109;
    static constexpr int kDesignerId  = 110;
    static constexpr int kFormPanelId = 111;

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void OnFilterChanged() override;
    void OnLeaveFilter() override;
    void OnFilterFocus() override;
    void OnExplorerSelection(bool focus) override;
    void OnExplorerFocus() override { OnFilterFocus(); }
    void OnTabSelected(size_t index) override { ActivateDocument(TabDocument(index), true); }
    void OnTabClosed(size_t index) override { CloseDocument(TabDocument(index)); }
    void OnTabKept(size_t index) override { KeepDocument(TabDocument(index)); }
    void OnTabMaximized(size_t index) override;
    void OnTabFloated(size_t index) override { FloatDocument(TabDocument(index)); }
    void OnTabMoved(size_t from, size_t to) override;
    void OnTabMenu(size_t index, POINT point) override;
    void OnWorkingFile(const std::filesystem::path& path, bool focus) override;
    void OnCloseWorkingFile(const std::filesystem::path& path) override;
    void OnWorkingFileMenu(const std::filesystem::path& path, POINT point) override;
    void OnOutlineItem(size_t item, bool focus) override;
    void OnSelectOutlineItem(size_t item) override;
    void OnMoveOutlineItem(size_t item, size_t target, bool after) override;
    void OnOutlineNote(const std::wstring& text) override;
    void OnOutlineComments(bool show) override;
    void OnChange(const std::filesystem::path& path) override;
    void OnChangesCommand(int id) override;
    bool CanRunChangesCommand(int id) const override;
    void OnChangesMenu(POINT point) override;
    bool OnChatKey(UINT key) override;
    void OnLeaveChat(bool forward) override;
    void OnChatSent(bool sent, const std::string& text) override;
    void OnOpenProjects(std::vector<std::filesystem::path> files, bool add) override;
    void OnExplorerSearch() override;
    void OnRunSearch(const SearchParameters& search) override;
    void OnSaveSearch() override; ///< Of the filter and of the explorer.
    bool OnFormEdit(const std::filesystem::path& file, const std::string& before, const std::string& after,
                    const std::vector<FormDesigner::FormFile>& others) override;
    std::vector<std::filesystem::path> ProjectFiles() const;
    std::vector<code::FileUses> OnFindUses(const std::filesystem::path& form, const std::string& className,
                                           const std::string& variable, const std::vector<std::string>& members) override;
    FormDesigner::FormRename OnRenameForm(const std::filesystem::path& form, const unit::Form& from,
                                          const unit::Form& to) override;
    void OnShowCode(const std::filesystem::path& file, size_t position) override;
    std::optional<std::filesystem::path> OnFindHeader(const std::filesystem::path& from,
                                                      const std::wstring& include) override;
    bool OnReadForm(const std::filesystem::path& file, std::string& bytes) override;
    void OnFormStatus() override;
    void OnFormMessage(const std::wstring& text) override { SetStatus(text); }
    void OnShowFormText() override;
    void OnFloatLayout(FloatingPanel& window) override;
    void OnFloatMoving(FloatingPanel& window) override;
    void OnFloatMoved(FloatingPanel&) override
    {
        chat_.OnParentMoved();
        SaveView();
    }
    void OnFloatClosed(FloatingPanel& window) override;
    void OnFloatDocked(FloatingPanel& window) override;
    void OnFloatFocus(FloatingPanel& window) override;
    void OnFloatSplitter(FloatingPanel& window, int left) override;

    bool CreateControls();
    void ApplyDpi();
    void ApplyTheme();
    void UpdateIcons();
    void SaveView();
    void ApplyTextOptions();
    void ApplyProjectOrder();
    void FillRecentMenu();
    void ShowRecentMenu();
    void ShowUpdateState();
    void ShowUpdates(bool about);
    void ShowHelp();
    void Layout();
    void OnCommand(int id);
    std::vector<std::filesystem::path> AskForProjects(const wchar_t* title);
    void ShowTreeMenu(POINT point);
    void StartDrop(const NMTREEVIEWW& drag);
    std::optional<ProjectTree::DropPlace> DropPlaceAt(POINT point) const;
    void DragFile(POINT point);
    void ScrollTree();
    void FinishDrop();
    void AppendCommands(HMENU menu, std::initializer_list<int> ids) const;
    void Load(LoadRequest request);
    void ShowPropertyMenu(POINT point);
    void CloseFile();
    void OnLoaded(WPARAM run);
    bool OnHandedOver(const COPYDATASTRUCT& data);
    bool HasOpen(const CommandLine& line) const;
    void GoToHandedOver();
    void CancelLoading();
    void ShowProgress();
    void HideProgress();
    void SetStatus(const std::wstring& text);
    void ShowUsualStatus();
    void SetStatusPart(int part, const std::wstring& text);
    void LayoutStatus();
    void ShowFileStatus();
    void OnStatusClick(const NMMOUSE& mouse);
    // Of the file, see MainWindowEncoding.cpp
    std::optional<POINT> EncodingCorner(int x) const;
    void ShowEncodingMenu(POINT corner);
    void ReopenWithEncoding(std::optional<UINT> codePage);
    void SaveWithEncoding(UINT codePage, bool byteOrderMark);
    void UpdateState();
    void ShowSelection(bool open = false);
    void ShowProjectSelection(bool open);
    void ShowExplorerSelection(bool open);

    // The open files
    void OpenDocument(Document document);
    bool ShowDocument();
    void ShowDocumentIn(Editor& editor, const Document& document);
    void KeepState(const Editor& editor);
    void ShowDocuments();
    void KeepDocument(size_t index);
    void ActivateDocument(size_t index, bool focus, bool use = true);
    void CloseDocument(size_t index);
    void CloseOtherDocuments(size_t index);
    void CloseAllDocuments();
    void NextDocument(bool forward);
    void EndCycle();
    void FocusFile() { FocusEditor(*editor_); }
    void ReadFilesAgain();
    bool SelectNode(const Document& document);
    std::wstring ProjectName(const std::filesystem::path& file, const std::filesystem::path& preferred) const;
    std::vector<std::filesystem::path> ChangedFiles() const;
    std::filesystem::path OpenGroup() const;
    void SaveWorkingFiles(bool closing);
    bool RestoreWorkingFiles();

    // In the main window and in windows of their own, see MainWindowEditors.cpp
    bool CreateEditor(Editor& editor, HWND parent);
    Editor* AddEditor(const Document& document);
    void UpdateEditors();
    void ShowOtherEditors();
    void ShowEditorWindows();
    void LayoutEditor(Editor& editor, RECT area);
    void ShowDesignerIn(Editor& editor);
    Editor& EditorOf(const Document& document);
    Editor* EditorWith(HWND control) const;
    Editor* EditorIn(const FloatingPanel& window) const;
    void FocusEditor(Editor& editor);
    size_t DockedDocument() const;
    size_t TabDocument(size_t tab) const { return tab < tabDocuments_.size() ? tabDocuments_[tab] : Documents::kNone; }
    void FloatDocument(size_t index);
    void DockDocument(size_t index);
    bool FloatWanted(const std::filesystem::path& file) const;
    void RememberFloat(const Editor& editor, bool floating);
    void LockFiles(bool lock);
    bool Typed() const;

    // The pages beside the file
    void ShowPage(Page page, bool reveal = true);
    void MovePage(Page page, bool right);
    void UpdatePages();
    void FollowPage(bool filesystem, bool select = false);
    HWND PageHandle(Page page) const;
    bool PageFocused(Page page) const;
    void OnPageTabs(bool right, int code);
    void FocusPage(Page page);
    void UpdateOutline();
    void UpdateOutlineCaret();
    bool OutlineCurrent();
    bool SourceVisible() const { return view_.pages.Visible(view_.filesystem ? Page::Filesystem : Page::Projects); }
    bool SearchesMeant() const;

    // All panels around the file, see MainWindowPanels.cpp
    static const wchar_t* PanelCaption(Panel panel);
    bool Floating(Panel panel) const;
    bool PanelVisible(Panel panel) const;
    Zone ZoneOf(Panel panel) const;
    bool ZoneVisible(Zone zone) const;
    Panel PanelOnTop(Zone zone) const;
    std::vector<Panel> BottomPanels() const;
    std::vector<HWND> PanelWindows(Panel panel) const;
    bool& BottomFloats(Panel panel);
    void SetPanelFont(Panel panel, HFONT font, UINT dpi);
    void MovePanel(Panel panel, RECT area);
    void FocusPanel(Panel panel);
    void ShowSide(bool right, bool show);
    void ShowBottomSide(bool show);
    void ToggleZone(Zone zone);
    void ToggleMaximized(Zone zone);
    void RestorePanels();
    void Uncover(Panel panel);
    void EnableCovered();
    void FloatPanel(Panel panel);
    void DockPanel(Panel panel);
    void UncoverFiles();
    std::wstring MaximizedTitle() const;
    void UpdateFloats();
    void ShowFloats();
    std::vector<FloatingPanel*> Windows();
    bool IsFloat(HWND window);
    bool IsPanel(const FloatingPanel& window) const
    {
        return std::ranges::any_of(floats_, [&window](const FloatingPanel& other) { return &other == &window; });
    }
    Panel PanelIn(const FloatingPanel& window) const { return static_cast<Panel>(&window - floats_.data()); }
    void ShowTabMenu(Panel panel, POINT point);
    std::optional<SearchParameters> CurrentSearch() const;
    void KeepSearch();
    void FilterProjects(ContentHits contents);
    void SearchContents();
    void OnContentsSearched(WPARAM run);
    void ShowFilterStatus();
    void ShowProperties();
    void ToggleProperties();
    void ShowMiniMap(bool show);
    void UpdateFindCommands();

    // Changing the projects and the group
    bool Edit(const std::filesystem::path& file, std::optional<size_t> hash,
              const std::function<std::string(const std::string&)>& change,
              const std::function<std::vector<EditedFiles::Edit>()>& others = {});
    void ShowEdited(const std::filesystem::path& file, std::deque<Project> loaded = {});
    void ShowActiveProject();
    bool IsActiveProjectFile(const std::filesystem::path& file) const;
    void FinishEditing();
    void OnFileCommand(int code, Editor& editor);
    void CommitText();
    void UpdateTree();
    struct PropertyFile {
        std::filesystem::path path;
        size_t hash; ///< See TextHash().
    };
    std::optional<PropertyFile> SelectedPropertyFile() const;
    std::optional<size_t> LoadedHash(const std::filesystem::path& file) const;
    bool AffectsTree(const std::filesystem::path& file) const;
    void ShowFile(Editor& editor, const std::filesystem::path& path, bool editable);
    void RevealInFile(const TextPosition& position);
    std::optional<Place> CurrentPlace() const;
    void RecordPlace();
    void GoHistory(bool back);
    void ShowHistoryList();
    void SearchUnits();
    void UpdateHistoryCommands();
    static bool FormShown(const Editor& editor);
    bool FormShown() const { return FormShown(*editor_); }
    static bool Designing(const Editor& editor) { return editor.design && FormShown(editor); }
    bool Designing() const { return Designing(*editor_); }
    void ShowDesigner();
    void SwitchDesigner(bool designer);
    void UpdateTitle();
    void UndoRedo(bool undo);
    bool Save();
    /// What was removed from a unit.
    struct Emptied {
        std::vector<std::filesystem::path> files;
        std::vector<std::string> methods;
    };
    std::vector<Emptied> RemoveEmptyHandlers();
    bool ConfirmDiscard();
    void MarkModified();
    void UpdateSummary();
    void UpdateEditCommands();
    void AddFiles();
    bool CanAddReference() const;
    void AddReference();
    bool CanLinkWithPackages() const;
    void LinkWithPackages();
    void AddNewProject();
    void AddNew(std::optional<unit::Kind> kind);
    void AddFolder();
    void RenameFolder();
    void MoveToFolder(const std::wstring& id);
    void FillMoveMenu(HMENU menu);
    bool CanMoveSelected() const;
    void FillActiveMenus();

    // Configurations, platforms and option sets, see MainWindowLevels.cpp
    std::wstring ChosenConfiguration() const;
    void AddConfiguration();
    void AddOptionSet();
    void ApplyOptionSet();
    bool CanAddPlatform() const;
    void AddPlatform();
    bool CanDeletePlatform() const;
    void DeletePlatform();

    std::vector<const Project*> ProjectsToActivate() const;
    size_t ProjectsWithoutSelectedLevel() const;
    void ActivateSelectedLevel();
    void Activate(const std::vector<const Project*>& projects, const std::wstring* configuration,
                  const std::wstring* platform);
    void FillToolsMenu(HMENU menu);
    void UpdateTools(bool again);
    void UpdateToolIcons();
    void ConfigureTools();
    void ConfigureOutputColors();
    std::wstring DescribeSetting(UINT command) const;
    void BackUpSettings();
    void CompareSettings();
    void ChooseBackupFolder();
    void RunTool(const Tool& tool);
    void RunProject();
    void UpdateRunCommands();
    void EndPrograms();
    void CheckPrograms();
    void UpdateEndCommand();

    // The debugger, see MainWindowDebug.cpp
    const Project* DebugProject() const;
    std::wstring ChangedSource(const Project& project, const std::filesystem::path& program) const;
    void StartDebugging(bool ask);
    void OnDebugNews();
    void OnDebugPaused(debug::Paused paused);
    void OnDebugEnded(const debug::Ended& ended);
    bool ConfirmEndDebugging();
    std::filesystem::path DebugSource(const std::wstring& file) const;
    void GoToDebugFrame();
    void KeepBreakpoints(const Editor& editor);
    void ShowDebugMarks(Editor& editor);
    void ShowAllDebugMarks();
    void ToggleBreakpoint(Editor& editor);
    void RemoveBreakpoints();
    void RemoveBreakpoint(const debug::Breakpoint& breakpoint);
    void ListBreakpoints();
    std::function<void()> FollowSelectedBreakpoint(const Editor& editor);
    std::vector<debug::Visualizer> ReadVisualizers(const Project& project);
    void OnDebugCommand(int id);
    void OnDebugView(int code);
    void UpdateDebugCommands();
    void ShowDebug(bool show);
    void ShowParallelStacks(bool show);
    void ReadParallelStacks();
    void OnParallelStacks(int code);
    void OpenBreakpoints(bool again);
    void SetBreakpoints(const std::filesystem::path& file, const std::vector<size_t>& lines);

    // The toolbars and their buttons, see MainWindowToolbar.cpp
    bool CreateToolbars(int id);
    HWND ToolbarWith(int id) const;
    void EnableButton(int id, bool enable) const;
    void CheckButton(int id, bool check) const;
    RECT ButtonRect(int id) const;
    void ShowButton(size_t bar, size_t index, bool show);
    void MeasureButtons();
    void SetToolbarIcons(HIMAGELIST icons);
    void FillToolButtons();
    std::vector<bool> WantedButtons(size_t bar) const;
    void FitButtons(size_t bar, int width);
    void PlaceToolbars();
    void UpdateToolbars();
    void LoadToolbars();
    void ShowToolbarState();
    void FollowScreen();
    void MoveToolbar(const BarDrop& drop);
    void ChangeToolbars(int id);
    std::wstring ButtonTip(int id) const;
    void ShowButtonMenu();

    // From name to name in the C++ files, see MainWindowSymbols.cpp
    void UpdateSymbolProjects();
    void UpdateSymbolSources();
    symbols::MissingHeaders MissingHeadersAt(const FileView& view, size_t position) const;
    void GoToSymbol(bool exact = false);
    std::optional<std::pair<size_t, size_t>> OperatorAt(size_t position) const;
    void FindSymbol();
    symbols::Unsaved UnsavedSymbols(const std::filesystem::path& except = {}) const;
    FileView::Knowledge KnowledgeFor(const Editor& editor);
    void FindReferences();
    ReferenceSearch::Job ReferenceJob(symbols::Subject subject, symbols::Unsaved unsaved) const;
    void SearchReferences(symbols::Subject subject, symbols::Unsaved unsaved, bool again = false);
    void SearchReferencesAgain();
    void OnReferencesFound(WPARAM run);
    void CompleteReferences();
    void GoToReference();
    void GoToOtherFile();
    void GoToForm();
    void GoToTarget(const symbols::Target& target);
    std::optional<symbols::Target> ChooseTarget(const std::vector<symbols::Target>& targets);
    std::wstring NoTargetText(const symbols::Found& found) const;
    void GoFrom(const std::filesystem::path& file, std::optional<TextPosition> position, bool keep, bool focus = true);

    void SendToChat(int id); ///< See MainWindowChat.cpp.

    // What Claude does, see MainWindowClaude.cpp
    void ShowClaudeModel();
    bool CanChangeCode() const;
    void ChangeCode(int command);
    std::optional<std::string> ReadCode(const std::filesystem::path& file);
    std::optional<std::vector<refactoring::FileChange>> AskForChanges(int command, const std::string& text);
    bool HasClaudeKey();
    void ApplyChanges(const std::vector<refactoring::FileChange>& changes);

    // Version control, see MainWindowSubversion.cpp
    /// What a command is for.
    struct SvnTarget {
        std::wstring name; ///< For the menu.
        std::vector<std::pair<std::filesystem::path, vc::State>> files; ///< Or a whole working copy or folder.
        std::filesystem::path folder; ///< Has them all, for the log and an update; of a single file that one.
        bool single = false;          ///< It is one file, or those of one unit.
    };
    void RefreshChanges(bool another = false);
    void OnStatusRead(WPARAM run);
    void ShowOriginals(bool again);
    void OnOriginalsRead(WPARAM run);
    void GoToChange(bool forward);
    std::filesystem::path MainFile() const;
    void ChooseWorkingFolder(const std::filesystem::path& chosen = {});
    void RevertProperties(const std::filesystem::path& path);
    void DeleteFiles(const std::vector<std::filesystem::path>& paths);
    std::filesystem::path MainWorkingCopy() const;
    SvnTarget FileTarget(const std::filesystem::path& path) const;
    SvnTarget SelectedTarget() const;
    SvnTarget ChangesTarget() const;
    std::vector<std::filesystem::path> SvnPaths(int id, const SvnTarget& target) const;
    void RunSvn(int id, const SvnTarget& target);
    HMENU SvnMenu(const SvnTarget& target) const;
    void AppendSvnMenu(HMENU menu, const SvnTarget& target) const;
    void UpdateSvnCommands();
    void OnTortoiseClosed();
    std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> FileTimes() const;

    // The lists in the toolbar, see MainWindowStart.cpp
    const Project* ActiveProject() const;
    const Project* StartProject() const;
    void UpdateLists();
    std::wstring ListTip(int id) const;
    void ShowList(int id);
    bool ActivateProject(const std::filesystem::path& path);
    struct ReadAgain {
        size_t count = 0;
        std::wstring error; ///< Of the first project that could not be read.
    };
    ReadAgain ReadProjectsAgain(const std::vector<std::filesystem::path>& files);
    void ReloadVariables();
    void ChangeStart(const std::filesystem::path& path, const StartValues& values);
    void EditStartParameters(const std::filesystem::path& path);

    const Project* ToolProject() const;
    std::vector<Property> EvaluatedProperties(const Project& project) const;
    tools::Values ToolValues() const;
    std::filesystem::path MainSource(const Project& project) const;
    std::vector<EditedFiles::Edit> EditMainSource(const std::filesystem::path& file,
                                                  const std::function<std::string(const std::string&)>& change) const;
    bool ReadSource(const std::filesystem::path& file, std::string& bytes) const;
    bool CanCloneSelected() const;
    void CloneUnit();
    size_t AddToGroup(ProjectGroup more);
    bool CanRemoveSelected() const;
    void RemoveSelected();
    bool CanGenerate(bool solution) const;
    void GenerateVisualStudio(bool solution);
    void StartGenerating(vs::Request request);
    void OnGenerated(WPARAM run);
    bool ShowGenerated(const vs::Report& report, bool building);
    vs::Request GenerateRequest(const std::filesystem::path& only) const;

    // Building with Visual Studio
    enum class BuildAction { Build, Rebuild, Clean };
    /// What waits for the generator.
    struct Build {
        BuildAction action = BuildAction::Build;
        std::filesystem::path file; ///< The .slnx or the .vcxproj.
        std::filesystem::path temporary; ///< The solution for devenv.com, see vs::WriteBuildSolution().
        std::wstring configuration;
        std::wstring platform;      ///< Of C++Builder.
        std::wstring note;          ///< For the output; empty if there is none.
    };
    const Project* BuildProject(bool group) const;
    void StartBuild(BuildAction action, bool group);
    void RunBuild(const Build& build, const vs::Report& report);
    void OnBuildNews();
    void StopBuild();
    void RemoveBuildSolution();
    void ShowOutput(bool show);
    void ShowMonitor(bool show);
    void ShowReferences(bool show);
    void ShowBottom();
    /// Below the file there are the output, the list of references, the debugger and its picture of all calls, as many as are open, with tabs.
    bool BottomVisible() const { return !BottomPanels().empty(); }
    bool OnTop(Panel panel) const { return BottomVisible() && PanelOnTop(Zone::Bottom) == panel; }
    bool OutputOnTop() const { return OnTop(Panel::Output); }
    /// There or in a window of its own.
    bool OutputVisible() const { return view_.output && (view_.outputFloats || OutputOnTop()); }
    bool ReferencesVisible() const { return references_ && (view_.referencesFloat || OnTop(Panel::References)); }
    bool DebugVisible() const { return debug_ && (view_.debugFloats || OnTop(Panel::Debug)); }
    bool StacksVisible() const { return stacks_ && (view_.stacksFloat || OnTop(Panel::Stacks)); }
    bool MonitorVisible() const { return OutputVisible() && view_.monitor; }
    void LeaveBottom();
    void GoToMessage();
    bool CanActivateSelected() const;
    void ActivateSelected();
    std::optional<size_t> SelectedBuildPlace() const;
    void MoveInBuildOrder(bool sooner);
    void ChangeBuildOrder();
    std::filesystem::path SelectedPath() const;
    void ShowSelectedInExplorer();
    void CopySelectedPath(int id);
    void AddProperty();
    void ChangeOptions();
    std::string WithBuildEvents(const std::filesystem::path& file, const std::string& before, std::string after) const;
    void RemoveProperty();

    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }
    RECT TreeSplitterRect() const;
    RECT RightSplitterRect() const;
    RECT OutputSplitterRect() const;
    RECT BottomArea() const;
    RECT MonitorSplitterIn(const RECT& area) const;
    RECT MonitorSplitterRect() const;
    void SetMonitorShare(int left, int width);
    LONG CoveredShift() const;
    void StartDragging(POINT point);
    void Drag(POINT point);

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    ToolbarArea toolbars_;
    Settings::Toolbars toolbarView_;  ///< Has every toolbar in one of its rows.
    std::wstring toolbarScreen_;      ///< For which these settings are.
    std::vector<std::vector<int>> buttonWidths_; ///< Of all buttons of each toolbar in pixels, also of the hidden ones.
    int buttonHeight_ = 0;            ///< Of all toolbars, in pixels.
    LONG top_ = 0;                    ///< The height of the toolbars that the panels were placed for.
    std::array<std::wstring, 4> listTexts_; ///< What the lists in the toolbar show.
    FilterBar filter_;      ///< Above the project tree.
    ProjectTree tree_;
    WorkingFilesView working_;
    ChangesView changes_;
    ChatView chat_;
    OutlineView outlineView_;
    std::string outlineText_; ///< What its outline was read from.
    std::wstring outlineFile_;
    ExplorerView explorer_;
    SearchesView searches_;
    TabStrip tabs_;         ///< Below the pages on the left.
    TabStrip rightTabs_;    ///< Below those on the right.
    std::array<bool, kPages> shownPages_{};
    LONG edge_ = 0; ///< Where the pages on the right began at the last layout.
    bool leftShown_ = true;          ///< Likewise whether there were pages on the left.
    std::optional<Zone> covering_;   ///< Likewise what was maximized.
    std::optional<Zone> maximized_;  ///< Its panels cover the file and the other ones.
    PanelTitle title_;               ///< Above them.
    std::array<FloatingPanel, kPanels> floats_; ///< The windows of the panels that have one of their own.
    std::array<bool, kPanels> floatsShown_{};
    std::array<HFONT, kPanels> panelFonts_{};
    bool started_ = false;           ///< The window was shown, so that those of the panels can be as well.
    HWND lastFocus_ = nullptr;       ///< In this window, when another one became active.
    /// What was below the file when that was hidden.
    struct HiddenBottom {
        bool output = false;
        bool references = false;
        bool debug = false;
        bool stacks = false;
        Panel top = Panel::Output;
    };
    HiddenBottom hiddenBottom_;
    Page focusPage_ = Page::Projects; ///< Gets the focus from the window.
    Documents documents_;
    std::vector<std::wstring> savedDocuments_; ///< What SaveWorkingFiles() has saved, without the places in the files.
    DocumentTabs documentTabs_; ///< Above the file.
    std::vector<std::filesystem::path> cycle_; ///< The order of Ctrl+Tab, until Ctrl is released.
    size_t cyclePlace_ = 0;
    std::vector<size_t> tabDocuments_; ///< The document of each of these tabs.
    Editor mainEditor_; ///< In the middle.
    std::vector<std::unique_ptr<Editor>> fileWindows_; ///< The files with a window of their own.
    std::vector<std::unique_ptr<Editor>> closedWindows_; ///< Hidden, until no message can be on the way to them.
    std::vector<Editor*> editors_{&mainEditor_}; ///< All of them but the closed ones.
    Editor* editor_ = &mainEditor_; ///< The one with the active document, which the commands are for.
    std::vector<Settings::FloatingFile> floatingFiles_;
    HWND followedFocus_ = nullptr; ///< See FollowFocus().
    bool filesLocked_ = false;     ///< While something is loading.
    PropertyPanel properties_;
    BuildOutput output_; ///< Below the file.
    BuildMonitor monitor_; ///< On the left of the output.
    ReferencesView referencesView_; ///< In the place of these two.
    DebugView debugView_;    ///< Likewise.
    ParallelStacks stacksView_; ///< Likewise.
    TabStrip bottomTabs_;    ///< Below them.
    bool references_ = false; ///< The list of references is open.
    bool debug_ = false;      ///< The pane of the debugger is open.
    bool stacks_ = false;     ///< Likewise the picture of the calls of all threads.
    Panel bottomTop_ = Panel::Output; ///< The last one of these that was chosen.
    HWND status_ = nullptr;
    HWND progress_ = nullptr; ///< In the status bar, visible while loading or generating.
    HIMAGELIST icons_ = nullptr;
    HIMAGELIST stateDots_ = nullptr;  ///< For the project tree, see CreateStateIcons().
    HIMAGELIST stateSigns_ = nullptr; ///< For the pending changes.
    std::vector<HBITMAP> menuBitmaps_;
    bool iconsHidden_ = false; ///< The components that are not visual, in the designer; not kept.
    HFONT font_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    Settings::View view_; ///< The widths are at 96 DPI, so they survive a change of monitor.
    enum class Splitter { None, Tree, Right, Output, Monitor };
    Splitter dragging_ = Splitter::None;
    int dragOffset_ = 0;  ///< Cursor to splitter edge while dragging, in pixels.
    bool dropping_ = false;         ///< The selected file is dragged to a virtual folder.
    HTREEITEM dropHover_ = nullptr; ///< The node under the mouse meanwhile, and since when.
    ULONGLONG dropHoverStart_ = 0;

    EditedFiles edited_;
    std::filesystem::path stale_; ///< Its text has changed, but the tree does not show that yet.
    NavigationHistory history_{Settings::File().parent_path()};
    bool looseNamed_ = false;     ///< The status bar names the file in loose_.
    std::filesystem::path loose_; ///< The file that is shown, if the page it should be selected on does not have it.
    std::wstring followedNode_;   ///< The file of the node that was selected last; only another one gets opened.
    std::wstring followedItem_;   ///< Likewise in the explorer, with the place in the file.
    bool selecting_ = false;      ///< The selection in the tree follows the file, not the other way round.
    std::wstring marked_;         ///< The file in the editor that is known to be changed.
    LoadRequest open_;           ///< What is open, for reading it again; no files if there is nothing.
    std::wstring summary_;       ///< The status text while nothing is loading.
    int selectionWidth_ = 0;     ///< Of the part of the status bar with the selection, in pixels.
    bool zoomReset_ = false;     ///< By a double click, whose second click must not open the menu.
    Loader loader_;
    vs::Generator generator_;
    vs::Request generated_; ///< What the generator does or did last.
    std::wstring generatedDetails_; ///< What was said about its result, so that it is said only once.
    std::optional<Build> build_;    ///< Is to start when the generator is done.
    std::wstring building_;         ///< The name of what is being built; empty if nothing is.
    std::filesystem::path buildSolution_; ///< The temporary one, until the build has ended.
    BuildAction buildAction_ = BuildAction::Build;
    std::wstring buildTarget_;      ///< Such as "Debug|x64".
    bool buildStopped_ = false;     ///< By the user.
    ULONGLONG buildStart_ = 0;
    OutputText buildText_;
    ScriptRun buildRun_;
    std::optional<CommandLine> handedOver_; ///< Where another process wants to go, until that is possible.
    symbols::Index symbols_;      ///< Of the C++ files, read in the background.
    symbols::Sources symbolSources_; ///< Only the projects.
    /// The changed files that UnsavedSymbols() has read, by their path, with the hash of their bytes.
    mutable std::unordered_map<std::wstring, std::pair<size_t, std::shared_ptr<const symbols::FileSymbols>>> parsed_;
    symbols::HeaderCatalog headers_; ///< Also those that no file includes yet.
    std::unordered_set<std::wstring> symbolFiles_; ///< Their files, see symbols::KeyOf().
    ReferenceSearch referenceSearch_;
    bool referencesComplete_ = true; ///< The index had read all files when the search began.
    ContentSearch contentSearch_; ///< For the filter of the project tree.
    vc::Snapshot states_;         ///< Of the files, in version control.
    svn::StatusReader statusReader_;
    bool statusAgain_ = false;    ///< Something may have changed since it began.
    std::filesystem::path workingFolder_; ///< In which the state matters; empty for all working copies.
    svn::OriginalReader originalReader_;
    svn::OriginalReader::Originals originals_; ///< For the files that are shown.
    std::set<std::wstring> originalsRead_;     ///< Those that are up to date.
    int tortoises_ = 0;           ///< The dialogs of TortoiseSVN that are open.
    bool tortoiseClosed_ = false; ///< One was closed while a dialog of this window was open.
    std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> fileTimes_; ///< Before the first one.
    std::wstring synchronized_;   ///< The file that the explorer has selected last because it was shown.
    std::optional<SearchParameters> keptSearch_; ///< Is saved automatically after a while.
    SettingsPage settingsPage_;
    std::wstring backupNote_; ///< When and to where the settings were backed up; empty if they were not since the start.
    HMENU moveMenu_ = nullptr; ///< Project > Move to Folder.
    std::vector<std::wstring> moveTargets_; ///< The IDs of the folders in it, read when it opens.
    HMENU toolsMenu_ = nullptr;
    HMENU configurationMenu_ = nullptr; ///< Project > Active Configuration.
    HMENU platformMenu_ = nullptr;      ///< Project > Active Platform.
    HMENU toolbarMenu_ = nullptr;       ///< View > Toolbars, also the context menu of the toolbars.
    std::vector<std::wstring> configurations_; ///< Their entries.
    std::vector<std::wstring> platforms_;
    std::wstring endText_;       ///< Of the command that ends them.
    StartedPrograms programs_;   ///< With Run; they go on when this window closes.
    DebugFile debugFile_{Settings::File().parent_path()};
    std::wstring debugName_;     ///< Of the program that is or was debugged last.
    std::vector<debug::Breakpoint> bound_; ///< Those where it stops.
    std::optional<debug::Paused> paused_;  ///< Where it is stopped; nothing while it runs.
    bool debugGo_ = false;       ///< The file with that place is still to be shown.
    bool stacksRead_ = false;    ///< The calls of all threads were asked for since it has stopped there.
    bool debugFocus_ = false;    ///< Likewise with the focus.
    bool debugAfterBuild_ = false; ///< The user has chosen to build first.
    debug::Debugger debugger_;
    std::vector<Tool> tools_;    ///< The entries of the menu and the buttons of the toolbar.
    std::vector<std::vector<std::wstring>> toolIconPlaces_; ///< Of each of them.
    std::wstring toolsOf_;       ///< The project that they are for, with its configuration and platform.
    HIMAGELIST toolIcons_ = nullptr;
    std::vector<HBITMAP> toolBitmaps_; ///< The same icons for the menu.
    HMENU recentMenu_ = nullptr; ///< File > Recent Files, also below the button Open.
    std::vector<std::filesystem::path> recent_; ///< Its entries, read when it opens.
    bool restart_ = false;
};
