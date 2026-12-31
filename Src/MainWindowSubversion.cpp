// The state of the files in Subversion, and the commands for it, which TortoiseSVN carries out.

#include "MainWindow.h"

#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <format>
#include <utility>

#include "ProjectEdit.h"
#include "Settings.h"
#include "WorkingFolderDialog.h"
#include "resource.h"

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kTitle[]   = L"CbprojEditor";
constexpr size_t kNameLength = 60; ///< Characters of a name in the menu; the rest is cut off.
constexpr size_t kListed     = 10; ///< Names in a question.

using File = std::pair<std::filesystem::path, vc::State>;

struct ItemCommand {
    int id;
    const wchar_t* name;   ///< Of TortoiseProc.exe; nullptr if it does something else.
    const wchar_t* text;   ///< In the menu, before the name of the target.
    const wchar_t* folder; ///< Likewise for a folder; nullptr if it is the same.
    bool group = false;    ///< It begins a group in the menu.
};

constexpr ItemCommand kItemCommands[]{
    {IDM_SVN_ITEM_COMMIT, L"commit", L"&Commit", nullptr},
    {IDM_SVN_ITEM_UPDATE, L"update", L"U&pdate", nullptr},
    {IDM_SVN_ITEM_DIFF, L"diff", L"Show &Differences", L"Show &Changes", true},
    {IDM_SVN_ITEM_LOG, L"log", L"Show &Log", nullptr},
    {IDM_SVN_ITEM_BLAME, L"blame", L"&Blame", nullptr},
    {IDM_SVN_ITEM_EXPLORE, nullptr, L"Dis&k-Browser", nullptr, true},
    {IDM_SVN_ITEM_BROWSE, L"repobrowser", L"Repo-Browser", nullptr},
    {IDM_SVN_CONFIGURATOR, nullptr, L"Repository Confi&gurator", nullptr},
    {IDM_SVN_ITEM_BRANCH, L"copy", L"Branc&h", nullptr, true},
    {IDM_SVN_ITEM_SWITCH, L"switch", L"S&witch", nullptr},
    {IDM_SVN_ITEM_MERGE, L"merge", L"&Merge", nullptr},
    {IDM_SVN_ITEM_ADD, L"add", L"&Add", nullptr, true},
    {IDM_SVN_ITEM_RESOLVE, L"resolve", L"Re&solve", nullptr},
    {IDM_SVN_ITEM_REVERT, L"revert", L"&Revert", L"&Revert Recursively"},
    {IDM_SVN_REVERT_PROPS, nullptr, L"Revert Properties Only", nullptr},
    {IDM_SVN_ITEM_REVISION, L"update /rev", L"Update To Revision", nullptr},
};

constexpr ItemCommand kPropertiesCommand{IDM_SVN_ITEM_PROPS, L"properties", L"Subversion Properties", nullptr, true};

/// They add what is not versioned to the property svn:ignore of its folder, or to svn:global-ignores.
struct IgnoreCommand {
    int id;
    const wchar_t* name;
    bool type; ///< By the extension.
    const wchar_t* text; ///< In the menu, after what is ignored.
};

constexpr IgnoreCommand kIgnoreCommands[]{
    {IDM_SVN_IGNORE_NAME, L"ignore", false, L""},
    {IDM_SVN_IGNORE_TYPE, L"ignore /onlymask", true, L""},
    {IDM_SVN_IGNORE_NAMES, L"ignore /recursive", false, L" (Recursively)"},
    {IDM_SVN_IGNORE_TYPES, L"ignore /onlymask /recursive", true, L" (Recursively)"},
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
    if (id == kPropertiesCommand.id) {
        return kPropertiesCommand.name;
    }
    if (const auto found = std::ranges::find(kIgnoreCommands, id, &IgnoreCommand::id); found != std::end(kIgnoreCommands)) {
        return found->name;
    }
    const auto found = std::ranges::find(kCopyCommands, id, &CopyCommand::id);
    return found == std::end(kCopyCommands) ? nullptr : found->name;
}

/// The server knows it.
bool Versioned(vc::State state)
{
    return state != vc::State::None && state != vc::State::Ignored && state != vc::State::Unversioned &&
           state != vc::State::Added;
}

/// The working copy does not know it, but it is there.
bool Extra(vc::State state)
{
    return state == vc::State::Unversioned || state == vc::State::Ignored;
}

std::wstring ForMenu(const std::wstring& name)
{
    std::wstring text;
    for (const wchar_t c : name.substr(0, kNameLength)) {
        text.append(c == L'&' ? 2 : 1, c);
    }
    return name.size() > kNameLength ? text + L"\u2026" : text;
}

std::wstring IgnoreText(const IgnoreCommand& command, const std::filesystem::path& path)
{
    const std::wstring name = command.type ? L"*" + path.extension().native() : path.filename().native();
    return (name.empty() ? L"Name" : ForMenu(name)) + command.text;
}

/// Whether there is such a change somewhere below the folder.
template <typename Wanted>
bool AnyBelow(const vc::WorkingCopy& copy, const std::filesystem::path& folder, const Wanted& wanted)
{
    std::wstring start      = vc::Snapshot::KeyOf(folder); // from the root
    const std::wstring root = vc::Snapshot::KeyOf(copy.root);
    start.erase(0, root.size() + (root.ends_with(L'\\') ? 0 : 1));
    if (!start.empty()) {
        start += L'\\';
    }
    return std::ranges::any_of(copy.changes, [&](const vc::Change& change) {
        return wanted(change.state) && change.path.size() > start.size() &&
               _wcsnicmp(change.path.c_str(), start.c_str(), start.size()) == 0;
    });
}

/// Of a folder: what is changed in it counts.
vc::State FolderState(const vc::Snapshot& states, const std::filesystem::path& folder)
{
    const vc::State state       = states.Guess(folder);
    const vc::WorkingCopy* copy = states.CopyOf(folder);
    if (!copy || state != vc::State::Normal) {
        return state;
    }
    return AnyBelow(*copy, folder, [](vc::State changed) { return !Extra(changed); }) ? vc::State::Modified : state;
}

/// It is for all that is in a folder.
bool WholeFolder(const auto& target)
{
    return !target.single && target.files.size() == 1 && target.files.front().first == target.folder;
}

const wchar_t* TextOf(const ItemCommand& command, const auto& target)
{
    return command.folder && WholeFolder(target) ? command.folder : command.text;
}

/// Whether only its properties are changed; those of a folder are all that can be.
bool PropertiesChanged(const vc::Snapshot& states, const std::filesystem::path& path)
{
    const vc::WorkingCopy* copy = states.CopyOf(path);
    const std::wstring key      = vc::Snapshot::KeyOf(path);
    return copy && std::ranges::any_of(copy->changes, [&](const vc::Change& change) {
        return change.state == vc::State::Modified && (change.folder || change.properties) &&
               vc::Snapshot::KeyOf(change.path.empty() ? copy->root : copy->root / change.path) == key;
    });
}

bool IsRoot(const vc::Snapshot& states, const std::filesystem::path& path)
{
    const vc::WorkingCopy* copy = states.CopyOf(path);
    return copy && vc::Snapshot::KeyOf(copy->root) == vc::Snapshot::KeyOf(path);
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
        originalReader_.Cancel();
        originals_.clear();
        originalsRead_.clear();
        workingFolder_.clear();
        if (const std::filesystem::path file = MainFile(); !file.empty()) {
            const std::filesystem::path folder = Settings::LoadWorkingFolder(file);
            std::error_code error;
            if (!folder.empty() && std::filesystem::is_directory(file.parent_path() / folder, error)) { // it may be gone
                workingFolder_ = (file.parent_path() / folder).lexically_normal();
                if (!workingFolder_.has_filename()) { // it ends with a backslash, as that of "." does
                    workingFolder_ = workingFolder_.parent_path();
                }
            }
        }
        ShowOriginals(true);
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
    statusReader_.Start(std::move(files), {.root = workingFolder_, .ignored = view_.ignored}, hwnd_, kStatusMessage);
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
    ShowOriginals(true);
    UpdateSvnCommands();
    if (std::exchange(statusAgain_, false)) {
        RefreshChanges();
    }
}

/// Gives the editors what they compare their files with. What is not known yet is read in the background.
///
/// @param again  It may be another one by now. The present ones stay until that is known.
void MainWindow::ShowOriginals(bool again)
{
    if (again) {
        originalsRead_.clear();
    }
    std::vector<std::wstring> missing;
    std::set<std::wstring> shown;
    const std::wstring within = vc::Snapshot::KeyOf(workingFolder_) + L'\\';
    for (Editor* editor : editors_) {
        const std::wstring& path = editor->file.Path();
        const bool matters       = workingFolder_.empty() || vc::Snapshot::KeyOf(path).starts_with(within);
        if (path.empty() || !editor->file.HasText()) {
            continue;
        }
        const auto known = originals_.find(path);
        editor->file.SetOriginal(matters && known != originals_.end() ? known->second : nullptr);
        if (matters && shown.insert(path).second && !originalsRead_.contains(path)) {
            missing.push_back(path);
        }
    }
    if (again) {
        std::erase_if(originals_, [&shown](const auto& original) { return !shown.contains(original.first); });
    }
    if (!missing.empty()) {
        originalReader_.Start(std::move(missing), hwnd_, kOriginalMessage);
    }
}

void MainWindow::OnOriginalsRead(WPARAM run)
{
    svn::OriginalReader::Originals read;
    if (!originalReader_.Take(run, read)) {
        return;
    }
    for (auto& [path, original] : read) {
        originalsRead_.insert(path);
        originals_[path] = std::move(original);
    }
    ShowOriginals(false);
}

void MainWindow::GoToChange(bool forward)
{
    if (!Designing() && editor_->file.HasText() && !editor_->file.GoToChange(forward)) {
        SetStatus(forward ? L"There is no change after this line." : L"There is no change before this line.");
    }
}

/// The group, or the first project if there is none; empty if nothing is open.
std::filesystem::path MainWindow::MainFile() const
{
    if (const std::filesystem::path& group = tree_.Content().path; !group.empty()) {
        return group;
    }
    return open_.files.empty() ? std::filesystem::path() : open_.files.front();
}

/// @param chosen  The working copy that the dialog is opened for; empty if it is for the present setting.
void MainWindow::ChooseWorkingFolder(const std::filesystem::path& chosen)
{
    const std::filesystem::path file = MainFile();
    if (file.empty()) {
        return;
    }
    const std::filesystem::path present = Settings::LoadWorkingFolder(file);
    std::filesystem::path proposed      = present;
    if (const std::filesystem::path copy = chosen.empty() ? MainWorkingCopy() : chosen;
        !copy.empty() && (!chosen.empty() || present.empty())) {
        const std::wstring relative = ProjectEdit::RelativePath(copy, file.parent_path());
        proposed                    = relative.empty() ? L"." : relative;
    }
    const std::optional<std::filesystem::path> folder =
        AskForWorkingFolder(hwnd_, file.parent_path(), proposed, chosen.empty() && present.empty());
    if (folder) {
        Settings::SaveWorkingFolder(file, *folder);
        RefreshChanges(true);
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
        } else if (std::ranges::any_of(target.files, vc::IsChanged, &File::second) ||
                   std::ranges::any_of(target.files, Versioned, &File::second)) {
            return first(target.folder);
        }
        break;
    case IDM_SVN_ITEM_EXPLORE:
        if (!target.files.empty()) {
            return first(target.single ? target.files.front().first : target.folder);
        }
        break;
    case IDM_SVN_ITEM_BROWSE:
    case IDM_SVN_ITEM_REVISION:
        if (target.single && !target.files.empty() && Versioned(target.files.front().second)) {
            return first(target.files.front().first);
        }
        [[fallthrough]];
    case IDM_SVN_ITEM_BRANCH:
    case IDM_SVN_ITEM_SWITCH:
    case IDM_SVN_ITEM_MERGE:
        if (WholeFolder(target) && Versioned(target.files.front().second)) {
            return first(target.folder);
        }
        break;
    case IDM_SVN_ITEM_PROPS: // also of what is added
        if (const vc::State state = target.files.empty() ? vc::State::None : target.files.front().second;
            (target.single || WholeFolder(target)) && state != vc::State::None && !Extra(state)) {
            return first(target.files.front().first);
        }
        break;
    case IDM_SVN_CONFIGURATOR:
        if (WholeFolder(target) && IsRoot(states_, target.folder) && !svn::configurator::Program().empty()) {
            return first(target.folder);
        }
        break;
    case IDM_SVN_REVERT_PROPS:
        if (target.files.size() == 1 && PropertiesChanged(states_, target.files.front().first)) {
            return first(target.files.front().first);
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
        if (const vc::WorkingCopy* copy = paths.empty() && WholeFolder(target) ? states_.CopyOf(target.folder) : nullptr;
            copy && AnyBelow(*copy, target.folder, [](vc::State state) { return state == vc::State::Unversioned; })) {
            return first(target.folder); // the dialog lists what is in there
        }
        break;
    case IDM_SVN_ITEM_DELETE:
        collect(Extra);
        std::erase_if(paths, [this](const std::filesystem::path& path) { return IsRoot(states_, path); });
        break;
    case IDM_SVN_IGNORE_NAME:
    case IDM_SVN_IGNORE_NAMES:
    case IDM_SVN_IGNORE_TYPE:
    case IDM_SVN_IGNORE_TYPES:
        collect([](vc::State state) { return state == vc::State::Unversioned; });
        std::erase_if(paths, [this](const std::filesystem::path& path) { // the folder has to be versioned
            const vc::State folder = IsRoot(states_, path) ? vc::State::None : states_.Guess(path.parent_path());
            return folder == vc::State::None || Extra(folder);
        });
        if ((id == IDM_SVN_IGNORE_TYPE || id == IDM_SVN_IGNORE_TYPES) &&
            (!target.single || paths.size() != 1 || paths.front().extension().empty())) {
            return {};
        }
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
    if (id == IDM_SVN_ITEM_DELETE) {
        DeleteFiles(paths);
        return;
    }
    if (id == IDM_SVN_ITEM_EXPLORE) {
        if (!ShowInFileExplorer(paths.front())) {
            SetStatus(L"Cannot find " + paths.front().native());
        }
        return;
    }
    if (id == IDM_SVN_REVERT_PROPS) {
        RevertProperties(paths.front());
        return;
    }
    if (id == IDM_SVN_CONFIGURATOR) {
        if (const std::wstring error = svn::configurator::Run(paths.front(), hwnd_); !error.empty()) {
            MessageBoxW(hwnd_, error.c_str(), kTitle, MB_OK | MB_ICONERROR);
        }
        return;
    }
    const bool reads = id == IDM_SVN_ITEM_LOG || id == IDM_SVN_ITEM_BLAME || id == IDM_SVN_BROWSE ||
                       id == IDM_SVN_ITEM_BROWSE || id == IDM_SVN_ITEM_PROPS ||
                       (id >= IDM_SVN_IGNORE_NAME && id <= IDM_SVN_IGNORE_TYPES);
    if (!reads) { // the others go by what is on the disk
        FinishEditing();
        if (!ConfirmDiscard()) {
            return;
        }
    }
    if (tortoises_ == 0) {
        fileTimes_ = FileTimes();
    }
    // Of a folder the differences are a list of the files.
    const wchar_t* const name = id == IDM_SVN_ITEM_DIFF && !target.single ? CommandName(IDM_SVN_CHECK) : CommandName(id);
    const auto run = [&](const std::vector<std::filesystem::path>& files) {
        const std::wstring error = svn::tortoise::Run(name, files, hwnd_, kTortoiseMessage);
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

/// Those of the file or folder itself, not of what is below.
void MainWindow::RevertProperties(const std::filesystem::path& path)
{
    const std::wstring question = L"Do you want to take back the changes of the Subversion properties of this?\n\n" + path.native();
    if (MessageBoxW(hwnd_, question.c_str(), kTitle, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
        return;
    }
    const HCURSOR previous   = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    const std::wstring error = svn::RevertProperties(path);
    SetCursor(previous);
    if (!error.empty()) {
        MessageBoxW(hwnd_, error.c_str(), kTitle, MB_OK | MB_ICONERROR);
    }
    RefreshChanges();
}

/// Moves them to the recycle bin, folders with all that is in them.
void MainWindow::DeleteFiles(const std::vector<std::filesystem::path>& paths)
{
    std::wstring question = paths.size() == 1 ? L"Move this to the recycle bin?\n"
                                              : std::format(L"Move these {} files to the recycle bin?\n", paths.size());
    for (size_t i = 0; i < std::min(paths.size(), kListed); ++i) {
        std::error_code error;
        question += L"\n" + paths[i].native() +
                    (std::filesystem::is_directory(paths[i], error) ? L" (with all that is in this folder)" : L"");
    }
    question += paths.size() > kListed ? L"\n\u2026" : L"";
    if (MessageBoxW(hwnd_, question.c_str(), kTitle, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
        return;
    }
    ComPtr<IFileOperation> operation;
    HRESULT result = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&operation));
    if (SUCCEEDED(result)) {
        operation->SetOwnerWindow(hwnd_);
        // It still asks before it deletes something for which there is no recycle bin.
        operation->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING | FOFX_RECYCLEONDELETE);
    }
    for (const std::filesystem::path& path : paths) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(result)) {
            result = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item));
        }
        if (SUCCEEDED(result)) {
            result = operation->DeleteItem(item.Get(), nullptr);
        }
    }
    if (SUCCEEDED(result)) {
        result = operation->PerformOperations(); // shows its errors itself
    }
    std::vector<std::filesystem::path> gone;
    for (const Document& document : documents_.All()) {
        std::error_code error;
        const bool below = std::ranges::any_of(paths, [&document](const std::filesystem::path& path) {
            const std::wstring key = vc::Snapshot::KeyOf(document.path);
            const std::wstring top = vc::Snapshot::KeyOf(path);
            return key == top || key.starts_with(top + L'\\');
        });
        if (document.editable && below && !std::filesystem::exists(document.path, error)) {
            gone.push_back(document.path);
        }
    }
    for (const std::filesystem::path& path : gone) {
        CloseDocument(documents_.Find(path));
    }
    if (FAILED(result) && result != HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
        SetStatus(std::format(L"Not everything was deleted (error {:#010x}).", static_cast<unsigned>(result)));
    }
    RefreshChanges();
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
    switch (id) {
    case IDM_SVN_REFRESH:
        RefreshChanges();
        break;
    case IDM_SVN_UNVERSIONED:
    case IDM_SVN_IGNORED: {
        bool& shown = id == IDM_SVN_IGNORED ? view_.ignored : view_.unversioned;
        shown       = !shown;
        SaveView();
        changes_.ShowOthers(view_.unversioned, view_.ignored);
        UpdateSvnCommands();
        if (id == IDM_SVN_IGNORED) {
            RefreshChanges(); // they are only read when they are shown
        }
        break;
    }
    case IDM_SVN_ROOT:
        ChooseWorkingFolder();
        break;
    default:
        RunSvn(id, ChangesTarget());
        break;
    }
}

bool MainWindow::CanRunChangesCommand(int id) const
{
    const bool option = id == IDM_SVN_UNVERSIONED || id == IDM_SVN_IGNORED;
    return option || (id == IDM_SVN_REFRESH ? !open_.files.empty() : !SvnPaths(id, ChangesTarget()).empty());
}

// --- The menus ---

/// Only with what is possible.
HMENU MainWindow::SvnMenu(const SvnTarget& target) const
{
    const HMENU menu = CreatePopupMenu();
    bool separator   = false;
    const auto add = [&](const ItemCommand& command) {
        separator = separator || (command.group && GetMenuItemCount(menu) > 0);
        if (SvnPaths(command.id, target).empty()) {
            return;
        }
        if (std::exchange(separator, false)) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
        const bool folder = command.id == IDM_SVN_ITEM_UPDATE && !target.single;
        const std::wstring text = TextOf(command, target) +
                                  (folder ? L" \"" + ForMenu(target.folder.filename().wstring()) + L"\"" : std::wstring()) +
                                  (command.id == IDM_SVN_ITEM_EXPLORE ? L"" : L"...") +
                                  (command.id == IDM_SVN_ITEM_DIFF && PageFocused(Page::Changes) ? L"\tCtrl+D" : L"");
        AppendMenuW(menu, MF_STRING, static_cast<UINT_PTR>(command.id), text.c_str());
        MENUITEMINFOW picture{sizeof(picture), MIIM_BITMAP};
        if (GetMenuItemInfoW(GetMenu(hwnd_), static_cast<UINT>(command.id), FALSE, &picture) && picture.hbmpItem) {
            SetMenuPicture(menu, static_cast<UINT>(command.id), picture.hbmpItem);
        }
    };
    std::ranges::for_each(kItemCommands, add);
    const HMENU ignore = CreatePopupMenu();
    for (const IgnoreCommand& command : kIgnoreCommands) {
        if (const auto paths = SvnPaths(command.id, target); !paths.empty()) {
            const std::wstring text = paths.size() == 1 ? IgnoreText(command, paths.front())
                                                        : std::format(L"{} Files by Name{}", paths.size(), command.text);
            AppendMenuW(ignore, MF_STRING, static_cast<UINT_PTR>(command.id), text.c_str());
        }
    }
    if (GetMenuItemCount(ignore) > 0) {
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(ignore), L"&Ignore");
    } else {
        DestroyMenu(ignore);
    }
    if (!SvnPaths(IDM_SVN_ITEM_DELETE, target).empty()) {
        AppendMenuW(menu, MF_STRING, IDM_SVN_ITEM_DELETE, L"Delete...");
        MENUITEMINFOW picture{sizeof(picture), MIIM_BITMAP};
        if (GetMenuItemInfoW(GetMenu(hwnd_), IDM_SVN_ITEM_DELETE, FALSE, &picture) && picture.hbmpItem) {
            SetMenuPicture(menu, IDM_SVN_ITEM_DELETE, picture.hbmpItem);
        }
    }
    add(kPropertiesCommand);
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
    if (target.files.empty() || IsRoot(states_, target.folder)) {
        if (GetMenuItemCount(menu) > 0) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
        AppendMenuW(menu, MF_STRING | (open_.files.empty() ? MF_GRAYED : MF_ENABLED), IDM_SVN_ROOT, L"Working Copy R&oot...");
    }
    const int command = GetMenuItemCount(menu) == 0 ? 0 : static_cast<int>(TrackPopupMenu(
        menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr));
    DestroyMenu(menu);
    if (command == IDM_SVN_ROOT) {
        ChooseWorkingFolder(target.folder);
    } else if (command != 0) {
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
        update(command.id, TextOf(command, target) + (name.empty() ? L"" : L" \"" + ForMenu(name) + L"\"") +
                               (command.id == IDM_SVN_ITEM_EXPLORE ? L"" : L"..."));
    }
    for (const IgnoreCommand& command : kIgnoreCommands) {
        update(command.id, target.files.size() == 1 ? IgnoreText(command, target.files.front().first)
                                                    : (command.type ? L"Extension" : L"Names") + std::wstring(command.text));
    }
    update(IDM_SVN_ITEM_DELETE, L"Delete...");
    update(IDM_SVN_ITEM_PROPS, L"Subversion Properties...");
    for (const auto& [id, shown] : {std::pair{IDM_SVN_UNVERSIONED, view_.unversioned}, {IDM_SVN_IGNORED, view_.ignored}}) {
        CheckMenuItem(menu, static_cast<UINT>(id), MF_BYCOMMAND | (shown ? MF_CHECKED : MF_UNCHECKED));
    }
    EnableMenuItem(menu, IDM_SVN_ROOT, MF_BYCOMMAND | (open_.files.empty() ? MF_GRAYED : MF_ENABLED));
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
