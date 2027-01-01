// From name to name in the C++ files: to the definition, to the declaration and between header and source.

#include "MainWindow.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <memory>
#include <utility>

#include "BdsLib.h"
#include "FindSymbolDialog.h"
#include "NamePattern.h"
#include "TextFile.h"

namespace {

constexpr size_t kMenuLength = 120; ///< Characters of an entry; the rest is cut off.

bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return EqualNoCase(a.native(), b.native());
}

/// How many of SystemFolders(), behind the first one, have the headers of the units.
constexpr size_t kUnitFolders = 3;

/// The headers that the compiler finds without being told, for all platforms.
std::vector<std::filesystem::path> SystemFolders()
{
    if (BdsLibFolder().empty()) {
        return {};
    }
    const std::filesystem::path include = BdsLibFolder().parent_path() / L"include";
    std::vector<std::filesystem::path> folders{include};
    for (const wchar_t* name :
         {L"windows\\rtl", L"windows\\vcl", L"windows\\fmx", L"windows\\crtl", L"windows\\sdk", L"dinkumware64"}) {
        folders.push_back(include / name);
    }
    return folders;
}

bool IsHeader(const std::filesystem::path& path)
{
    const std::wstring extension = path.extension().wstring();
    return EqualNoCase(extension, L".h") || EqualNoCase(extension, L".hpp");
}

} // namespace

/// After the projects have changed. Their files are read in the background.
void MainWindow::UpdateSymbolProjects()
{
    symbols::Sources sources;
    sources.systemFolders = SystemFolders();
    symbolFiles_.clear();
    for (const Project& project : tree_.Content().projects) {
        symbols::Sources::Project& source = sources.projects.emplace_back();
        source.includeFolders.assign(project.includeFolders.begin(), project.includeFolders.end());
        const auto add = [&](const SourceFile& file) {
            if (std::filesystem::path path(file.path); symbols::IsCppFile(path)) {
                symbolFiles_.insert(symbols::KeyOf(path));
                source.files.push_back(std::move(path));
            }
        };
        for (const SourceFile& file : project.files) {
            add(file);
            std::ranges::for_each(file.members, add);
        }
    }
    symbolSources_ = std::move(sources);
    UpdateSymbolSources();
}

/// The projects, and the open files that belong to none of them.
void MainWindow::UpdateSymbolSources()
{
    symbols::Sources sources = symbolSources_;
    symbols::Sources::Project loose;
    const std::shared_ptr<const symbols::Snapshot> snapshot = symbols_.Get();
    for (const Document& document : documents_.All()) {
        const symbols::Snapshot::File* known = snapshot->FindFile(document.path); // such as a header of C++Builder
        if (document.problem.empty() && symbols::IsCppFile(document.path) &&
            !symbolFiles_.contains(symbols::KeyOf(document.path)) && (!known || !known->projects.empty())) {
            loose.files.push_back(document.path);
        }
    }
    if (!loose.files.empty()) {
        std::ranges::sort(loose.files);
        for (const symbols::Sources::Project& project : sources.projects) { // it may still use their headers
            for (const std::filesystem::path& folder : project.includeFolders) {
                if (std::ranges::find(loose.includeFolders, folder) == loose.includeFolders.end()) {
                    loose.includeFolders.push_back(folder);
                }
            }
        }
        sources.projects.push_back(std::move(loose));
    }
    // The units of C++Builder, then what the projects can include besides them
    std::vector<symbols::HeaderCatalog::Folder> folders;
    std::unordered_set<std::wstring> known;
    for (size_t i = 1; i < sources.systemFolders.size() && i <= kUnitFolders; ++i) {
        folders.push_back({sources.systemFolders[i], true});
    }
    const std::wstring system = sources.systemFolders.empty() ? std::wstring() : symbols::KeyOf(sources.systemFolders.front());
    const auto add = [&](const std::filesystem::path& folder) {
        const std::wstring key = symbols::KeyOf(folder);
        if ((system.empty() || (key != system && !key.starts_with(system + L'\\'))) && known.insert(key).second) {
            folders.push_back({folder, false});
        }
    };
    for (const symbols::Sources::Project& project : sources.projects) {
        std::ranges::for_each(project.includeFolders, add);
        for (const std::filesystem::path& file : project.files) { // a header beside it is found as well
            add(file.parent_path());
        }
    }
    headers_.Update(std::move(folders));
    symbols_.Update(std::move(sources));
}

/// What could be included for the name at a place in the text.
symbols::MissingHeaders MainWindow::MissingHeadersAt(const FileView& view, size_t position) const
{
    const std::filesystem::path path = view.Path();
    const auto lists = [&path](const symbols::Sources::Project& project) {
        return std::ranges::any_of(project.files, [&path](const std::filesystem::path& file) { return SamePath(file, path); });
    };
    const bool loose = std::ranges::none_of(symbolSources_.projects, lists); // such a file may use the headers of all projects
    std::vector<std::filesystem::path> folders;
    for (const symbols::Sources::Project& project : symbolSources_.projects) {
        if (loose || lists(project)) {
            folders.insert(folders.end(), project.includeFolders.begin(), project.includeFolders.end());
        }
    }
    const bool reading = symbols_.Busy() || headers_.Busy(); // before the two are asked
    symbols::MissingHeaders missing =
        symbols::FindMissingHeaders(*symbols_.Get(), UnsavedSymbols(path), headers_.Get(), folders,
                                    symbolSources_.systemFolders, path, view.Text(), position);
    if (!reading) {
        missing.unknown.clear(); // nothing more will come
    }
    return missing;
}

/// Of the changed files. This is needed with every letter that is typed, so they are read only once.
symbols::Unsaved MainWindow::UnsavedSymbols(const std::filesystem::path& except) const
{
    symbols::Unsaved unsaved;
    decltype(parsed_) parsed;
    for (const std::filesystem::path& path : edited_.Modified()) {
        if (const std::string* bytes = edited_.Text(path);
            bytes && symbols::IsCppFile(path) && !SamePath(path, except)) {
            const size_t hash = std::hash<std::string>()(*bytes);
            const auto known  = parsed_.find(path.native());
            const auto file   = known != parsed_.end() && known->second.first == hash
                                    ? known->second.second
                                    : symbols::Parse(path, DecodeTextFile(path, *bytes).text);
            parsed.emplace(path.native(), std::pair(hash, file));
            unsaved.push_back(file);
        }
    }
    parsed_ = std::move(parsed);
    return unsaved;
}

/// For what helps with typing in this editor.
FileView::Knowledge MainWindow::KnowledgeFor(const Editor& editor)
{
    const FileView& view = editor.file;
    FileView::Knowledge knowledge;
    knowledge.complete = [this, &view](size_t position, bool asked) {
        return symbols::Complete(*symbols_.Get(), UnsavedSymbols(view.Path()), view.Path(), view.Text(), position, asked);
    };
    knowledge.call = [this, &view](size_t position) {
        return symbols::CallAt(*symbols_.Get(), UnsavedSymbols(view.Path()), view.Path(), view.Text(), position);
    };
    knowledge.meaning = [this, &view](size_t position) {
        return symbols::MeaningAt(*symbols_.Get(), UnsavedSymbols(view.Path()), view.Path(), view.Text(), position);
    };
    knowledge.missing = [this, &view](size_t position) { return MissingHeadersAt(view, position); };
    knowledge.describe = [this, &view](const std::filesystem::path& path, size_t at, const std::string& name) {
        if (SamePath(path, view.Path())) {
            return symbols::DescriptionAt(view.Text(), at, name);
        }
        std::string bytes;
        return OnReadForm(path, bytes) ? symbols::DescriptionAt(DecodeTextFile(path, bytes).text, at, name) : symbols::Description();
    };
    knowledge.reading = [this] { return symbols_.Busy(); };
    knowledge.header = [this, &view]() -> std::pair<std::string, std::string> {
        const std::optional<std::filesystem::path> other = symbols::OtherFile(*symbols_.Get(), view.Path());
        std::string bytes;
        if (!other || !IsHeader(*other) || !OnReadForm(*other, bytes)) {
            return {};
        }
        return {ToUtf8(other->filename().wstring()), DecodeTextFile(*other, bytes).text};
    };
    return knowledge;
}

/// Asks for a symbol of the open projects and goes there.
void MainWindow::FindSymbol()
{
    FinishEditing();
    CommitText();
    // A selected name is what to look for.
    std::wstring text = !Designing() && editor_->file.HasText() ? editor_->file.SelectedText() : std::wstring();
    if (text.size() > 200 || text.find_first_of(L" \t\r\n") != std::wstring::npos) {
        text.clear();
    }
    const SymbolOptions before = view_.symbols;
    bool references = false;
    const std::optional<symbols::Target> target =
        ShowFindSymbol(hwnd_, symbols_, UnsavedSymbols(), text, view_.symbols, references);
    if (view_.symbols != before) {
        SaveView();
    }
    if (target && references) {
        if (std::string bytes; OnReadForm(target->path, bytes)) {
            symbols::Unsaved unsaved = UnsavedSymbols();
            symbols::Subject subject = symbols::SubjectOf(*symbols_.Get(), unsaved, *target, DecodeTextFile(target->path, bytes).text);
            SearchReferences(std::move(subject), std::move(unsaved));
        }
    } else if (target) {
        GoToTarget(*target);
    }
}

// --- References ---

/// Lists where the symbol at the caret is used.
void MainWindow::FindReferences()
{
    if (Designing() || !editor_->file.HasText() || !symbols::IsCppFile(editor_->file.Path())) {
        return;
    }
    ShowUsualStatus();
    CommitText();
    symbols::Unsaved unsaved = UnsavedSymbols();
    symbols::Subject subject = symbols::SubjectAt(*symbols_.Get(), unsaved, editor_->file.Path(), editor_->file.Text(), editor_->file.CaretPosition());
    if (subject.word.empty()) {
        SetStatus(L"There is no name at the caret");
        return;
    }
    SearchReferences(std::move(subject), std::move(unsaved));
}

/// What to search for the references: the files of all projects and the headers that these include, but not those of
/// C++Builder.
ReferenceSearch::Job MainWindow::ReferenceJob(symbols::Subject subject, symbols::Unsaved unsaved) const
{
    ReferenceSearch::Job job;
    job.snapshot = symbols_.Get();
    std::unordered_set<std::wstring> known;
    const auto add = [&](const std::filesystem::path& path, const std::wstring& project) {
        if ((symbols::IsCppFile(path) || symbols::IsFormFile(path)) && known.insert(symbols::KeyOf(path)).second) {
            job.files.push_back({path, project, {}});
        }
    };
    if (subject.local) {
        const std::filesystem::path& file = subject.files.front();
        add(file, ProjectName(file, {}));
    } else {
        for (const Project& project : tree_.Content().projects) {
            for (const SourceFile& file : project.files) {
                add(file.path, project.name);
                for (const SourceFile& member : file.members) {
                    add(member.path, project.name);
                }
            }
        }
        std::vector<std::filesystem::path> others = subject.files; // also a header of C++Builder, if it is declared there
        std::vector<std::wstring> system;
        for (const std::filesystem::path& folder : symbolSources_.systemFolders) {
            system.push_back(symbols::KeyOf(folder) + L'\\');
        }
        for (const auto& [key, file] : job.snapshot->Files()) {
            if (file.symbols &&
                std::ranges::none_of(system, [&key](const std::wstring& folder) { return key.starts_with(folder); })) {
                others.push_back(file.symbols->path);
            }
        }
        for (const auto& file : unsaved) {
            others.push_back(file->path);
        }
        std::ranges::sort(others);
        for (const std::filesystem::path& file : others) {
            add(file, {});
        }
    }
    for (const std::filesystem::path& path : edited_.Modified()) {
        if (const std::string* bytes = edited_.Text(path)) {
            job.texts.emplace(symbols::KeyOf(path), DecodeTextFile(path, *bytes).text);
        }
    }
    job.unsaved = std::move(unsaved);
    job.subject = std::move(subject);
    return job;
}

/// @param again  What is shown stays until the result is there, and so does the focus.
void MainWindow::SearchReferences(symbols::Subject subject, symbols::Unsaved unsaved, bool again)
{
    if (subject.word.empty()) {
        SetStatus(L"The symbol is not there any more");
        return;
    }
    KillTimer(hwnd_, kReferencesTimer);
    referencesComplete_ = !symbols_.Busy(); // before the snapshot is taken, which may be the last but one otherwise
    ReferenceSearch::Job job = ReferenceJob(std::move(subject), std::move(unsaved));
    referencesView_.ShowSearching(job.subject, again);
    if (!again) {
        ShowReferences(true);
        FocusPanel(Panel::References);
    }
    referenceSearch_.Start(std::move(job), hwnd_, kReferencesMessage);
}

/// For the same symbol, after files have changed or the index has read more of them.
void MainWindow::SearchReferencesAgain()
{
    CommitText();
    symbols::Unsaved unsaved = UnsavedSymbols();
    symbols::Subject subject;
    if (std::string bytes; OnReadForm(referencesView_.Subject().from, bytes)) {
        subject = symbols::Again(*symbols_.Get(), unsaved, referencesView_.Subject(), DecodeTextFile(referencesView_.Subject().from, bytes).text);
    }
    SearchReferences(std::move(subject), std::move(unsaved), true);
}

void MainWindow::OnReferencesFound(WPARAM run)
{
    if (std::vector<ReferenceSearch::File> files; referenceSearch_.Take(run, files)) {
        referencesView_.Show(std::move(files), referencesComplete_);
        if (!referencesComplete_) {
            SetTimer(hwnd_, kReferencesTimer, kReferencesInterval, nullptr);
        }
    }
}

/// Completes a list that was made before all files were read.
void MainWindow::CompleteReferences()
{
    if (symbols_.Busy() && references_) {
        return;
    }
    KillTimer(hwnd_, kReferencesTimer);
    if (references_ && !referencesComplete_ && !referenceSearch_.Running()) {
        SearchReferencesAgain();
    }
}

void MainWindow::GoToReference()
{
    const std::optional<ReferencesView::Selection> selected = referencesView_.Selected();
    if (!selected) {
        return;
    }
    // The file may have changed since the search.
    CommitText();
    TextPosition position = selected->reference->position;
    if (std::string bytes; OnReadForm(selected->path, bytes)) {
        position = symbols::PlaceIn(DecodeTextFile(selected->path, bytes).text, referencesView_.Subject(), *selected->reference);
    }
    GoFrom(selected->path, position, false);
}

/// What Ctrl+click underlines, see FileView::FindOperator.
std::optional<std::pair<size_t, size_t>> MainWindow::OperatorAt(size_t position) const
{
    if (!symbols::IsCppFile(editor_->file.Path())) {
        return std::nullopt;
    }
    const symbols::Found found =
        symbols::Find(*symbols_.Get(), UnsavedSymbols(editor_->file.Path()), editor_->file.Path(), editor_->file.Text(), position, true);
    const bool any = found.end > found.begin && !found.targets.empty();
    return any ? std::optional(std::pair(found.begin, found.end)) : std::nullopt;
}

/// From the name or the operator at the caret to its definition, or from there to the declaration and back.
///
/// @param exact  See symbols::Find().
void MainWindow::GoToSymbol(bool exact)
{
    if (Designing() || !editor_->file.HasText() || !symbols::IsCppFile(editor_->file.Path())) {
        return;
    }
    ShowUsualStatus(); // not what was said about another name
    CommitText();
    const symbols::Found found =
        symbols::Find(*symbols_.Get(), UnsavedSymbols(editor_->file.Path()), editor_->file.Path(), editor_->file.Text(), editor_->file.CaretPosition(), exact);
    if (!found.targets.empty()) {
        if (const std::optional<symbols::Target> target = ChooseTarget(found.targets)) {
            GoToTarget(*target);
        }
        return;
    }
    if (!found.include.empty()) { // the index may not be there yet, or the file is not in it
        if (const auto path = OnFindHeader(editor_->file.Path(), FromUtf8(found.include))) {
            GoFrom(*path, std::nullopt, false);
            return;
        }
    }
    SetStatus(NoTargetText(found));
}

std::wstring MainWindow::NoTargetText(const symbols::Found& found) const
{
    if (found.word.empty() && found.include.empty()) {
        return L"There is no name at the caret";
    }
    const std::wstring name = FromUtf8(found.include.empty() ? found.word : found.include);
    if (symbols_.Busy()) {
        return L"Cannot find " + name + L" yet, as the files are still being read";
    }
    if (found.here) {
        return name + (found.definition ? L" is defined here and has no other declaration"
                                        : L" is only declared here, and there is no definition in the open projects");
    }
    return L"Cannot find " + name + (found.include.empty() ? L" in the open projects and their headers" : L"");
}

/// Asks if there are several.
std::optional<symbols::Target> MainWindow::ChooseTarget(const std::vector<symbols::Target>& targets)
{
    if (targets.size() == 1) {
        return targets.front();
    }
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < targets.size(); ++i) {
        const symbols::Target& target = targets[i];
        std::wstring label = FromUtf8(target.label);
        if (label.size() > kMenuLength) {
            label = label.substr(0, kMenuLength) + L"...";
        }
        std::wstring place = std::format(L"{}:{}", target.path.filename().wstring(), target.position.line + 1);
        if (std::ranges::count_if(targets, [&target](const symbols::Target& other) {
                return EqualNoCase(other.path.filename().native(), target.path.filename().native()) &&
                       !SamePath(other.path, target.path);
            }) > 0) {
            place += L" (" + target.path.parent_path().filename().wstring() + L")";
        }
        std::wstring text;
        for (const wchar_t c : label + L"\t" + place) {
            text += c == L'&' ? L"&&" : std::wstring(1, c);
        }
        if (i < 9) {
            text = std::format(L"&{}  ", i + 1) + text;
        }
        AppendMenuW(menu, MF_STRING, i + 1, text.c_str());
    }
    const POINT point = editor_->file.MenuPoint();
    const auto chosen = static_cast<size_t>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, point.x, point.y, 0, hwnd_, nullptr));
    DestroyMenu(menu);
    return chosen == 0 ? std::nullopt : std::optional(targets[chosen - 1]);
}

void MainWindow::GoToTarget(const symbols::Target& target)
{
    // The file may have changed since it was read for the index.
    TextPosition position = target.position;
    std::string bytes;
    if (SamePath(target.path, editor_->file.Path())) {
        position = symbols::PlaceIn(*symbols::Parse(target.path, editor_->file.Text()), target);
    } else if (OnReadForm(target.path, bytes)) {
        position = symbols::PlaceIn(*symbols::Parse(target.path, DecodeTextFile(target.path, bytes).text), target);
    }
    GoFrom(target.path, position, false);
}

/// To the source of a header or of a form, and from a source to its header.
void MainWindow::GoToOtherFile()
{
    const std::filesystem::path file = editor_->file.Path();
    if (file.empty()) {
        return;
    }
    ShowUsualStatus();
    if (const std::optional<std::filesystem::path> other = symbols::OtherFile(*symbols_.Get(), file)) {
        GoFrom(*other, std::nullopt, true);
        return;
    }
    SetStatus(L"There is no header or source that belongs to " + file.filename().wstring() +
              (symbols_.Busy() ? L", or it has not been read yet" : L""));
}

/// From a form to its source, and from a source or a header to its form, as in C++Builder. The form is shown as it was
/// the last time, in the designer or as text.
void MainWindow::GoToForm()
{
    const std::filesystem::path file = editor_->file.Path();
    if (file.empty()) {
        return;
    }
    if (FormShown()) {
        GoToOtherFile();
        return;
    }
    ShowUsualStatus();
    // The header can be in another folder than the source and the form.
    for (const std::optional<std::filesystem::path>& unit : {std::optional(file), symbols::OtherFile(*symbols_.Get(), file)}) {
        if (!unit) {
            continue;
        }
        std::filesystem::path form = *unit;
        form.replace_extension(L".dfm");
        if (std::string bytes; OnReadForm(form, bytes)) {
            GoFrom(form, std::nullopt, true);
            return;
        }
    }
    SetStatus(L"There is no form that belongs to " + file.filename().wstring());
}

/// From the file that is shown to another one, on the same page.
///
/// @param position  Without it the file is where the user has left it.
/// @param keep      Whether the file stays open when another one is selected.
void MainWindow::GoFrom(const std::filesystem::path& file, std::optional<TextPosition> position, bool keep, bool focus)
{
    FinishEditing();
    RecordPlace(); // for the way back
    Place place;
    place.file = file;
    if (const Document* document = documents_.Active()) {
        place.project    = document->filesystem ? std::filesystem::path() : document->project;
        place.filesystem = document->filesystem;
    }
    place.position = position;
    if (position && symbols::IsFormFile(file)) {
        place.designer = false; // the place is in the text
    }
    GoTo(place, focus, keep);
}
