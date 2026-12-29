// The lists in the toolbar: the project, its active configuration and platform, and with what it is started.

#include "MainWindow.h"

#include <algorithm>
#include <cwchar>
#include <format>
#include <iterator>

#include "Parallel.h"
#include "ProjectEdit.h"
#include "StartDialog.h"
#include "StartHistory.h"
#include "StudioVariables.h"
#include "Xml.h"
#include "resource.h"

namespace {

constexpr wchar_t kTitle[] = L"CbprojEditor";
constexpr int kNoCommand   = 0; // the menu was closed

/// The lists from left to right. The widths are at 96 DPI.
constexpr struct {
    int id;
    int width;
    int least; ///< In a narrow window.
} kLists[]{{IDM_LIST_PROJECT, 180, 80},
           {IDM_LIST_CONFIGURATION, 100, 60},
           {IDM_LIST_PLATFORM, 170, 60},
           {IDM_LIST_START, 400, 100}};

constexpr size_t kMenuLength = 120; ///< Characters of an entry; the rest is cut off.

bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return EqualNoCase(a.native(), b.native());
}

std::wstring Shortened(const std::wstring& text, size_t length)
{
    return text.size() <= length ? text : text.substr(0, length - 1) + L'\u2026';
}

/// For a menu, where a single ampersand would underline the next character, and a tab starts the column of the keys.
std::wstring EntryText(const std::wstring& text)
{
    std::wstring result;
    for (const wchar_t c : Shortened(text, kMenuLength)) {
        result.append(c == L'&' ? 2 : 1, c == L'\t' ? L' ' : c);
    }
    return result;
}

const Project* FindProject(const ProjectGroup& group, const std::filesystem::path& path)
{
    const auto found = std::ranges::find_if(group.projects, [&path](const Project& project) { return SamePath(project.path, path); });
    return found == group.projects.end() ? nullptr : &*found;
}

StartValues PresentValues(const Project& project)
{
    return ReadStartValues(project.start, *studio::Present());
}

} // namespace

/// The active one of the group, or the only one.
const Project* MainWindow::ActiveProject() const
{
    const ProjectGroup& group = tree_.Content();
    if (group.active < group.projects.size()) {
        return &group.projects[group.active];
    }
    return group.projects.size() == 1 ? &group.projects.front() : nullptr;
}

/// The one that the lists in the toolbar show and that Run and Build take: that of the selected node as long as
/// the project tree has the focus, otherwise the active one.
const Project* MainWindow::StartProject() const
{
    if (treeFocused_ && !view_.filesystem && !view_.searches) {
        if (const Project* project = tree_.SelectedProject()) {
            return project;
        }
    }
    return ActiveProject();
}

void MainWindow::FollowFocus()
{
    const HWND focus = GetFocus();
    if (!focus || focus == focus_ || !IsChild(hwnd_, focus)) { // another program or a dialog changes nothing
        return;
    }
    focus_ = focus;
    const bool tree = focus == tree_.Handle() || IsChild(filter_.Handle(), focus);
    if (tree != treeFocused_) {
        treeFocused_ = tree;
        UpdateRunCommands();
    }
}

void MainWindow::AddLists()
{
    for (const auto& list : kLists) {
        TBBUTTON button{};
        button.iBitmap   = I_IMAGENONE;
        button.idCommand = list.id;
        button.fsStyle   = BTNS_WHOLEDROPDOWN | BTNS_SHOWTEXT | BTNS_NOPREFIX;
        button.iString   = reinterpret_cast<INT_PTR>(L"");
        const LRESULT place = SendMessageW(toolbar_, TB_COMMANDTOINDEX, IDM_PROJECT_RUN, 0);
        SendMessageW(toolbar_, TB_INSERTBUTTONW, static_cast<WPARAM>(place), reinterpret_cast<LPARAM>(&button));
    }
    if (const auto tips = reinterpret_cast<HWND>(SendMessageW(toolbar_, TB_GETTOOLTIPS, 0, 0))) {
        SetWindowLongPtrW(tips, GWL_STYLE, GetWindowLongPtrW(tips, GWL_STYLE) | TTS_NOPREFIX); // parameters can have a "&"
        SendMessageW(tips, TTM_SETMAXTIPWIDTH, 0, Scale(600)); // for several lines
    }
}

/// The lists get what the buttons leave, up to their full width.
void MainWindow::LayoutLists()
{
    int buttons = 0;
    const auto count = static_cast<int>(SendMessageW(toolbar_, TB_BUTTONCOUNT, 0, 0));
    for (int i = 0; i < count; ++i) {
        TBBUTTON button{};
        RECT area{};
        SendMessageW(toolbar_, TB_GETBUTTON, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&button));
        if (std::ranges::none_of(kLists, [&button](const auto& list) { return list.id == button.idCommand; }) &&
            !(button.fsState & TBSTATE_HIDDEN) &&
            SendMessageW(toolbar_, TB_GETITEMRECT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&area))) {
            buttons += area.right - area.left;
        }
    }
    int full  = 0;
    int least = 0;
    for (const auto& list : kLists) {
        full += Scale(list.width);
        least += Scale(list.least);
    }
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int more = std::clamp<int>(client.right - buttons - Scale(8) - least, 0, full - least);
    for (const auto& list : kLists) {
        RECT area{};
        SendMessageW(toolbar_, TB_GETRECT, static_cast<WPARAM>(list.id), reinterpret_cast<LPARAM>(&area));
        const int width = Scale(list.least) + MulDiv(more, Scale(list.width) - Scale(list.least), full - least);
        if (area.right - area.left != width) {
            TBBUTTONINFOW info{};
            info.cbSize = sizeof(info);
            info.dwMask = TBIF_SIZE;
            info.cx     = static_cast<WORD>(width);
            SendMessageW(toolbar_, TB_SETBUTTONINFOW, static_cast<WPARAM>(list.id), reinterpret_cast<LPARAM>(&info));
        }
    }
}

void MainWindow::UpdateLists()
{
    const Project* project = StartProject();
    const bool readable    = project && project->error.empty();
    bool changed           = false;
    const auto show = [this, &changed](int id, std::wstring text, bool enabled) {
        std::wstring& shown = listTexts_[static_cast<size_t>(id - IDM_LIST_PROJECT)];
        if (text != shown) { // otherwise it would flicker
            TBBUTTONINFOW info{};
            info.cbSize  = sizeof(info);
            info.dwMask  = TBIF_TEXT;
            info.pszText = text.data();
            SendMessageW(toolbar_, TB_SETBUTTONINFOW, static_cast<WPARAM>(id), reinterpret_cast<LPARAM>(&info));
            shown   = std::move(text);
            changed = true;
        }
        SendMessageW(toolbar_, TB_ENABLEBUTTON, static_cast<WPARAM>(id), MAKELPARAM(enabled, 0));
    };
    show(IDM_LIST_PROJECT, project ? project->name : L"No active project", !tree_.Content().projects.empty());
    show(IDM_LIST_CONFIGURATION, readable ? project->activeConfiguration : std::wstring(),
         readable && !ConfigurationNames(*project).empty());
    show(IDM_LIST_PLATFORM, readable ? PlatformDisplayName(project->activePlatform) : std::wstring(),
         readable && !PlatformNames(*project).empty());
    std::wstring parameters = readable ? project->start.parameters.value : std::wstring();
    parameters.erase(0, std::min(parameters.find_first_not_of(L" \t"), parameters.size()));
    show(IDM_LIST_START, !parameters.empty() ? Shortened(parameters, 500) : readable ? L"No parameters" : L"",
         readable && project->start != StartOptions{});
    if (changed) { // a new text gives a button the width of the text, even if the same message has another one
        LayoutLists();
    }
    const bool changeable = readable && !PresentValues(*project).variables.empty();
    EnableMenuItem(GetMenu(hwnd_), IDM_PROJECT_START, MF_BYCOMMAND | (changeable ? MF_ENABLED : MF_GRAYED));
}

/// Empty for another button.
std::wstring MainWindow::ListTip(int id) const
{
    const Project* project = StartProject();
    switch (id) {
    case IDM_LIST_PROJECT:
        return project ? project->path.wstring() : L"Project";
    case IDM_LIST_CONFIGURATION:
        return L"Active configuration";
    case IDM_LIST_PLATFORM:
        return L"Active platform";
    case IDM_LIST_START: {
        std::wstring tip = L"Start parameters";
        if (project) {
            for (const auto& [name, option] : {std::pair{L"Parameters", &project->start.parameters},
                                               {L"Host application", &project->start.host},
                                               {L"Working directory", &project->start.folder}}) {
                if (!option->text.empty()) {
                    const std::wstring origin = option->variable.empty() ? std::wstring() : L" (" + option->variable + L")";
                    tip += std::format(L"\r\n{}{}: {}", name, origin, Shortened(option->value, 250));
                }
            }
        }
        return tip;
    }
    default:
        return {};
    }
}

/// Below its button. The focus stays where it is, so that the lists go on showing the same project.
void MainWindow::ShowList(int id)
{
    FinishEditing();
    if (id == IDM_LIST_START) {
        ReloadVariables();
    }
    const Project* project = StartProject();
    if (!project && id != IDM_LIST_PROJECT) {
        return;
    }
    const HMENU menu = CreatePopupMenu();
    int count = 0;
    const auto append = [&](const std::wstring& text, bool checked) {
        ++count;
        AppendMenuW(menu, MF_STRING, static_cast<UINT_PTR>(count), EntryText(text).c_str());
        if (checked) {
            CheckMenuRadioItem(menu, static_cast<UINT>(count), static_cast<UINT>(count), static_cast<UINT>(count), MF_BYCOMMAND);
        }
    };
    const auto choose = [&] {
        RECT button{};
        SendMessageW(toolbar_, TB_GETRECT, static_cast<WPARAM>(id), reinterpret_cast<LPARAM>(&button));
        MapWindowPoints(toolbar_, nullptr, reinterpret_cast<POINT*>(&button), 2);
        TPMPARAMS around{sizeof(around), button};
        const auto tips = reinterpret_cast<HWND>(SendMessageW(toolbar_, TB_GETTOOLTIPS, 0, 0));
        SendMessageW(tips, TTM_ACTIVATE, FALSE, 0); // it would lie on the menu
        const auto chosen = static_cast<int>(TrackPopupMenuEx(menu, TPM_LEFTBUTTON | TPM_VERTICAL | TPM_RETURNCMD | TPM_NONOTIFY,
                                                              button.left, button.bottom, hwnd_, &around));
        SendMessageW(tips, TTM_ACTIVATE, TRUE, 0);
        DestroyMenu(menu);
        return chosen;
    };
    const std::filesystem::path path = project ? project->path : std::filesystem::path(); // the content can change meanwhile

    if (id == IDM_LIST_PROJECT) {
        std::vector<const Project*> projects;
        for (const Project& other : tree_.Content().projects) {
            projects.push_back(&other);
        }
        if (view_.projectsByName) { // as in the tree
            std::ranges::stable_sort(projects, [](const Project* a, const Project* b) {
                return CompareStringOrdinal(a->name.c_str(), -1, b->name.c_str(), -1, TRUE) == CSTR_LESS_THAN;
            });
        }
        std::vector<std::filesystem::path> paths;
        for (const Project* other : projects) {
            append(other->name, other == project);
            paths.push_back(other->path);
        }
        if (const int chosen = choose(); chosen != kNoCommand) {
            const std::filesystem::path& file = paths[static_cast<size_t>(chosen - 1)];
            const bool follow = treeFocused_;
            ActivateProject(file);
            if (follow) { // the lists show the selected one
                tree_.Select(file, {});
            }
            UpdateRunCommands();
        }
    } else if (id == IDM_LIST_START) {
        const std::wstring name = project->path.filename().wstring();
        const StartValues present = PresentValues(*project);
        std::vector<StartValues> starts;
        if (present.variables.empty()) {
            append(project->start.parameters.value.empty() ? L"(no parameters)" : project->start.parameters.value, true);
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Set in the project itself, see Project > Options");
        } else {
            starts = LoadStarts(Settings::StartsFile(), path, present);
            if (std::ranges::find(starts, present) == starts.end()) {
                starts.insert(starts.begin(), present);
            }
            for (const StartValues& start : starts) {
                append(StartText(project->start, start, starts), start == present);
            }
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, static_cast<UINT_PTR>(count + 1), L"&Edit...");
        }
        const int chosen = choose();
        if (chosen > count) {
            EditStartParameters(path);
        } else if (chosen != kNoCommand && !starts.empty()) {
            ChangeStart(path, starts[static_cast<size_t>(chosen - 1)]);
        }
    } else {
        const bool platform = id == IDM_LIST_PLATFORM;
        std::vector<std::wstring> names;
        for (const std::wstring* name : platform ? PlatformNames(*project) : ConfigurationNames(*project)) {
            names.push_back(*name);
            append(platform ? PlatformDisplayName(*name) : *name,
                   EqualNoCase(*name, platform ? project->activePlatform : project->activeConfiguration));
        }
        const int chosen = choose();
        project = FindProject(tree_.Content(), path);
        if (chosen != kNoCommand && project) {
            const std::wstring& name = names[static_cast<size_t>(chosen - 1)];
            Activate({project}, platform ? nullptr : &name, platform ? &name : nullptr);
        }
    }
}

/// Returns false if it was the active one already, or if that cannot be written.
bool MainWindow::ActivateProject(const std::filesystem::path& path)
{
    const ProjectGroup& content = tree_.Content();
    const Project* active = ActiveProject();
    if (active && SamePath(active->path, path)) {
        return false;
    }
    if (content.kind == ProjectGroup::Kind::File) {
        const bool changed = Edit(ActiveProjectFile(content.path), std::nullopt,
                                  [&path](const std::string& text) { return ProjectEdit::SetActiveProject(text, path); });
        ShowActiveProject(); // also if another program has done it already
        if (changed) {
            SetStatus(path.filename().wstring() + L" is the active project now " +
                      (GetFocus() == tree_.Handle() ? L"(Ctrl+Z undoes it)" : L"(Ctrl+Z in the project tree undoes it)"));
        }
        return changed;
    }
    tree_.Update([&path](ProjectGroup& group) { // which exists in memory only
        const auto found = std::ranges::find_if(group.projects, [&path](const Project& project) { return SamePath(project.path, path); });
        group.active = found == group.projects.end() ? ProjectGroup::kNoActive : static_cast<size_t>(found - group.projects.begin());
        DescribeGroup(group);
    });
    UpdateState();
    SetStatus(path.filename().wstring() + L" is the active project now");
    return true;
}

/// Reads projects of the tree again, with what is not saved yet. Those with an error stay as they are.
MainWindow::ReadAgain MainWindow::ReadProjectsAgain(const std::vector<std::filesystem::path>& files)
{
    struct Change {
        std::filesystem::path path;
        std::string text;
        Project project;
        std::wstring error; ///< Of the text.
    };
    std::vector<Change> changes;
    for (const std::filesystem::path& file : files) {
        Change change{file};
        try {
            if (ReadSource(change.path, change.text)) {
                changes.push_back(std::move(change));
            }
        } catch (const xml::Error& problem) {
            change.error = problem.Message();
            changes.push_back(std::move(change));
        }
    }
    ParallelFor(changes.size(), {}, [&](size_t i) {
        Change& change = changes[i];
        if (change.error.empty()) {
            try {
                change.project = LoadProject(change.path, change.text,
                                             [this](const std::filesystem::path& file) { return edited_.Text(file); });
            } catch (const xml::Error& problem) { // the text has errors
                change.error = problem.Message();
            }
        }
    });
    ReadAgain result;
    const auto broken = std::ranges::find_if(changes, [](const Change& change) { return !change.error.empty(); });
    if (broken != changes.end()) {
        result.error = broken->path.filename().wstring() + L": " + broken->error;
    }
    std::erase_if(changes, [](const Change& change) { return !change.error.empty(); });
    result.count = changes.size();
    if (!changes.empty()) {
        tree_.Update([&](ProjectGroup& group) {
            for (Project& present : group.projects) {
                const auto change = std::ranges::find_if(
                    changes, [&present](const Change& other) { return SamePath(other.path, present.path); });
                if (change != changes.end()) {
                    present = std::move(change->project);
                }
            }
        });
        MarkModified();
        UpdateState();
    }
    return result;
}

/// Takes over what C++Builder or this program has changed in the registry, and keeps the values in the history of the
/// projects that are started with them.
void MainWindow::ReloadVariables()
{
    const std::shared_ptr<const studio::Variables> before = studio::Present();
    const std::vector<std::wstring> names = studio::Reload();
    if (names.empty()) {
        return;
    }
    const std::shared_ptr<const studio::Variables> now = studio::Present();
    FinishEditing();
    std::vector<std::filesystem::path> files;
    std::vector<StartChange> changes;
    for (const Project& project : tree_.Content().projects) {
        if (std::ranges::any_of(project.variables, [&names](const std::wstring& used) {
                return std::ranges::any_of(names, [&used](const std::wstring& name) { return EqualNoCase(name, used); });
            })) {
            files.push_back(project.path);
            StartChange change{project.path, ReadStartValues(project.start, *before), ReadStartValues(project.start, *now)};
            if (change.before != change.now) {
                changes.push_back(std::move(change));
            }
        }
    }
    if (files.empty()) {
        return;
    }
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    const std::wstring error = changes.empty() ? std::wstring() : AddStarts(Settings::StartsFile(), changes);
    ReadProjectsAgain(files);
    SetCursor(previous);
    if (!error.empty()) {
        SetStatus(L"Cannot keep the start parameters in " + Settings::StartsFile().wstring() + L": " + error);
    }
}

/// Writes the variables to the registry, so that C++Builder starts the project in the same way.
void MainWindow::ChangeStart(const std::filesystem::path& path, const StartValues& values)
{
    ReloadVariables(); // so that the history has what was there until now
    const Project* project = FindProject(tree_.Content(), path);
    if (!project) {
        return;
    }
    const StartValues present = PresentValues(*project);
    std::wstring error;
    bool changed = false;
    for (const auto& [name, value] : values.variables) {
        const std::wstring* own = present.Find(name);
        if (own && *own != value && error.empty()) {
            error   = studio::Write(name, value);
            changed = true;
        }
    }
    if (!changed) {
        return;
    }
    ReloadVariables(); // the ones before an error as well
    if (error.empty()) {
        project = FindProject(tree_.Content(), path);
        const std::wstring text = project ? StartText(project->start, values, {}) : std::wstring();
        SetStatus(path.filename().wstring() + L" starts with " + Shortened(text, 200));
    } else {
        MessageBoxW(hwnd_, (L"Cannot change the start parameters\n\n" + error).c_str(), kTitle, MB_OK | MB_ICONERROR);
    }
}

void MainWindow::EditStartParameters(const std::filesystem::path& path)
{
    ReloadVariables();
    const Project* project = FindProject(tree_.Content(), path);
    const StartValues present = project ? PresentValues(*project) : StartValues();
    if (present.variables.empty()) {
        return;
    }
    std::wstring others;
    size_t more = 0;
    for (const Project& other : tree_.Content().projects) {
        const StartValues its = PresentValues(other);
        if (&other != project && std::ranges::any_of(present.variables, [&its](const auto& variable) { return its.Find(variable.first); })) {
            if (others.size() < 100) {
                others += (others.empty() ? L"" : L", ") + other.name;
            } else {
                ++more;
            }
        }
    }
    std::wstring note = L"The values are environment variables of C++Builder.";
    if (!others.empty()) {
        note += L" Also used by " + others + (more ? std::format(L" and {} more.", more) : L".");
    }
    const StartOptions options = project->start;
    const std::vector<StartValues> history = LoadStarts(Settings::StartsFile(), path, present);
    const std::optional<StartEdit> edit = EditStart(hwnd_, path.filename().wstring(), options, present, history, note);
    if (!edit) {
        return;
    }
    if (!edit->removed.empty()) {
        if (const std::wstring error = RemoveStarts(Settings::StartsFile(), path, present, edit->removed); !error.empty()) {
            MessageBoxW(hwnd_, (L"Cannot change the history\n\n" + error).c_str(), kTitle, MB_OK | MB_ICONERROR);
        }
    }
    ChangeStart(path, edit->values);
}
