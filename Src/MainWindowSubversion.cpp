// The state of the files in Subversion, and the commands for it, which TortoiseSVN carries out.

#include "MainWindow.h"

#include <algorithm>
#include <format>
#include <utility>

#include "resource.h"

namespace {

constexpr wchar_t kTitle[]   = L"CbprojEditor";
constexpr size_t kNameLength = 60; ///< Characters of a name in the menu; the rest is cut off.

using File = std::pair<std::filesystem::path, vc::State>;

struct ItemCommand {
    int id;
    const wchar_t* name; ///< Of TortoiseProc.exe.
    const wchar_t* text; ///< In the menu, before the name of the target.
};

constexpr ItemCommand kItemCommands[]{
    {IDM_SVN_ITEM_COMMIT, L"commit", L"&Commit"},          {IDM_SVN_ITEM_UPDATE, L"update", L"U&pdate"},
    {IDM_SVN_ITEM_DIFF, L"diff", L"Show &Differences"},    {IDM_SVN_ITEM_LOG, L"log", L"Show &Log"},
    {IDM_SVN_ITEM_BLAME, L"blame", L"&Blame"},             {IDM_SVN_ITEM_ADD, L"add", L"&Add"},
    {IDM_SVN_ITEM_RESOLVE, L"resolve", L"Re&solve"},       {IDM_SVN_ITEM_REVERT, L"revert", L"&Revert"},
};

struct CopyCommand {
    int id;
    const wchar_t* name;
};

constexpr CopyCommand kCopyCommands[]{{IDM_SVN_COMMIT, L"commit"},
                                      {IDM_SVN_UPDATE, L"update"},
                                      {IDM_SVN_CHECK, L"repostatus"},
                                      {IDM_SVN_BROWSE, L"repobrowser"},
                                      {IDM_SVN_CLEANUP, L"cleanup"}};

const wchar_t* CommandName(int id)
{
    if (const auto found = std::ranges::find(kItemCommands, id, &ItemCommand::id); found != std::end(kItemCommands)) {
        return found->name;
    }
    const auto found = std::ranges::find(kCopyCommands, id, &CopyCommand::id);
    return found == std::end(kCopyCommands) ? nullptr : found->name;
}

/// The server knows it.
bool Versioned(vc::State state)
{
    return state != vc::State::None && state != vc::State::Unversioned && state != vc::State::Added;
}

std::wstring ForMenu(const std::wstring& name)
{
    std::wstring text;
    for (const wchar_t c : name.substr(0, kNameLength)) {
        text.append(c == L'&' ? 2 : 1, c);
    }
    return name.size() > kNameLength ? text + L"\u2026" : text;
}

/// Of a folder: what is changed in it counts.
vc::State FolderState(const vc::Snapshot& states, const std::filesystem::path& folder)
{
    const vc::State state       = states.Guess(folder);
    const vc::WorkingCopy* copy = states.CopyOf(folder);
    if (!copy || state != vc::State::Normal) {
        return state;
    }
    std::wstring below = vc::Snapshot::KeyOf(folder);
    if (!below.ends_with(L'\\')) {
        below += L'\\';
    }
    const bool changed = std::ranges::any_of(copy->changes, [&](const vc::Change& change) {
        return change.state != vc::State::Unversioned && vc::Snapshot::KeyOf(copy->root / change.path).starts_with(below);
    });
    return changed ? vc::State::Modified : state;
}

} // namespace

// --- The state ---

/// Reads the state again in the background, since something may have changed.
///
/// @param another  Other projects are open now, or none, so that the present state means nothing.
void MainWindow::RefreshChanges(bool another)
{
    if (another) {
        statusReader_.Cancel();
        statusAgain_ = false;
        states_      = {};
        tree_.SetStates(states_);
        changes_.Set({}, false);
    }
    if (open_.files.empty()) {
        return;
    }
    if (statusReader_.Running()) { // it may have passed the change already
        statusAgain_ = true;
        return;
    }
    std::vector<std::wstring> files = tree_.TextFiles();
    if (const std::filesystem::path& group = tree_.Content().path; !group.empty()) {
        files.push_back(group.native());
    }
    statusReader_.Start(std::move(files), hwnd_, kStatusMessage);
}

void MainWindow::OnStatusRead(WPARAM run)
{
    vc::Snapshot states;
    if (!statusReader_.Take(run, states)) {
        return;
    }
    if (states != states_) {
        states_ = std::move(states);
        tree_.SetStates(states_);
    }
    changes_.Set(states_.copies, true);
    UpdateSvnCommands();
    if (std::exchange(statusAgain_, false)) {
        RefreshChanges();
    }
}

// --- What the commands are for ---

/// The one with what is selected or shown, otherwise the first; empty if there is none.
std::filesystem::path MainWindow::MainWorkingCopy() const
{
    if (const SvnTarget target = SelectedTarget(); !target.files.empty()) {
        if (const vc::WorkingCopy* copy = states_.CopyOf(target.files.front().first)) {
            return copy->root;
        }
    }
    return states_.copies.empty() ? std::filesystem::path() : states_.copies.front().root;
}

/// Without files if the path is in no working copy.
MainWindow::SvnTarget MainWindow::FileTarget(const std::filesystem::path& path) const
{
    const vc::State state = states_.Guess(path);
    if (state == vc::State::None) {
        return {};
    }
    return {.name = path.filename().wstring(), .files = {{path, state}}, .folder = path, .single = true};
}

MainWindow::SvnTarget MainWindow::ChangesTarget() const
{
    const std::optional<ChangesView::Selection> selected = changes_.Selected();
    if (!selected) {
        return {};
    }
    const std::filesystem::path path = selected->path.empty() ? selected->root : selected->root / selected->path;
    const bool changed = selected->state != vc::State::Normal; // otherwise it only holds the changes
    return {.name   = path.filename().wstring(),
            .files  = {{path, changed ? selected->state : FolderState(states_, path)}},
            .folder = path,
            .single = !selected->folder};
}

/// Of the page with the pending changes if that has the focus, otherwise of the tree or the explorer; if nothing that
/// is a file is selected there, the file that is shown.
MainWindow::SvnTarget MainWindow::SelectedTarget() const
{
    if (states_.copies.empty()) {
        return {};
    }
    if (PageFocused(Page::Changes)) {
        return ChangesTarget();
    }
    SvnTarget target;
    const auto add = [&](const std::filesystem::path& path) {
        const vc::State state = states_.Of(path.native());
        if (state != vc::State::None &&
            std::ranges::none_of(target.files, [&path](const File& file) { return EqualNoCase(file.first.native(), path.native()); })) {
            target.files.emplace_back(path, state);
        }
    };
    if (view_.filesystem) {
        const std::vector<ExplorerItem> selection = explorer_.Selection();
        if (selection.size() == 1 && selection.front().entry.empty()) {
            const ExplorerItem& item = selection.front();
            target = FileTarget(item.file);
            if (item.folder && !target.files.empty()) {
                target.files.front().second = FolderState(states_, item.file);
                target.single = false;
            }
            return target;
        }
    } else if (const SourceFile* source = tree_.SelectedSource()) {
        target.name   = source->name;
        target.single = true;
        add(source->path);
        std::ranges::for_each(source->members, add, &SourceFile::path);
        if (!target.files.empty()) {
            target.folder = target.files.front().first;
        }
        return target;
    } else if (tree_.ProjectNodeSelected()) {
        const Project& project = *tree_.SelectedProject();
        // A comparison of each with all would take too long here.
        std::vector<std::wstring> files{project.path.native()};
        for (const SourceFile& file : project.files) {
            files.push_back(file.path);
            std::ranges::transform(file.members, std::back_inserter(files), &SourceFile::path);
        }
        target.name   = project.path.filename().wstring();
        target.folder = project.path.parent_path();
        for (std::wstring& file : files) {
            if (const vc::State state = states_.Of(file); state != vc::State::None) {
                target.files.emplace_back(std::move(file), state);
            }
        }
        std::ranges::sort(target.files);
        const auto repeated = std::ranges::unique(target.files);
        target.files.erase(repeated.begin(), repeated.end());
        return target;
    } else if (tree_.SelectedKind() == ProjectTree::Kind::Group) {
        const std::filesystem::path& group = tree_.Content().path;
        const vc::WorkingCopy* copy = group.empty() ? &states_.copies.front() : states_.CopyOf(group);
        if (copy) {
            target.name   = copy->root.filename().wstring();
            target.folder = copy->root;
            target.files.emplace_back(copy->root, FolderState(states_, copy->root));
        }
        return target;
    } else if (const std::filesystem::path path = SelectedPath(); !path.empty()) {
        return FileTarget(path);
    }
    const Document* shown = documents_.Active();
    return shown && shown->editable && shown->problem.empty() ? FileTarget(shown->path) : target;
}

/// What the command gets; nothing if it is not possible.
std::vector<std::filesystem::path> MainWindow::SvnPaths(int id, const SvnTarget& target) const
{
    if (std::ranges::find(kCopyCommands, id, &CopyCommand::id) != std::end(kCopyCommands)) {
        const std::filesystem::path root = MainWorkingCopy();
        return root.empty() ? std::vector<std::filesystem::path>() : std::vector{root};
    }
    std::vector<std::filesystem::path> paths;
    const auto collect = [&](const auto& wanted) {
        for (const auto& [path, state] : target.files) {
            if (wanted(state)) {
                paths.push_back(path);
            }
        }
    };
    const auto first = [&](const std::filesystem::path& path) { return std::vector{path}; };
    switch (id) {
    case IDM_SVN_ITEM_COMMIT: // which offers to add what is not versioned
        collect([](vc::State state) { return vc::IsChanged(state) || state == vc::State::Unversioned; });
        break;
    case IDM_SVN_ITEM_UPDATE:
        if (target.single) {
            collect(Versioned);
        } else if (std::ranges::any_of(target.files, Versioned, &File::second)) {
            return first(target.folder);
        }
        break;
    case IDM_SVN_ITEM_DIFF:
        if (target.single) {
            collect(vc::IsChanged);
        }
        break;
    case IDM_SVN_ITEM_LOG:
        if (std::ranges::any_of(target.files, Versioned, &File::second)) {
            return first(target.folder);
        }
        break;
    case IDM_SVN_ITEM_BLAME:
        if (target.single && !target.files.empty() && Versioned(target.files.front().second)) {
            return first(target.files.front().first);
        }
        break;
    case IDM_SVN_ITEM_ADD:
        collect([](vc::State state) { return state == vc::State::Unversioned; });
        break;
    case IDM_SVN_ITEM_RESOLVE:
        collect([](vc::State state) { return state == vc::State::Conflicted; });
        break;
    case IDM_SVN_ITEM_REVERT:
        collect(vc::IsChanged);
        break;
    default:
        break;
    }
    return paths;
}

// --- The commands ---

void MainWindow::RunSvn(int id, const SvnTarget& target)
{
    const std::vector<std::filesystem::path> paths = SvnPaths(id, target);
    if (paths.empty()) {
        return;
    }
    const bool reads = id == IDM_SVN_ITEM_LOG || id == IDM_SVN_ITEM_BLAME || id == IDM_SVN_BROWSE;
    if (!reads) { // the others go by what is on the disk
        FinishEditing();
        if (!ConfirmDiscard()) {
            return;
        }
    }
    if (tortoises_ == 0) {
        fileTimes_ = FileTimes();
    }
    const auto run = [&](const std::vector<std::filesystem::path>& files) {
        const std::wstring error = svn::tortoise::Run(CommandName(id), files, hwnd_, kTortoiseMessage);
        if (error.empty()) {
            ++tortoises_;
            return true;
        }
        MessageBoxW(hwnd_, error.c_str(), kTitle, MB_OK | MB_ICONERROR);
        return false;
    };
    if (id != IDM_SVN_ITEM_DIFF) {
        run(paths);
        return;
    }
    for (const std::filesystem::path& path : paths) { // it takes only one
        if (!run({path})) {
            break;
        }
    }
}

/// When the files are written that the window shows, or that the tree is made from.
std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> MainWindow::FileTimes() const
{
    std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> times;
    const auto add = [&times](const std::filesystem::path& path) {
        std::error_code error;
        const std::filesystem::file_time_type time = std::filesystem::last_write_time(path, error);
        times.emplace_back(path, error ? std::filesystem::file_time_type() : time);
    };
    for (const std::wstring& file : tree_.TextFiles()) {
        const std::wstring extension = std::filesystem::path(file).extension().wstring();
        if (EqualNoCase(extension, L".cbproj") || EqualNoCase(extension, L".optset")) {
            add(file);
        }
    }
    if (!tree_.Content().path.empty()) {
        add(tree_.Content().path);
    }
    for (const Document& document : documents_.All()) {
        if (document.editable) {
            add(document.path);
        }
    }
    return times;
}

/// Reads what an update or a revert has changed, as nothing else would tell.
void MainWindow::OnTortoiseClosed()
{
    if (!IsWindowEnabled(hwnd_)) { // a dialog may work with what is open
        tortoiseClosed_ = true;
        return;
    }
    CommitText();
    std::vector<std::filesystem::path> changed;
    for (const auto& [path, before] : fileTimes_) {
        std::error_code error;
        const std::filesystem::file_time_type time = std::filesystem::last_write_time(path, error);
        if ((error ? std::filesystem::file_time_type() : time) != before) {
            changed.push_back(path);
        }
    }
    fileTimes_ = tortoises_ > 0 ? FileTimes() : decltype(fileTimes_)();
    const ProjectGroup& group = tree_.Content();
    if (std::ranges::any_of(changed, [&group](const auto& path) { return EqualNoCase(path.native(), group.path.native()); })) {
        if (edited_.Modified().empty()) {
            LoadRequest request = open_;
            request.reload      = true;
            Load(std::move(request));
        } else {
            SetStatus(L"The group has changed on the disk. F5 reads it again.");
            RefreshChanges();
        }
        return;
    }
    if (!changed.empty()) {
        std::vector<std::filesystem::path> projects; // only these, so that the tree stays as it is
        for (const std::filesystem::path& path : changed) {
            edited_.Refresh(path); // not if it is changed here as well; saving it asks then
        }
        for (const Project& project : group.projects) {
            if (std::ranges::any_of(changed, [&project](const std::filesystem::path& path) {
                    return EqualNoCase(path.native(), project.path.native()) || UsesOptionSet(project, path);
                })) {
                projects.push_back(project.path);
            }
        }
        const ReadAgain read = projects.empty() ? ReadAgain() : ReadProjectsAgain(projects);
        ReadFilesAgain();
        if (!read.error.empty()) { // such as the marks of a conflict
            SetStatus(L"Cannot read " + read.error);
        }
    }
    RefreshChanges(); // with the files that the projects have now
}

void MainWindow::OnChange(const std::filesystem::path& path)
{
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) {
        SetStatus(path.wstring() + L" is not on the disk");
        return;
    }
    if (const size_t index = documents_.Find(path); index != Documents::kNone) {
        ActivateDocument(index, false);
        return;
    }
    FinishEditing();
    RecordPlace();
    OpenDocument({.path = path, .title = path.wstring(), .preview = true});
    loose_ = SelectNode(Document(*documents_.Active())) ? std::filesystem::path() : path;
    ShowSelection();
}

void MainWindow::OnChangesCommand(int id)
{
    if (id == IDM_SVN_REFRESH) {
        RefreshChanges();
    } else {
        RunSvn(id, ChangesTarget());
    }
}

bool MainWindow::CanRunChangesCommand(int id) const
{
    return id == IDM_SVN_REFRESH ? !open_.files.empty() : !SvnPaths(id, ChangesTarget()).empty();
}

// --- The menus ---

/// Only with what is possible.
HMENU MainWindow::SvnMenu(const SvnTarget& target) const
{
    const HMENU menu = CreatePopupMenu();
    bool separator   = false;
    for (const ItemCommand& command : kItemCommands) {
        if (command.id == IDM_SVN_ITEM_DIFF || command.id == IDM_SVN_ITEM_ADD) {
            separator = GetMenuItemCount(menu) > 0;
        }
        if (SvnPaths(command.id, target).empty()) {
            continue;
        }
        if (std::exchange(separator, false)) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
        const bool folder = command.id == IDM_SVN_ITEM_UPDATE && !target.single;
        const std::wstring text =
            command.text + (folder ? L" \"" + ForMenu(target.folder.filename().wstring()) + L"\"" : std::wstring()) + L"...";
        AppendMenuW(menu, MF_STRING, static_cast<UINT_PTR>(command.id), text.c_str());
        MENUITEMINFOW picture{sizeof(picture), MIIM_BITMAP};
        if (GetMenuItemInfoW(GetMenu(hwnd_), static_cast<UINT>(command.id), FALSE, &picture) && picture.hbmpItem) {
            SetMenuPicture(menu, static_cast<UINT>(command.id), picture.hbmpItem);
        }
    }
    return menu;
}

void MainWindow::AppendSvnMenu(HMENU menu, const SvnTarget& target) const
{
    const HMENU commands = SvnMenu(target);
    if (GetMenuItemCount(commands) > 0) {
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(commands), L"Su&bversion");
    } else {
        DestroyMenu(commands);
    }
}

void MainWindow::OnChangesMenu(POINT point)
{
    const SvnTarget target = ChangesTarget();
    const HMENU menu       = SvnMenu(target);
    const int command = GetMenuItemCount(menu) == 0 ? 0 : static_cast<int>(TrackPopupMenu(
        menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr));
    DestroyMenu(menu);
    if (command != 0) {
        RunSvn(command, target);
    }
}

/// Of the menu bar and of the page.
void MainWindow::UpdateSvnCommands()
{
    const HMENU menu       = GetMenu(hwnd_);
    const SvnTarget target = SelectedTarget();
    const auto update = [&](int id, std::wstring text) {
        MENUITEMINFOW item{sizeof(item), MIIM_STRING | MIIM_STATE};
        item.dwTypeData = text.data();
        item.fState     = SvnPaths(id, target).empty() ? MFS_GRAYED : MFS_ENABLED;
        SetMenuItemInfoW(menu, static_cast<UINT>(id), FALSE, &item);
    };
    for (const ItemCommand& command : kItemCommands) {
        const bool folder       = command.id == IDM_SVN_ITEM_UPDATE && !target.single;
        const std::wstring name = target.files.empty() ? L"" : folder ? target.folder.filename().wstring() : target.name;
        update(command.id, command.text + (name.empty() ? L"" : L" \"" + ForMenu(name) + L"\"") + L"...");
    }
    const std::wstring copy = ForMenu(MainWorkingCopy().filename().wstring());
    const std::wstring name = copy.empty() ? copy : L" \"" + copy + L"\"";
    update(IDM_SVN_UPDATE, L"&Update Working Copy" + name + L"...");
    update(IDM_SVN_COMMIT, L"Commit &Working Copy" + name + L"...");
    for (const int id : {IDM_SVN_CHECK, IDM_SVN_BROWSE, IDM_SVN_CLEANUP}) {
        EnableMenuItem(menu, static_cast<UINT>(id), MF_BYCOMMAND | (copy.empty() ? MF_GRAYED : MF_ENABLED));
    }
    EnableMenuItem(menu, IDM_SVN_REFRESH, MF_BYCOMMAND | (open_.files.empty() ? MF_GRAYED : MF_ENABLED));
    changes_.UpdateButtons();
}
