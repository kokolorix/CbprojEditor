// The debugger for programs of the platform Win64x: breakpoints, steps, and what there is to see while a program is stopped.

#include "MainWindow.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <system_error>
#include <utility>

#include "TextFile.h"
#include "Xml.h"
#include "resource.h"

namespace {

constexpr wchar_t kTitle[] = L"CbprojEditor";

bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return EqualNoCase(a.native(), b.native());
}

/// Whether the program in front is this one.
bool InFront()
{
    DWORD process = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &process);
    return process == GetCurrentProcessId();
}

std::wstring PlaceText(const debug::Frame& frame)
{
    return frame.line == 0 ? frame.function
                           : std::format(L"{} ({})", std::filesystem::path(frame.file).filename().wstring(), frame.line);
}

} // namespace

// --- Start and end ---

/// The program that Run would start, if its platform is one that the debugger can handle.
const Project* MainWindow::DebugProject() const
{
    const Project* project = StartProject();
    return project && !project->program.empty() && EqualNoCase(project->activePlatform, L"Win64x") ? project : nullptr;
}

/// What the program was built from and has changed since; empty if there is nothing.
std::wstring MainWindow::ChangedSource(const Project& project, const std::filesystem::path& program) const
{
    std::error_code error;
    const auto built = std::filesystem::last_write_time(program, error);
    if (error) {
        return {};
    }
    const std::vector<std::filesystem::path> unsaved = edited_.Modified();
    const auto changed = [&](const SourceFile& file) {
        const std::filesystem::path path(file.path);
        const auto written = std::filesystem::last_write_time(path, error);
        return (!error && written > built) ||
               std::ranges::any_of(unsaved, [&path](const std::filesystem::path& other) { return SamePath(other, path); });
    };
    for (const SourceFile& file : project.files) {
        if (changed(file)) {
            return std::filesystem::path(file.path).filename().wstring();
        }
        if (const auto member = std::ranges::find_if(file.members, changed); member != file.members.end()) {
            return std::filesystem::path(member->path).filename().wstring();
        }
    }
    return {};
}

/// @param ask  Whether the user is asked to build first if the sources have changed.
void MainWindow::StartDebugging(bool ask)
{
    CommitText();
    const Project* project = DebugProject();
    if (!project || debugger_.Active()) {
        return;
    }
    std::wstring name = project->program.filename().wstring();
    tools::Call call;
    try {
        call = tools::PrepareRun(*project, EvaluatedProperties(*project));
    } catch (const std::wstring& reason) {
        MessageBoxW(hwnd_, (L"Cannot debug \"" + name + L"\"\n\n" + reason).c_str(), kTitle, MB_OK | MB_ICONERROR);
        return;
    }
    const std::filesystem::path program(call.program);
    const bool own = EqualNoCase(program.stem().native(), std::filesystem::path(project->name).stem().native()); // no host application
    name = program.filename().wstring();
    if (const std::wstring changed = own && ask ? ChangedSource(*project, program) : std::wstring(); !changed.empty()) {
        const std::wstring text = changed + L" was changed after " + name +
                                  L" was built, so the debugger may show the wrong lines.\n\nBuild it first?";
        const int answer = MessageBoxW(hwnd_, text.c_str(), kTitle, MB_YESNOCANCEL | MB_ICONQUESTION);
        if (answer == IDYES) {
            StartBuild(BuildAction::Build, false);
            debugAfterBuild_ = build_.has_value();
        }
        if (answer != IDNO) {
            return;
        }
    }
    debugName_ = name;
    bound_.clear();
    paused_.reset();
    view_.output = true; // with what the program writes for a debugger, as a tab beside
    output_.Append(L"\nDebugging " + call.program + (call.parameters.empty() ? L"" : L" " + call.parameters) + L"\n");
    std::error_code error;
    if (own && !std::filesystem::exists(std::filesystem::path(program).replace_extension(L".pdb"), error)) {
        output_.Append(L"Note: There is no .pdb file beside " + name +
                       L", so the program will not stop at breakpoints. Build it with debug information, as Debug does.\n");
    }
    debugger_.SetWatches(debugFile_.Watches());
    debugger_.SetVisualizers(ReadVisualizers(*project));
    debugger_.Start(hwnd_, kDebugMessage, call, debugFile_.Breakpoints(), view_.stopAtExceptions);
    debugView_.ShowRunning();
    stacksView_.Clear();
    stacks_ = stacks_ || view_.parallelStacks; // as a tab beside
    ShowDebug(true);
    ShowAllDebugMarks();
    UpdateDebugCommands();
    UpdateToolbars();
    SetStatus(L"Debugging " + name);
}

/// Of the .natvis files beside the project, and of those in the folder "Visualizers" of the settings.
std::vector<debug::Visualizer> MainWindow::ReadVisualizers(const Project& project)
{
    std::vector<debug::Visualizer> visualizers;
    for (const std::filesystem::path& folder : {project.path.parent_path(),
                                                Settings::File().parent_path() / L"Visualizers"}) {
        std::error_code error;
        std::vector<std::filesystem::path> files;
        for (const auto& entry : std::filesystem::directory_iterator(folder, error)) {
            if (EqualNoCase(entry.path().extension().native(), L".natvis")) {
                files.push_back(entry.path());
            }
        }
        std::ranges::sort(files);
        for (const std::filesystem::path& file : files) {
            std::string bytes;
            std::wstring problem = ReadFileBytes(file, bytes);
            if (problem.empty()) {
                try {
                    std::ranges::move(debug::ParseVisualizers(bytes), std::back_inserter(visualizers));
                } catch (const xml::Error& failure) {
                    problem = failure.Message();
                }
            }
            if (!problem.empty()) {
                output_.Append(L"Note: " + file.native() + L" is not used: " + problem + L"\n");
            }
        }
    }
    return visualizers;
}

void MainWindow::OnDebugNews()
{
    for (debug::Event& event : debugger_.Take()) {
        if (auto* paused = std::get_if<debug::Paused>(&event)) {
            OnDebugPaused(std::move(*paused));
        } else if (std::holds_alternative<debug::Running>(event)) {
            paused_.reset();
            debugView_.ShowRunning();
            stacksView_.SetRunning(true);
            ShowAllDebugMarks();
            SetStatus(debugName_ + L" is running");
        } else if (const auto* children = std::get_if<debug::Children>(&event)) {
            debugView_.ShowChildren(*children);
        } else if (auto* stacks = std::get_if<debug::Stacks>(&event)) {
            if (paused_) {
                stacksView_.Show(paused_->threads, std::move(stacks->frames));
            }
        } else if (const auto* output = std::get_if<debug::Output>(&event)) {
            output_.Append(output->text);
        } else if (auto* bound = std::get_if<debug::Bound>(&event)) {
            bound_ = std::move(bound->breakpoints);
            ShowAllDebugMarks();
        } else if (const auto* ended = std::get_if<debug::Ended>(&event)) {
            OnDebugEnded(*ended);
        }
    }
    if (debugGo_ && paused_ && IsWindowEnabled(hwnd_)) {
        GoToDebugFrame();
    }
    UpdateDebugCommands();
}

void MainWindow::OnDebugPaused(debug::Paused paused)
{
    paused_  = std::move(paused);
    debugGo_ = true;
    debugView_.ShowPaused(*paused_);
    if (paused_->moved) {
        stacksView_.Clear(); // the stacks of this stop come after it
        stacksRead_ = false;
    }
    stacksView_.SetRunning(false);
    stacksView_.SetCurrent(paused_->thread, paused_->frame);
    ReadParallelStacks();
    ShowAllDebugMarks();
    if (!paused_->moved) {
        return;
    }
    const std::wstring place = paused_->frame < paused_->frames.size() ? PlaceText(paused_->frames[paused_->frame]) : std::wstring();
    if (!paused_->reason.empty()) {
        SetStatus(paused_->reason + (place.empty() ? L"" : L" in " + place));
    } else {
        SetStatus(L"Stopped in " + place);
    }
    if (paused_->exception) {
        output_.Append(paused_->reason + (place.empty() ? L"" : L" in " + place) + L"\n");
    }
    if (!InFront()) { // Windows allows that to a debugger
        if (IsIconic(hwnd_)) {
            ShowWindow(hwnd_, SW_RESTORE);
        }
        SetForegroundWindow(hwnd_);
    }
}

void MainWindow::OnDebugEnded(const debug::Ended& ended)
{
    std::wstring text = debugName_ + (ended.stopped ? std::wstring(L" was ended")
                                                    : std::format(L" has ended with the exit code {} (0x{:X})",
                                                                  static_cast<int>(ended.exitCode), ended.exitCode));
    if (!ended.error.empty()) {
        text = L"Cannot debug " + debugName_ + L": " + ended.error;
    }
    paused_.reset();
    bound_.clear();
    debugGo_ = false;
    output_.Append(text + L"\n");
    SetStatus(text);
    debugView_.ShowEnded(text, !ended.error.empty());
    stacksView_.Clear();
    ShowAllDebugMarks();
    UpdateToolbars();
}

/// Before the window closes. Returns false if the user wants to go on.
bool MainWindow::ConfirmEndDebugging()
{
    if (!debugger_.Active()) {
        return true;
    }
    return MessageBoxW(hwnd_, (debugName_ + L" is being debugged. End it?").c_str(), kTitle, MB_YESNO | MB_ICONQUESTION) == IDYES;
}

// --- The source ---

/// The compiler can have seen the file elsewhere; then the one of this name in the projects counts.
std::filesystem::path MainWindow::DebugSource(const std::wstring& file) const
{
    std::error_code error;
    std::filesystem::path path = std::filesystem::path(file).lexically_normal();
    if (file.empty() || (path.is_absolute() && std::filesystem::is_regular_file(path, error))) {
        return path;
    }
    const auto same = [&path](const SourceFile& other) {
        return EqualNoCase(std::filesystem::path(other.path).filename().native(), path.filename().native());
    };
    for (const Project& project : tree_.Content().projects) {
        for (const SourceFile& source : project.files) {
            if (same(source)) {
                return source.path;
            }
            if (const auto member = std::ranges::find_if(source.members, same); member != source.members.end()) {
                return member->path;
            }
        }
    }
    return {};
}

/// To the call that is selected, if there is a source for it.
void MainWindow::GoToDebugFrame()
{
    debugGo_ = false;
    const bool focus = std::exchange(debugFocus_, false) || (paused_->moved && !debugView_.HasFocus() && !stacksView_.HasFocus());
    if (paused_->frame >= paused_->frames.size()) {
        return;
    }
    const debug::Frame& frame = paused_->frames[paused_->frame];
    const size_t line = frame.line;
    if (const std::filesystem::path source = DebugSource(frame.file); line > 0 && !source.empty()) {
        GoFrom(source, TextPosition{line - 1, 0, 0}, false, focus);
    }
}

/// Those of the projects that are open now.
///
/// @param again  Also if these are the same ones, as another program can have changed the files.
void MainWindow::OpenBreakpoints(bool again)
{
    std::vector<std::filesystem::path> paths;
    std::ranges::transform(tree_.Content().projects, std::back_inserter(paths), &Project::path);
    if (!again && debugFile_.IsOpen(paths)) {
        return;
    }
    std::ranges::for_each(editors_, [this](const Editor* editor) { KeepBreakpoints(*editor); });
    std::vector<DebugFile::Owner> owners;
    for (const Project& project : tree_.Content().projects) {
        DebugFile::Owner& owner = owners.emplace_back();
        owner.project = project.path;
        for (const SourceFile& file : project.files) {
            owner.files.emplace_back(file.path);
            std::ranges::transform(file.members, std::back_inserter(owner.files), &SourceFile::path);
        }
    }
    debugFile_.Open(owners);
    std::ranges::for_each(editors_, [this](Editor* editor) { ShowDebugMarks(*editor); });
    debugger_.SetBreakpoints(debugFile_.Breakpoints());
    UpdateDebugCommands();
}

/// They are kept with the projects that have the file, otherwise with the one that Run would start.
void MainWindow::SetBreakpoints(const std::filesystem::path& file, const std::vector<size_t>& lines)
{
    if (lines == debugFile_.Lines(file)) {
        return;
    }
    const auto same = [&file](const SourceFile& other) { return EqualNoCase(other.path, file.native()); };
    std::vector<std::filesystem::path> owners;
    for (const Project& project : tree_.Content().projects) {
        if (std::ranges::any_of(project.files, [&same](const SourceFile& source) {
                return same(source) || std::ranges::any_of(source.members, same);
            })) {
            owners.push_back(project.path);
        }
    }
    const Project* project = StartProject();
    debugFile_.SetLines(file, lines, owners, project ? project->path : std::filesystem::path());
}

/// The lines of the breakpoints move while the user types.
void MainWindow::KeepBreakpoints(const Editor& editor)
{
    if (editor.file.CanBreak()) {
        SetBreakpoints(editor.file.Path(), editor.file.Breakpoints());
    }
}

void MainWindow::ShowDebugMarks(Editor& editor)
{
    FileView& view = editor.file;
    if (!view.HasText()) {
        return;
    }
    const std::vector<size_t> lines = debugFile_.Lines(view.Path());
    std::vector<size_t> bound;
    std::ranges::copy_if(lines, std::back_inserter(bound), [&](size_t line) {
        return !debugger_.Active() || std::ranges::any_of(bound_, [&](const debug::Breakpoint& other) {
            return other.line == line && EqualNoCase(other.file, view.Path());
        });
    });
    view.SetBreakpoints(lines, bound);
    std::optional<size_t> execution;
    if (paused_ && paused_->frame < paused_->frames.size()) {
        const debug::Frame& frame = paused_->frames[paused_->frame];
        if (frame.line > 0 && SamePath(DebugSource(frame.file), view.Path())) {
            execution = frame.line;
        }
    }
    view.SetExecution(execution, execution && paused_->frame == 0);
    view.SetEvaluate(paused_ ? [this](const std::wstring& expression) { return debugger_.Evaluate(expression); }
                             : FileView::Evaluate());
}

void MainWindow::ShowAllDebugMarks()
{
    for (Editor* editor : editors_) {
        KeepBreakpoints(*editor);
        ShowDebugMarks(*editor);
    }
    ListBreakpoints();
}

void MainWindow::ListBreakpoints()
{
    std::vector<DebugView::BreakpointRow> rows;
    for (const debug::Breakpoint& breakpoint : debugFile_.Breakpoints()) {
        const bool bound = std::ranges::any_of(bound_, [&breakpoint](const debug::Breakpoint& other) {
            return other.line == breakpoint.line && EqualNoCase(other.file, breakpoint.file);
        });
        rows.push_back({breakpoint, !debugger_.Active() ? L"" : bound ? L"Active" : L"No code loaded"});
    }
    std::ranges::sort(rows, [](const DebugView::BreakpointRow& a, const DebugView::BreakpointRow& b) {
        const int names = _wcsicmp(std::filesystem::path(a.place.file).filename().c_str(), std::filesystem::path(b.place.file).filename().c_str());
        const int paths = names != 0 ? names : _wcsicmp(a.place.file.c_str(), b.place.file.c_str());
        return paths != 0 ? paths < 0 : a.place.line < b.place.line;
    });
    debugView_.ShowBreakpoints(std::move(rows));
}

/// To call when the text of the editor has been replaced and its breakpoints are kept: lists them, and the one that is
/// selected in the list stays selected, even if their order is another one.
std::function<void()> MainWindow::FollowSelectedBreakpoint(const Editor& editor)
{
    KeepBreakpoints(editor); // the selection is in the lines as they are now
    ListBreakpoints();
    std::optional<debug::Breakpoint> selected = debugView_.SelectedBreakpoint();
    if (!selected || !editor.file.HasText() || !EqualNoCase(selected->file, editor.file.Path())) {
        return [this] { ListBreakpoints(); };
    }
    return [this, &editor, place = std::move(*selected), before = editor.file.Text()]() mutable {
        place.line = FollowLines(before, editor.file.Text(), {place.line - 1}).front() + 1;
        ListBreakpoints();
        debugView_.SelectBreakpoint(place);
    };
}

void MainWindow::RemoveBreakpoint(const debug::Breakpoint& breakpoint)
{
    std::vector<size_t> lines = debugFile_.Lines(breakpoint.file);
    std::erase(lines, breakpoint.line);
    SetBreakpoints(breakpoint.file, lines);
    for (Editor* editor : editors_) {
        if (SamePath(editor->file.Path(), breakpoint.file)) {
            ShowDebugMarks(*editor);
        }
    }
    debugger_.SetBreakpoints(debugFile_.Breakpoints());
    UpdateDebugCommands();
}

/// In the line of the caret.
void MainWindow::ToggleBreakpoint(Editor& editor)
{
    if (!editor.file.CanBreak() || Designing(editor)) {
        SetStatus(L"Breakpoints are only possible in C++ files");
        return;
    }
    std::vector<size_t> lines = editor.file.Breakpoints();
    const size_t line = editor.file.LineAt(editor.file.CaretPosition()) + 1;
    if (std::erase(lines, line) == 0) {
        lines.push_back(line);
        std::ranges::sort(lines);
    }
    SetBreakpoints(editor.file.Path(), lines);
    ShowDebugMarks(editor);
    debugger_.SetBreakpoints(debugFile_.Breakpoints());
    UpdateDebugCommands();
}

void MainWindow::RemoveBreakpoints()
{
    debugFile_.RemoveBreakpoints();
    std::ranges::for_each(editors_, [this](Editor* editor) { ShowDebugMarks(*editor); });
    debugger_.SetBreakpoints({});
    UpdateDebugCommands();
}

// --- Commands ---

void MainWindow::OnDebugCommand(int id)
{
    switch (id) {
    case IDM_DEBUG_START:
        if (debugger_.Active()) {
            debugger_.Continue();
        } else {
            StartDebugging(true);
        }
        break;
    case IDM_DEBUG_CONTINUE:
        debugger_.Continue();
        break;
    case IDM_DEBUG_PAUSE:
        debugger_.Pause();
        break;
    case IDM_DEBUG_STOP:
        debugger_.Stop();
        break;
    case IDM_DEBUG_OVER:
        debugger_.Go(debug::Step::Over);
        break;
    case IDM_DEBUG_INTO:
        debugger_.Go(debug::Step::Into);
        break;
    case IDM_DEBUG_OUT:
        debugger_.Go(debug::Step::Out);
        break;
    case IDM_DEBUG_RUN_TO:
        if (editor_->file.CanBreak() && !Designing()) {
            debugger_.RunTo({editor_->file.Path(), editor_->file.LineAt(editor_->file.CaretPosition()) + 1});
        }
        break;
    case IDM_DEBUG_BREAKPOINT:
        ToggleBreakpoint(*editor_);
        break;
    case IDM_DEBUG_REMOVE_ALL:
        RemoveBreakpoints();
        break;
    case IDM_DEBUG_WATCH: {
        const std::string expression = editor_->file.CanBreak() && !Designing()
                                           ? editor_->file.ExpressionAt(static_cast<sptr_t>(editor_->file.CaretPosition()))
                                           : std::string();
        if (expression.empty()) {
            SetStatus(L"There is no name at the caret");
            break;
        }
        ShowDebug(true);
        debugView_.AddWatch(FromUtf8(expression));
        break;
    }
    case IDM_DEBUG_EXCEPTIONS:
        view_.stopAtExceptions = !view_.stopAtExceptions;
        debugger_.StopAtExceptions(view_.stopAtExceptions);
        SaveView();
        UpdateDebugCommands();
        break;
    case IDM_DEBUG_EXTERNAL:
        view_.externalCode = !view_.externalCode;
        debugView_.ShowExternalCode(view_.externalCode);
        stacksView_.ShowExternalCode(view_.externalCode);
        SaveView();
        UpdateDebugCommands();
        break;
    default:
        break;
    }
}

/// What the pane of the debugger tells.
void MainWindow::OnDebugView(int code)
{
    switch (code) {
    case DebugView::kGo:
        debugFocus_ = true;
        [[fallthrough]];
    case DebugView::kSelect:
        debugger_.Select(debugView_.SelectedThread(), debugView_.SelectedFrame());
        break;
    case DebugView::kExpand:
        debugger_.Expand(debugView_.Generation(), debugView_.Expanding());
        break;
    case DebugView::kWatches:
        debugFile_.SetWatches(debugView_.Watches());
        debugger_.SetWatches(debugView_.Watches());
        if (!debugger_.Active()) {
            debugView_.ShowEnded(L"No program is being debugged (Alt+F9 starts one)", false);
        }
        break;
    case DebugView::kClose:
        ShowDebug(false);
        break;
    case DebugView::kExternal:
        OnDebugCommand(IDM_DEBUG_EXTERNAL);
        break;
    case DebugView::kGoBreakpoint:
    case DebugView::kRemoveBreakpoint:
        for (const Editor* editor : editors_) { // the lines may have moved since the list was filled; the order stays
            KeepBreakpoints(*editor);
        }
        ListBreakpoints();
        if (const std::optional<debug::Breakpoint> breakpoint = debugView_.SelectedBreakpoint(); !breakpoint) {
            break;
        } else if (code == DebugView::kRemoveBreakpoint) {
            RemoveBreakpoint(*breakpoint);
        } else {
            GoFrom(breakpoint->file, TextPosition{breakpoint->line - 1, 0, 0}, false);
        }
        break;
    case DebugView::kRemoveBreakpoints:
        RemoveBreakpoints();
        break;
    default:
        break;
    }
}

/// What the picture of the calls tells.
void MainWindow::OnParallelStacks(int code)
{
    debugFocus_ = code == ParallelStacks::kGo;
    debugger_.Select(stacksView_.SelectedThread(), stacksView_.SelectedFrame());
}

/// That takes a while in a program with many threads, so it is done only if they are to be seen.
void MainWindow::ReadParallelStacks()
{
    if (paused_ && !stacksRead_ && StacksVisible()) {
        stacksRead_ = true;
        debugger_.ReadStacks();
    }
}

bool MainWindow::HandleDebugKeys(const MSG& message)
{
    if (message.message != WM_KEYDOWN || !debugger_.Active() || !IsWindowEnabled(hwnd_)) {
        return false;
    }
    if (const HWND root = GetAncestor(message.hwnd, GA_ROOT); root != hwnd_ && !IsFloat(root)) {
        return false;
    }
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    const bool ctrl  = GetKeyState(VK_CONTROL) < 0;
    int id = 0;
    switch (message.wParam) {
    case VK_F2:
        id = ctrl && !shift ? IDM_DEBUG_STOP : 0;
        break;
    case VK_F4:
        id = !ctrl && !shift ? IDM_DEBUG_RUN_TO : 0;
        break;
    case VK_F7:
        id = !ctrl && !shift ? IDM_DEBUG_INTO : 0;
        break;
    case VK_F8:
        id = ctrl ? 0 : shift ? IDM_DEBUG_OUT : IDM_DEBUG_OVER;
        break;
    case VK_F9:
        id = !ctrl && !shift ? IDM_DEBUG_CONTINUE : 0;
        break;
    default:
        break;
    }
    if (id == 0) {
        return false;
    }
    SendMessageW(hwnd_, WM_COMMAND, MAKEWPARAM(id, 1), 0);
    return true;
}

void MainWindow::UpdateDebugCommands()
{
    const bool active  = debugger_.Active();
    const bool stopped = active && debugger_.Stopped();
    for (const auto& [id, enabled] : {std::pair{IDM_DEBUG_START, !active && DebugProject() != nullptr},
                                      {IDM_DEBUG_CONTINUE, stopped},
                                      {IDM_DEBUG_PAUSE, active && !stopped},
                                      {IDM_DEBUG_STOP, active},
                                      {IDM_DEBUG_OVER, stopped},
                                      {IDM_DEBUG_INTO, stopped},
                                      {IDM_DEBUG_OUT, stopped},
                                      {IDM_DEBUG_RUN_TO, stopped},
                                      {IDM_DEBUG_REMOVE_ALL, !debugFile_.Breakpoints().empty()}}) {
        EnableMenuItem(GetMenu(hwnd_), static_cast<UINT>(id), MF_BYCOMMAND | (enabled ? MF_ENABLED : MF_GRAYED));
        EnableButton(id, enabled);
    }
    ListBreakpoints();
    CheckMenuItem(GetMenu(hwnd_), IDM_DEBUG_EXTERNAL, MF_BYCOMMAND | (view_.externalCode ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(GetMenu(hwnd_), IDM_DEBUG_EXCEPTIONS, MF_BYCOMMAND | (view_.stopAtExceptions ? MF_CHECKED : MF_UNCHECKED));
}

void MainWindow::ShowDebug(bool show)
{
    debug_ = show;
    if (show) {
        bottomTop_ = Panel::Debug;
        Uncover(Panel::Debug);
    } else if (debugView_.HasFocus()) {
        LeaveBottom();
    }
    ShowBottom();
}

/// It comes back with the next start of the debugger, unless the user has closed it.
void MainWindow::ShowParallelStacks(bool show)
{
    stacks_ = show;
    view_.parallelStacks = show;
    if (show) {
        bottomTop_ = Panel::Stacks;
        Uncover(Panel::Stacks);
    } else if (stacksView_.HasFocus()) {
        LeaveBottom();
    }
    ShowBottom();
}
