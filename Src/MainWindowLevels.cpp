// The commands for the configurations, the platforms and the option sets of a project.

#include "MainWindow.h"

#include <algorithm>
#include <cwchar>
#include <system_error>

#include "FolderDialog.h"
#include "OptionSetDialog.h"
#include "PlatformDialog.h"
#include "ProjectEdit.h"
#include "Xml.h"

namespace {

constexpr wchar_t kTitle[] = L"CbprojEditor";
constexpr wchar_t kBase[]  = L"Base"; // all others derive from it

bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return EqualNoCase(a.native(), b.native());
}

std::wstring ConfigurationText(const std::wstring& configuration)
{
    return configuration == kBase ? std::wstring(L"All Configurations") : configuration;
}

/// Why a new configuration cannot have the name; empty if it can. MSBuild compares it in conditions, and it is the name of
/// a folder.
std::wstring NameProblem(const Project& project, const std::wstring& name)
{
    if (std::ranges::any_of(name, [](wchar_t c) { return c < L' ' || std::wcschr(L"'\"$%@;*?<>|\\/:&=", c) != nullptr; }) ||
        name.ends_with(L'.')) {
        return L"This is no valid name for a configuration.";
    }
    if (EqualNoCase(name, kBase) || FindName(ConfigurationNames(project), name)) {
        return L"The project has a configuration of this name already.";
    }
    return {};
}

} // namespace

/// The configuration that the commands are for: the selected one, or "Base" on the node above all of them. Empty if there
/// is none, also for those of a whole group.
std::wstring MainWindow::ChosenConfiguration() const
{
    const Project* project = view_.filesystem ? nullptr : tree_.SelectedProject();
    if (!project || !project->error.empty()) {
        return {};
    }
    const std::wstring* configuration = tree_.SelectedConfiguration();
    return configuration ? *configuration : tree_.ConfigurationsNodeSelected() ? std::wstring(kBase) : std::wstring();
}

void MainWindow::AddConfiguration()
{
    const std::wstring parent = ChosenConfiguration();
    if (parent.empty()) {
        return;
    }
    const Project* project = tree_.SelectedProject();
    const std::filesystem::path path = project->path;
    const std::wstring title = L"New Configuration" + (parent == kBase ? std::wstring() : L" Derived from " + parent);
    const std::optional<std::wstring> name = AskForFolder(
        hwnd_, title, {}, [known = *project](const std::wstring& text) { return NameProblem(known, text); });
    project = tree_.SelectedProject(); // the content may be another one after the dialog
    if (!name || !project || !SamePath(project->path, path)) {
        return;
    }
    if (Edit(path, project->hash, [&](const std::string& text) {
            return ProjectEdit::AddConfiguration(text, path, parent, *name,
                                                 [this](const std::filesystem::path& file) { return edited_.Text(file); });
        })) {
        ShowEdited(path);
        tree_.SelectConfiguration(*name);
        SetStatus(L"Added the configuration " + *name + L" to " + path.filename().wstring() + L" (Ctrl+Z undoes it)");
    }
}

/// Makes an empty option set, which the configuration imports. Like all changes it is not on the disk before it is saved.
void MainWindow::AddOptionSet()
{
    const std::wstring configuration = ChosenConfiguration();
    if (configuration.empty()) {
        return;
    }
    const std::filesystem::path path = tree_.SelectedProject()->path;
    const std::filesystem::path folder = path.parent_path();
    const std::wstring name = configuration == kBase ? path.stem().wstring() : configuration;
    const auto file = AskForNewOptionSet(hwnd_, ConfigurationText(configuration), folder, name + L".optset");
    const Project* project = tree_.SelectedProject(); // the content may be another one after the dialog
    if (!file || !project || !SamePath(project->path, path)) {
        return;
    }
    std::error_code error;
    if (std::filesystem::exists(*file, error) || edited_.Modified(*file)) {
        MessageBoxW(hwnd_, (file->wstring() + L" exists already.\n\nUse Apply Option Set for it.").c_str(), kTitle,
                    MB_OK | MB_ICONINFORMATION);
        return;
    }
    const std::string content = ProjectEdit::NewOptionSet();
    if (Edit(path, project->hash, [&](const std::string& text) {
            return ProjectEdit::ReferenceOptionSet(text, path, configuration, *file, content,
                                                   [this](const std::filesystem::path& other) { return edited_.Text(other); });
        }, [&] { return std::vector<EditedFiles::Edit>{{*file, std::nullopt, content}}; })) {
        ShowEdited(path);
        tree_.Select(path, *file);
        SetStatus(file->filename().wstring() + L" applies to " + ConfigurationText(configuration) +
                  L" now (Ctrl+Z undoes it). Project > Add Property adds options.");
    }
}

void MainWindow::ApplyOptionSet()
{
    const std::wstring configuration = ChosenConfiguration();
    if (configuration.empty()) {
        return;
    }
    const std::filesystem::path path = tree_.SelectedProject()->path;
    const std::wstring where = ConfigurationText(configuration);
    const auto choice = AskForOptionSet(hwnd_, where, path.parent_path());
    const Project* project = tree_.SelectedProject(); // the content may be another one after the dialog
    if (!choice || !project || !SamePath(project->path, path)) {
        return;
    }
    const std::wstring name = choice->file.filename().wstring();
    bool present = false;
    const bool changed = Edit(path, project->hash, [&](const std::string& text) {
        const auto unsaved = [this](const std::filesystem::path& file) { return edited_.Text(file); };
        std::string content;
        if (!ReadSource(choice->file, content)) {
            throw xml::Error(choice->file.wstring() + L" cannot be read.");
        }
        std::string result =
            choice->mode == OptionSetMode::Reference
                ? ProjectEdit::ReferenceOptionSet(text, path, configuration, choice->file, content, unsaved)
                : ProjectEdit::CopyOptionSet(text, path, configuration, content, choice->mode == OptionSetMode::Replace, unsaved);
        present = result == text;
        return result;
    });
    if (changed) {
        ShowEdited(path);
        if (choice->mode == OptionSetMode::Reference) {
            tree_.Select(path, choice->file);
        }
        SetStatus((choice->mode == OptionSetMode::Reference ? name + L" applies to " : L"Copied the values of " + name + L" to ") +
                  where + L" (Ctrl+Z undoes it)");
    } else if (present) {
        SetStatus(where + (choice->mode == OptionSetMode::Reference ? L" refers to " + name + L" already"
                                                                    : L" has all values of " + name + L" already"));
    }
}

bool MainWindow::CanAddPlatform() const
{
    return !view_.filesystem && tree_.PlatformsNodeSelected() && tree_.SelectedProject()->error.empty() &&
           !ProjectEdit::PlatformsToAdd(*tree_.SelectedProject()).empty();
}

void MainWindow::AddPlatform()
{
    if (!CanAddPlatform()) {
        return;
    }
    const std::filesystem::path path = tree_.SelectedProject()->path;
    const auto choice = AskForPlatform(hwnd_, ProjectEdit::PlatformsToAdd(*tree_.SelectedProject()));
    const Project* project = tree_.SelectedProject(); // the content may be another one after the dialog
    if (!choice || !project || !SamePath(project->path, path)) {
        return;
    }
    const std::wstring before = project->activePlatform;
    if (!Edit(path, project->hash, [&](const std::string& text) {
            return ProjectEdit::AddPlatform(text, path, choice->platform,
                                            [this](const std::filesystem::path& file) { return edited_.Text(file); });
        })) {
        return;
    }
    ShowEdited(path);
    tree_.SelectPlatform(choice->platform);
    // The platform can be active at once if it was chosen before it was deleted, or before adding it was undone.
    const std::wstring& wanted = choice->activate ? choice->platform : before;
    if (project = tree_.SelectedProject();
        project && !EqualNoCase(project->activePlatform, wanted) && FindName(PlatformNames(*project), wanted)) {
        Activate({project}, nullptr, &wanted);
    }
    SetStatus(L"Added the platform " + PlatformDisplayName(choice->platform) + L" to " + path.filename().wstring() +
              L" (Ctrl+Z undoes it)");
}

/// A project keeps at least one.
bool MainWindow::CanDeletePlatform() const
{
    const Project* project = view_.filesystem ? nullptr : tree_.SelectedProject();
    return project && project->error.empty() && tree_.SelectedPlatform() && project->platforms.size() > 1;
}

void MainWindow::DeletePlatform()
{
    if (!CanDeletePlatform()) {
        return;
    }
    const std::filesystem::path path = tree_.SelectedProject()->path;
    const std::wstring platform = *tree_.SelectedPlatform();
    const std::wstring name = PlatformDisplayName(platform);
    const std::wstring question =
        L"Remove platform \"" + name + L"\" from this project?\nAll settings for this platform will be lost.";
    if (MessageBoxW(hwnd_, question.c_str(), kTitle, MB_YESNO | MB_ICONQUESTION) != IDYES) {
        return;
    }
    const Project* project = tree_.SelectedProject(); // the content may be another one after the question
    if (!project || !SamePath(project->path, path)) {
        return;
    }
    if (Edit(path, project->hash, [&](const std::string& text) { return ProjectEdit::RemovePlatform(text, platform); })) {
        ShowEdited(path);
        SetStatus(L"The platform " + name + L" is removed from " + path.filename().wstring() + L" (Ctrl+Z undoes it)");
    }
}
