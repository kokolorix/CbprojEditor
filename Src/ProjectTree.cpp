#include "ProjectTree.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <numeric>
#include <string_view>
#include <utility>

#include "Theme.h"
#include "TreeText.h"

namespace {

constexpr wchar_t kModified[] = L" *";
constexpr wchar_t kConfigurations[] = L"Configurations"; // the identities of the nodes above all of them
constexpr wchar_t kPlatforms[]      = L"Platforms";
constexpr size_t kMaxMatches = 2000; // that a filter shows; nobody looks through more

std::wstring WithActive(const wchar_t* text, const std::wstring& active)
{
    return active.empty() ? std::wstring(text) : std::wstring(text) + L" (" + active + L")";
}

/// Stops the control from repainting for every single item.
class RedrawLock {
public:
    explicit RedrawLock(HWND hwnd) : hwnd_(hwnd) { SendMessageW(hwnd_, WM_SETREDRAW, FALSE, 0); }
    ~RedrawLock()
    {
        SendMessageW(hwnd_, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(hwnd_, nullptr, TRUE);
    }
    RedrawLock(const RedrawLock&) = delete;
    RedrawLock& operator=(const RedrawLock&) = delete;

private:
    HWND hwnd_;
};

} // namespace

Icon FileIcon(const std::wstring& path)
{
    struct Entry {
        const wchar_t* extension;
        Icon icon;
    };
    static constexpr Entry entries[]{
        {L".cpp", Icon::Cpp},  {L".cc", Icon::Cpp},     {L".cxx", Icon::Cpp},    {L".c", Icon::Cpp},
        {L".h", Icon::Header}, {L".hpp", Icon::Header}, {L".hxx", Icon::Header}, {L".hh", Icon::Header},
        {L".dfm", Icon::Form}, {L".fmx", Icon::Form},   {L".pas", Icon::Pascal},
    };
    const std::wstring extension = std::filesystem::path(path).extension().wstring();
    for (const Entry& entry : entries) {
        if (EqualNoCase(extension, entry.extension)) {
            return entry.icon;
        }
    }
    return Icon::File;
}

bool ProjectTree::Create(HWND parent, int id)
{
    tree_ = CreateWindowExW(0, WC_TREEVIEWW, L"Projects",
                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT |
                                TVS_SHOWSELALWAYS | TVS_FULLROWSELECT | TVS_INFOTIP,
                            0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                            GetModuleHandleW(nullptr), nullptr);
    if (!tree_) {
        return false;
    }
    TreeView_SetExtendedStyle(tree_, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    SetWindowSubclass(tree_, TreeProc, 0, reinterpret_cast<DWORD_PTR>(this));
    return true;
}

LRESULT CALLBACK ProjectTree::TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<ProjectTree*>(data);
    if (msg == WM_SETFOCUS) { // see GettingFocus()
        self.gettingFocus_   = true;
        const LRESULT result = DefSubclassProc(hwnd, msg, wParam, lParam);
        self.gettingFocus_   = false;
        return result;
    }
    if (msg == WM_KEYDOWN && wParam >= VK_PRIOR && wParam <= VK_DOWN && !TreeView_GetSelection(hwnd)) { // the arrows etc.
        if (const HTREEITEM first = TreeView_GetRoot(hwnd)) {
            TreeView_SelectItem(hwnd, first);
        }
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, TreeProc, 0);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

// --- What the nodes show ---

ProjectTree::Node ProjectTree::MakeNode(std::wstring text, Icon icon, std::wstring tip,
                                        const std::vector<PropertySection>* sections)
{
    Node node;
    node.text     = std::move(text);
    node.icon     = icon;
    node.tip      = std::move(tip);
    node.sections = sections;
    return node;
}

std::vector<ProjectTree::Node> ProjectTree::MakeOptionSets(const std::vector<OptionSet>& optionSets)
{
    std::vector<Node> nodes;
    for (const OptionSet& set : optionSets) {
        const std::wstring path = set.path.wstring();
        Node& node = nodes.emplace_back(MakeNode(set.modified ? set.name + kModified : set.name, set.error.empty() ? Icon::OptionSet : Icon::ProjectError,
                                                 set.error.empty() ? path : path + L"\r\n" + set.error, &set.sections));
        node.file      = &set.path.native();
        node.searched  = true;
        node.optionSet = &set;
    }
    return nodes;
}

std::vector<ProjectTree::Node> ProjectTree::MakeConfigurations(const std::vector<BuildConfiguration>& configurations,
                                                               const std::wstring& active)
{
    std::vector<Node> nodes;
    for (const BuildConfiguration& configuration : configurations) {
        Node& node    = nodes.emplace_back(
            MakeNode(configuration.name, Icon::Configuration, {}, &configuration.sections));
        node.bold     = EqualNoCase(configuration.name, active);
        node.configuration = &configuration.name;
        node.children = MakeOptionSets(configuration.optionSets);
        std::ranges::move(MakeConfigurations(configuration.children, active), std::back_inserter(node.children));
    }
    return nodes;
}

ProjectTree::Node ProjectTree::MakeFile(const SourceFile& file)
{
    Node node = MakeNode(file.modified ? file.name + kModified : file.name, file.members.empty() ? FileIcon(file.path) : Icon::Unit, file.path, &file.sections);
    node.file     = &file.path;
    node.searched = true;
    node.source   = &file;
    std::ranges::transform(file.members, std::back_inserter(node.children), MakeFile);
    return node;
}

ProjectTree::Node ProjectTree::MakeFiles(const wchar_t* text, const std::vector<SourceFile>& files)
{
    Node node = MakeNode(text, Icon::Folder, {}, nullptr);
    std::ranges::transform(files, std::back_inserter(node.children), MakeFile);
    return node;
}

ProjectTree::Node ProjectTree::MakeFolder(const VirtualFolder& folder, const std::vector<SourceFile>& files)
{
    Node node = MakeNode(folder.name, Icon::Folder, {}, &folder.sections);
    node.identity = folder.id;
    node.searched = true;
    node.folder   = &folder;
    AddFolders(node, folder.children, files);
    for (const SourceFile& file : files) {
        if (EqualNoCase(file.folder, folder.id)) {
            node.children.push_back(MakeFile(file));
        }
    }
    return node;
}

/// By name, whatever the order in the file is.
void ProjectTree::AddFolders(Node& node, const std::vector<VirtualFolder>& folders, const std::vector<SourceFile>& files)
{
    const size_t first = node.children.size();
    for (const VirtualFolder& folder : folders) {
        node.children.push_back(MakeFolder(folder, files));
    }
    std::stable_sort(node.children.begin() + static_cast<ptrdiff_t>(first), node.children.end(),
                     [](const Node& a, const Node& b) { return _wcsicmp(a.text.c_str(), b.text.c_str()) < 0; });
}

/// As C++Builder shows them: the virtual folders, then the directories of the files that are in none, then
/// the files in the directory of the project.
ProjectTree::Node ProjectTree::MakeContained(const Project& project)
{
    Node contains = MakeNode(L"Contains", Icon::Folder, {}, nullptr);
    contains.contains = true;
    AddFolders(contains, project.folders, project.files);

    Node directories;
    std::vector<Node> files;
    for (const SourceFile& file : project.files) {
        if (!file.folder.empty()) {
            continue;
        }
        if (file.directory.empty()) {
            files.push_back(MakeFile(file));
            continue;
        }
        // The way up, or the drive, is one node: "..\..".
        const std::filesystem::path directory(file.directory);
        std::vector<std::filesystem::path> steps;
        if (directory.has_root_path()) {
            steps.push_back(directory.root_path());
        }
        for (const std::filesystem::path& part : directory.relative_path()) {
            if (part == L".." && !steps.empty()) {
                steps.back() /= part;
            } else {
                steps.push_back(part);
            }
        }
        Node* node = &directories;
        std::filesystem::path path = project.path.parent_path();
        for (const std::filesystem::path& step : steps) {
            path = (path / step).lexically_normal();
            auto it = std::ranges::find_if(node->children, [&step](const Node& child) {
                return !child.directory.empty() && EqualNoCase(child.text, step.native());
            });
            if (it == node->children.end()) {
                Node child = MakeNode(step.wstring(), Icon::Folder, path.wstring(), nullptr);
                child.identity  = L"\\" + step.wstring();
                child.searched  = true;
                child.directory = path.wstring();
                node->children.push_back(std::move(child));
                it = node->children.end() - 1;
            }
            node = &*it;
        }
        node->children.push_back(MakeFile(file));
    }
    const auto sort = [](const auto& self, Node& node) -> void {
        const auto end = std::stable_partition(node.children.begin(), node.children.end(),
                                               [](const Node& child) { return !child.directory.empty(); });
        std::sort(node.children.begin(), end,
                  [](const Node& a, const Node& b) { return _wcsicmp(a.text.c_str(), b.text.c_str()) < 0; });
        std::for_each(node.children.begin(), end, [&self](Node& child) { self(self, child); });
    };
    sort(sort, directories);
    std::ranges::move(directories.children, std::back_inserter(contains.children));
    std::ranges::move(files, std::back_inserter(contains.children));
    return contains;
}

/// Without what is below, see MakeContent().
ProjectTree::Node ProjectTree::MakeProject(const Project& project, bool active)
{
    const bool failed = !project.error.empty();
    const std::wstring path = project.path.wstring();
    Node node = MakeNode(project.modified ? project.name + kModified : project.name, failed ? Icon::ProjectError : Icon::Project,
                         failed ? path + L"\r\n" + project.error : path, &project.sections);
    node.file     = &project.path.native();
    node.bold     = active;
    node.searched = true;
    node.pending  = failed ? nullptr : &project;
    node.project  = &project;
    return node;
}

std::vector<ProjectTree::Node> ProjectTree::MakeContent(const Project& project)
{
    Node configurations = MakeNode(WithActive(L"Build Configurations", project.activeConfiguration),
                                   Icon::Configurations, {}, &project.baseSections);
    configurations.identity = kConfigurations;
    configurations.children = MakeOptionSets(project.baseOptionSets);
    std::ranges::move(MakeConfigurations(project.configurations, project.activeConfiguration),
                      std::back_inserter(configurations.children));

    Node platforms = MakeNode(WithActive(L"Target Platforms", PlatformDisplayName(project.activePlatform)),
                              Icon::Platforms, {}, &project.platformSections);
    platforms.identity = kPlatforms;
    for (const TargetPlatform& platform : project.platforms) {
        platforms.children.push_back(
            MakeNode(PlatformDisplayName(platform.name), Icon::Platform, {}, &platform.sections));
        platforms.children.back().bold = EqualNoCase(platform.name, project.activePlatform);
        platforms.children.back().platform = &platform.name;
    }

    std::vector<Node> nodes;
    nodes.push_back(std::move(configurations));
    nodes.push_back(std::move(platforms));
    nodes.push_back(MakeContained(project));
    nodes.push_back(MakeFiles(L"Requires", project.references));
    nodes.back().references = true;
    nodes.back().sections   = &project.packageSections;
    return nodes;
}

/// The configurations and platforms of all projects in the group, each one once. One is bold if it is active in every
/// project, as far as these could be read.
std::vector<ProjectTree::Node> ProjectTree::MakeLevels(const ProjectGroup& group)
{
    const auto make = [&group](const wchar_t* text, Icon icon, const wchar_t* identity, Icon childIcon, auto namesOf,
                               std::wstring Project::*active, const std::wstring* Node::*name, auto textOf) {
        struct Level {
            const std::wstring* name;
            size_t present = 0;
            size_t active  = 0;
        };
        std::vector<Level> levels;
        size_t projects = 0;
        for (const Project& project : group.projects) {
            projects += project.error.empty();
            for (const std::wstring* own : namesOf(project)) {
                auto level = std::ranges::find_if(levels, [own](const Level& other) { return EqualNoCase(*other.name, *own); });
                if (level == levels.end()) {
                    level = levels.insert(levels.end(), Level{own});
                }
                ++level->present;
                level->active += EqualNoCase(*own, project.*active);
            }
        }
        std::wstring common; // active everywhere
        std::vector<Node> children;
        for (const Level& level : levels) {
            std::wstring tip = std::format(L"Active in {} of {} projects", level.active, projects);
            if (level.present < projects) {
                tip += std::format(L"\r\nMissing in {}", projects - level.present);
            }
            Node& child = children.emplace_back(MakeNode(textOf(*level.name), childIcon, std::move(tip), nullptr));
            child.*name = level.name;
            child.bold  = level.active == projects;
            if (child.bold) {
                common = child.text;
            }
        }
        Node node     = MakeNode(WithActive(text, common), icon, {}, nullptr);
        node.identity = identity;
        node.children = std::move(children);
        return node;
    };
    std::vector<Node> nodes;
    nodes.push_back(make(L"Build Configurations", Icon::Configurations, kConfigurations, Icon::Configuration,
                         ConfigurationNames, &Project::activeConfiguration, &Node::configuration,
                         [](const std::wstring& name) { return name; }));
    nodes.push_back(make(L"Target Platforms", Icon::Platforms, kPlatforms, Icon::Platform, PlatformNames,
                         &Project::activePlatform, &Node::platform, PlatformDisplayName));
    std::erase_if(nodes, [](const Node& node) { return node.children.empty(); });
    return nodes;
}

// --- The nodes in the tree ---

HTREEITEM ProjectTree::Insert(HTREEITEM parent, Node node)
{
    TVINSERTSTRUCTW insert{};
    insert.hParent             = parent;
    insert.hInsertAfter        = TVI_LAST;
    insert.itemex.mask         = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_PARAM | TVIF_STATE | TVIF_CHILDREN;
    insert.itemex.pszText      = node.text.data();
    insert.itemex.iImage       = static_cast<int>(node.icon);
    insert.itemex.iSelectedImage = static_cast<int>(node.icon);
    insert.itemex.lParam       = static_cast<LPARAM>(nodes_.size());
    insert.itemex.stateMask    = TVIS_BOLD | TVIS_EXPANDED;
    insert.itemex.state        = (node.bold ? TVIS_BOLD : 0u) | (node.expanded ? TVIS_EXPANDED : 0u);
    const std::hash<std::wstring> hash;
    const Node* above = parent == TVI_ROOT ? nullptr : Info(parent);
    node.key = (above ? above->key * 31 : 17) ^ hash(!node.identity.empty()             ? node.identity
                                                     : node.file && !node.file->empty() ? *node.file
                                                                                        : node.text);
    insert.itemex.cChildren    = node.pending ? 1 : I_CHILDRENAUTO; // for the button
    const HTREEITEM item = TreeView_InsertItem(tree_, &insert);

    std::vector<Node> children = std::move(node.children);
    nodes_.push_back(std::move(node));
    for (Node& child : children) {
        Insert(item, std::move(child));
    }
    return item;
}

const ProjectTree::Node* ProjectTree::Info(HTREEITEM item) const
{
    TVITEMW data{};
    data.mask  = TVIF_PARAM;
    data.hItem = item;
    if (!item || !TreeView_GetItem(tree_, &data)) {
        return nullptr;
    }
    const auto index = static_cast<size_t>(data.lParam);
    return index < nodes_.size() ? &nodes_[index] : nullptr;
}

void ProjectTree::Populate(HTREEITEM item)
{
    Node* info = Info(item);
    if (!info || !info->pending) {
        return;
    }
    for (Node& node : MakeContent(*std::exchange(info->pending, nullptr))) {
        Insert(item, std::move(node));
    }
    if (states_ && !states_->copies.empty()) {
        UpdateStates(item);
    }
}

// --- Version control ---

void ProjectTree::SetStates(const vc::Snapshot& states)
{
    const RedrawLock lock(tree_);
    states_ = &states;
    UpdateAllStates();
}

/// Of all its files, whether they have nodes already or not.
vc::State ProjectTree::StateOf(const Project& project) const
{
    vc::State state = states_->Of(project.path.native());
    const auto add  = [&](const std::wstring& path) { state = vc::Combine(state, states_->Of(path)); };
    for (const SourceFile& file : project.files) {
        add(file.path);
        std::ranges::for_each(file.members, add, &SourceFile::path);
    }
    const auto addOptionSets = [&add](const std::vector<OptionSet>& sets) {
        std::ranges::for_each(sets, [&add](const OptionSet& set) { add(set.path.native()); });
    };
    const auto addConfigurations = [&](const auto& self, const std::vector<BuildConfiguration>& configurations) -> void {
        for (const BuildConfiguration& configuration : configurations) {
            addOptionSets(configuration.optionSets);
            self(self, configuration.children);
        }
    };
    addOptionSets(project.baseOptionSets);
    addConfigurations(addConfigurations, project.configurations);
    return state;
}

/// Of the node and those below, as far as they are there. Returns that of the node.
vc::State ProjectTree::UpdateStates(HTREEITEM item)
{
    const Node& node = *Info(item);
    HTREEITEM child  = TreeView_GetChild(tree_, item);
    vc::State state  = node.file && !node.file->empty() ? states_->Of(*node.file) : vc::State::None;
    for (; child; child = TreeView_GetNextSibling(tree_, child)) {
        state = vc::Combine(state, UpdateStates(child));
    }
    if (node.project) {
        state = StateOf(*node.project); // with a filter not everything has a node
    }
    const UINT picture = states_->copies.empty() ? 0 : StatePicture(state);
    if ((TreeView_GetItemState(tree_, item, TVIS_STATEIMAGEMASK) & TVIS_STATEIMAGEMASK) != picture) {
        TreeView_SetItemState(tree_, item, picture, TVIS_STATEIMAGEMASK);
    }
    return state;
}

void ProjectTree::UpdateAllStates()
{
    if (!states_ || (states_->copies.empty() && !pictures_)) {
        return;
    }
    pictures_ = !states_->copies.empty();
    for (HTREEITEM item = TreeView_GetRoot(tree_); item; item = TreeView_GetNextSibling(tree_, item)) {
        UpdateStates(item);
    }
}

// --- What is shown ---

void ProjectTree::OnItemExpanding(const NMTREEVIEWW& change)
{
    if (change.action & TVE_EXPAND) {
        Populate(change.itemNew.hItem);
    }
}

void ProjectTree::Show(ProjectGroup group, bool again)
{
    const RedrawLock lock(tree_);
    const bool hidden         = again && !TreeView_GetSelection(tree_);
    std::vector<Key> selected = hidden ? selected_ : std::vector<Key>();
    std::wstring project      = hidden ? selectedProject_ : std::wstring();
    Clear();
    selected_        = std::move(selected);
    selectedProject_ = std::move(project);
    content_         = std::move(group);
    updating_ = true;
    Build();
    UpdateAllStates();
    updating_ = false;
}

/// Fills the empty tree, with the selection and the expanded nodes that are remembered.
void ProjectTree::Build()
{
    showsAll_ = !Filtered();
    matches_  = 0;
    limited_  = false;
    if (content_.projects.empty() && content_.kind != ProjectGroup::Kind::Temporary && content_.name.empty()) {
        return; // nothing is open
    }
    const bool single = content_.kind == ProjectGroup::Kind::Single;
    HTREEITEM root = TVI_ROOT;
    if (!single) {
        Node group = MakeNode(content_.modified ? content_.name + kModified : content_.name, Icon::Group, content_.path.wstring(), &content_.sections);
        group.file = &content_.path.native(); // empty for a temporary group
        root = Insert(TVI_ROOT, std::move(group));
        if (!Filtered()) { // which does not look at those of a project either
            for (Node& node : MakeLevels(content_)) {
                Insert(root, std::move(node));
            }
        }
    }
    InsertProjects(root);
    if (Filtered()) {
        if (!single && matches_ == 0) {
            TreeView_DeleteAllItems(tree_);
            nodes_.clear();
        } else if (!single) {
            TreeView_Expand(tree_, root, TVE_EXPAND);
        }
        SelectRemembered(false);
        return;
    }

    const HTREEITEM top = TreeView_GetRoot(tree_);
    if (expanded_.empty()) {
        Populate(top);
        TreeView_Expand(tree_, top, TVE_EXPAND);
    } else {
        Expand(top);
    }
    if (!SelectRemembered(true)) {
        HTREEITEM active = root == TVI_ROOT ? top : TreeView_GetChild(tree_, root);
        while (active && !(content_.active < content_.projects.size() &&
                           Info(active)->project == &content_.projects[content_.active])) {
            active = TreeView_GetNextSibling(tree_, active);
        }
        TreeView_SelectItem(tree_, active ? active : top);
    }
}

/// All of them, or those that match the filter.
void ProjectTree::InsertProjects(HTREEITEM parent)
{
    const bool single = content_.kind == ProjectGroup::Kind::Single;
    std::vector<size_t> order(content_.projects.size());
    std::iota(order.begin(), order.end(), size_t{0});
    if (byName_) {
        std::ranges::stable_sort(order, [this](size_t a, size_t b) {
            return _wcsicmp(content_.projects[a].name.c_str(), content_.projects[b].name.c_str()) < 0;
        });
    }
    for (const size_t i : order) {
        const Project& project = content_.projects[i];
        Node node = MakeProject(project, single || i == content_.active);
        if (Filtered()) {
            if (matches_ >= kMaxMatches) {
                limited_ = true;
                break;
            }
            if (node.pending) {
                node.children = MakeContent(project);
            }
            if (!Match(node)) {
                continue;
            }
            if (node.expanded) {
                node.pending = nullptr;
            } else { // only its name matches, so everything is below it, once it is expanded
                node.children.clear();
            }
        }
        Insert(parent, std::move(node));
    }
}

/// Looks at the node and at those below. If some of these match, only they stay and the node is
/// expanded; otherwise it keeps all of them. Returns false if there is no match at all.
bool ProjectTree::Match(Node& node)
{
    bool found = false;
    if (node.searched) {
        if (const auto match = filter_.names.Find(node.text)) {
            node.match = *match;
            found = true;
        }
        found = found || (node.file && filter_.contents.contains(*node.file));
    }
    std::vector<Node> kept;
    std::vector<bool> keep;
    bool below = false;
    for (Node& child : node.children) {
        const size_t before = matches_;
        const bool matches  = (filter_.references || !child.references) && Match(child);
        keep.push_back(matches);
        if (matches && found && child.text == node.text) {
            matches_ = before; // the source file of a unit has the name of the unit and counts with it
        } else {
            below = below || matches;
        }
    }
    if (below) {
        for (size_t i = 0; i < keep.size(); ++i) {
            if (keep[i]) {
                kept.push_back(std::move(node.children[i]));
            }
        }
        node.children = std::move(kept);
        node.expanded = true;
    }
    matches_ += found;
    return found || below;
}

bool ProjectTree::SetFilter(Filter filter)
{
    filter_ = std::move(filter);
    const Key before = selected_.empty() ? 0 : selected_.back();
    const Node* selected = Info(TreeView_GetSelection(tree_));
    const Key shown = selected ? selected->key : before;
    Rebuild();
    selected = Info(TreeView_GetSelection(tree_));
    return selected && selected->key != shown;
}

void ProjectTree::SortByName(bool byName)
{
    if (byName != std::exchange(byName_, byName)) {
        Rebuild();
        if (const HTREEITEM selected = TreeView_GetSelection(tree_)) {
            TreeView_EnsureVisible(tree_, selected);
        }
    }
}

void ProjectTree::Rebuild()
{
    const RedrawLock lock(tree_);
    Remember();
    updating_ = true;
    TreeView_DeleteAllItems(tree_);
    nodes_.clear();
    Build();
    UpdateAllStates();
    updating_ = false;
}

/// The selection, if there is one, and what is expanded, unless that comes from a filter.
void ProjectTree::Remember()
{
    if (const HTREEITEM item = TreeView_GetSelection(tree_)) {
        selected_ = PathOf(item);
        const Project* project = SelectedProject();
        selectedProject_       = project ? project->path.native() : std::wstring();
    }
    if (showsAll_) {
        expanded_.clear();
        RememberExpanded(TreeView_GetRoot(tree_));
        if (expanded_.empty()) {
            expanded_.insert(0); // nothing is expanded, which is not the same as at the start
        }
    }
}

void ProjectTree::RememberExpanded(HTREEITEM first)
{
    for (HTREEITEM item = first; item; item = TreeView_GetNextSibling(tree_, item)) {
        if (TreeView_GetItemState(tree_, item, TVIS_EXPANDED) & TVIS_EXPANDED) {
            expanded_.insert(Info(item)->key);
            RememberExpanded(TreeView_GetChild(tree_, item));
        }
    }
}

/// Expands what was expanded.
void ProjectTree::Expand(HTREEITEM first)
{
    for (HTREEITEM item = first; item; item = TreeView_GetNextSibling(tree_, item)) {
        if (expanded_.contains(Info(item)->key)) {
            Populate(item);
            Expand(TreeView_GetChild(tree_, item));
            TreeView_Expand(tree_, item, TVE_EXPAND);
        }
    }
}

/// With TVI_ROOT among the nodes at the top.
HTREEITEM ProjectTree::FindChild(HTREEITEM parent, Key key) const
{
    HTREEITEM item = parent == TVI_ROOT ? TreeView_GetRoot(tree_) : TreeView_GetChild(tree_, parent);
    while (item && Info(item)->key != key) {
        item = TreeView_GetNextSibling(tree_, item);
    }
    return item;
}

std::vector<ProjectTree::Key> ProjectTree::PathOf(HTREEITEM item) const
{
    std::vector<Key> path;
    for (; item; item = TreeView_GetParent(tree_, item)) {
        path.insert(path.begin(), Info(item)->key);
    }
    return path;
}

/// Adds the nodes on the way. If the node is not there, returns nullptr or the nearest one above it.
HTREEITEM ProjectTree::FindPath(const std::vector<Key>& path, bool nearest)
{
    HTREEITEM item = TVI_ROOT;
    for (const Key key : path) {
        if (item != TVI_ROOT && !Filtered()) { // with a filter, a closed project has no match in it
            Populate(item);
        }
        const HTREEITEM child = FindChild(item, key);
        if (!child) {
            return nearest && item != TVI_ROOT ? item : nullptr;
        }
        item = child;
    }
    return item == TVI_ROOT ? nullptr : item;
}

/// Returns false if the node is not in the tree.
bool ProjectTree::SelectRemembered(bool nearest)
{
    const HTREEITEM item = FindPath(selected_, nearest);
    if (!item) {
        return false;
    }
    TreeView_SelectItem(tree_, item); // expands those above it
    TreeView_EnsureVisible(tree_, item);
    return true;
}

void ProjectTree::Update(const std::function<void(ProjectGroup&)>& change)
{
    const RedrawLock lock(tree_);
    const HTREEITEM first = TreeView_GetFirstVisible(tree_);
    const std::vector<Key> top = first ? PathOf(first) : std::vector<Key>();
    Remember();
    updating_ = true;
    TreeView_DeleteAllItems(tree_);
    nodes_.clear(); // they point into the content
    change(content_);
    Build();
    UpdateAllStates();
    if (const HTREEITEM item = FindPath(top, false)) {
        TreeView_SelectSetFirstVisible(tree_, item);
    }
    if (const HTREEITEM selected = TreeView_GetSelection(tree_)) {
        TreeView_EnsureVisible(tree_, selected);
    }
    updating_ = false;
}

void ProjectTree::SelectFirstMatch()
{
    if (TreeView_GetSelection(tree_)) {
        return;
    }
    const auto matches = [this](const Node& node) {
        return node.match.second > 0 || (node.file && filter_.contents.contains(*node.file));
    };
    HTREEITEM item = TreeView_GetRoot(tree_);
    while (item && !matches(*Info(item))) {
        item = TreeView_GetNextVisible(tree_, item);
    }
    TreeView_SelectItem(tree_, item);
}

std::vector<std::wstring> ProjectTree::TextFiles() const
{
    std::vector<std::wstring> files;
    const auto addFiles = [&files](const std::vector<SourceFile>& sources) {
        for (const SourceFile& file : sources) {
            files.push_back(file.path);
            std::ranges::transform(file.members, std::back_inserter(files), &SourceFile::path);
        }
    };
    const auto addOptionSets = [&files](const std::vector<OptionSet>& sets) {
        std::ranges::transform(sets, std::back_inserter(files), [](const OptionSet& set) { return set.path.wstring(); });
    };
    const auto addConfigurations = [&](const auto& self, const std::vector<BuildConfiguration>& configurations) -> void {
        for (const BuildConfiguration& configuration : configurations) {
            addOptionSets(configuration.optionSets);
            self(self, configuration.children);
        }
    };
    for (const Project& project : content_.projects) {
        files.push_back(project.path.wstring());
        addFiles(project.files);
        addOptionSets(project.baseOptionSets);
        addConfigurations(addConfigurations, project.configurations);
    }
    std::erase_if(files, [](const std::wstring& file) { return file.find(L"$(") != std::wstring::npos; });
    std::ranges::sort(files);
    const auto repeated = std::ranges::unique(files);
    files.erase(repeated.begin(), repeated.end());
    return files;
}

size_t ProjectTree::Add(ProjectGroup more)
{
    std::erase_if(more.projects, [this](const Project& project) {
        return std::ranges::any_of(content_.projects, [&project](const Project& present) {
            return EqualNoCase(present.path.native(), project.path.native());
        });
    });
    const size_t added = more.projects.size();

    if (content_.kind != ProjectGroup::Kind::Temporary) { // for a group from a file see ProjectEdit
        ProjectGroup group = MakeTemporaryGroup();
        group.projects = std::move(content_.projects);
        group.loadTime = content_.loadTime + more.loadTime;
        std::ranges::move(more.projects, std::back_inserter(group.projects));
        DescribeGroup(group);
        Show(std::move(group));
        return added;
    }

    // The nodes for the whole group depend on all projects. What is expanded and selected stays.
    std::ranges::move(more.projects, std::back_inserter(content_.projects));
    content_.loadTime += more.loadTime;
    DescribeGroup(content_);
    Rebuild();
    if (added > 0 && !Filtered() && !byName_) {
        HTREEITEM last = TreeView_GetChild(tree_, TreeView_GetRoot(tree_));
        while (const HTREEITEM next = last ? TreeView_GetNextSibling(tree_, last) : nullptr) {
            last = next;
        }
        TreeView_EnsureVisible(tree_, last);
    }
    return added;
}

void ProjectTree::Clear()
{
    updating_ = true;
    TreeView_DeleteAllItems(tree_);
    nodes_.clear();
    content_ = {};
    selected_.clear();
    selectedProject_.clear();
    expanded_.clear();
    filter_.contents.clear();
    matches_  = 0;
    updating_ = false;
}

const std::vector<PropertySection>& ProjectTree::SelectedSections() const
{
    static const std::vector<PropertySection> none;
    const Node* info = Info(TreeView_GetSelection(tree_));
    return info && info->sections ? *info->sections : none;
}

const std::wstring& ProjectTree::SelectedFile() const
{
    static const std::wstring none;
    const Node* info = Info(TreeView_GetSelection(tree_));
    return info && info->file ? *info->file : none;
}

const std::wstring& ProjectTree::SelectedText() const
{
    static const std::wstring none;
    const Node* info = Info(TreeView_GetSelection(tree_));
    return info ? info->text : none;
}

const std::wstring* ProjectTree::SelectedConfiguration() const
{
    const Node* info = Info(TreeView_GetSelection(tree_));
    return info ? info->configuration : nullptr;
}

const std::wstring* ProjectTree::SelectedPlatform() const
{
    const Node* info = Info(TreeView_GetSelection(tree_));
    return info ? info->platform : nullptr;
}

bool ProjectTree::ConfigurationsNodeSelected() const
{
    const Node* info = Info(TreeView_GetSelection(tree_));
    return info && info->identity == kConfigurations && SelectedProject();
}

bool ProjectTree::PlatformsNodeSelected() const
{
    const Node* info = Info(TreeView_GetSelection(tree_));
    return info && info->identity == kPlatforms && SelectedProject();
}

const Project* ProjectTree::SelectedProject() const
{
    for (HTREEITEM item = TreeView_GetSelection(tree_); item; item = TreeView_GetParent(tree_, item)) {
        if (const Project* project = Info(item)->project) {
            return project;
        }
    }
    return nullptr;
}

const Project* ProjectTree::LastSelectedProject() const
{
    if (TreeView_GetSelection(tree_)) {
        return SelectedProject();
    }
    const auto found = std::ranges::find_if(content_.projects, [this](const Project& project) {
        return EqualNoCase(project.path.native(), selectedProject_);
    });
    return found == content_.projects.end() ? nullptr : &*found;
}

const SourceFile* ProjectTree::SelectedSource() const
{
    const SourceFile* source = nullptr;
    for (HTREEITEM item = TreeView_GetSelection(tree_); item; item = TreeView_GetParent(tree_, item)) {
        if (Info(item)->source) {
            source = Info(item)->source;
        }
    }
    return source;
}

const OptionSet* ProjectTree::SelectedOptionSet() const
{
    const Node* node = Info(TreeView_GetSelection(tree_));
    return node ? node->optionSet : nullptr;
}

ProjectTree::Kind ProjectTree::SelectedKind() const
{
    const HTREEITEM selected = TreeView_GetSelection(tree_);
    const Node* node = Info(selected);
    if (!node) {
        return Kind::None;
    }
    if (node->project || node->contains || node->references || node->folder) {
        return node->project    ? Kind::Project
               : node->contains ? Kind::Contains
               : node->folder   ? Kind::Folder
                                : Kind::Requires;
    }
    if (!node->directory.empty()) {
        return Kind::Directory;
    }
    if (node->source) {
        return Info(TreeView_GetParent(tree_, selected))->references ? Kind::Reference : Kind::File;
    }
    return SelectedProject() || TreeView_GetParent(tree_, selected) ? Kind::Settings : Kind::Group;
}

std::optional<ProjectTree::DropPlace> ProjectTree::DropPlaceAt(POINT point) const
{
    TVHITTESTINFO hit{point};
    std::optional<DropPlace> place;
    for (HTREEITEM item = TreeView_HitTest(tree_, &hit); item; item = TreeView_GetParent(tree_, item)) {
        const Node& node = *Info(item);
        if (!place && (node.folder || node.contains)) {
            place = DropPlace{item, node.folder ? node.folder->id : std::wstring()};
        }
        if (node.project) {
            return node.project == SelectedProject() ? place : std::nullopt;
        }
    }
    return std::nullopt;
}

void ProjectTree::ShowDropTarget(HTREEITEM item)
{
    if (item != std::exchange(dropTarget_, item)) {
        TreeView_SelectDropTarget(tree_, item);
        InvalidateRect(tree_, nullptr, FALSE);
    }
}

const VirtualFolder* ProjectTree::SelectedFolder() const
{
    for (HTREEITEM item = TreeView_GetSelection(tree_); item; item = TreeView_GetParent(tree_, item)) {
        if (const VirtualFolder* folder = Info(item)->folder) {
            return folder;
        }
    }
    return nullptr;
}

bool ProjectTree::FolderNodeSelected() const
{
    const Node* info = Info(TreeView_GetSelection(tree_));
    return info && info->folder;
}

std::filesystem::path ProjectTree::SelectedDirectory() const
{
    for (HTREEITEM item = TreeView_GetSelection(tree_); item; item = TreeView_GetParent(tree_, item)) {
        const Node& node = *Info(item);
        if (!node.directory.empty()) {
            return node.directory;
        }
        if (node.source && !Info(TreeView_GetParent(tree_, item))->references &&
            node.source->path.find(L"$(") == std::wstring::npos) {
            return std::filesystem::path(node.source->path).parent_path();
        }
        if (node.project) {
            return node.project->path.parent_path();
        }
    }
    return {};
}

/// The first node below that is wanted, or nullptr.
HTREEITEM ProjectTree::FindBelow(HTREEITEM parent, const std::function<bool(const Node&)>& wanted) const
{
    for (HTREEITEM item = TreeView_GetChild(tree_, parent); item; item = TreeView_GetNextSibling(tree_, item)) {
        if (wanted(*Info(item))) {
            return item;
        }
        if (const HTREEITEM below = FindBelow(item, wanted)) {
            return below;
        }
    }
    return nullptr;
}

void ProjectTree::SelectInProject(const std::function<bool(const Node&)>& wanted)
{
    HTREEITEM project = TreeView_GetSelection(tree_);
    while (project && !Info(project)->project) {
        project = TreeView_GetParent(tree_, project);
    }
    if (!project) {
        return;
    }
    if (!Filtered()) {
        Populate(project);
    }
    if (const HTREEITEM item = FindBelow(project, wanted)) {
        TreeView_SelectItem(tree_, item); // expands those above it
        TreeView_EnsureVisible(tree_, item);
    }
}

void ProjectTree::SelectFile(const std::filesystem::path& file)
{
    SelectInProject([&file](const Node& node) { return node.source && EqualNoCase(node.source->path, file.native()); });
}

/// Whether the project has a node for the file, without making the nodes. The files that it requires are
/// left out, as nobody looks at them.
static bool Contains(const Project& project, const std::wstring& file)
{
    const auto same = [&file](const auto& entry) { return EqualNoCase(entry.path.c_str(), file); };
    const auto among = [&same](const auto& self, const std::vector<BuildConfiguration>& configurations) -> bool {
        return std::ranges::any_of(configurations, [&](const BuildConfiguration& configuration) {
            return std::ranges::any_of(configuration.optionSets, same) || self(self, configuration.children);
        });
    };
    return same(project) || std::ranges::any_of(project.files, [&same](const SourceFile& source) {
               return same(source) || std::ranges::any_of(source.members, same);
           }) || std::ranges::any_of(project.baseOptionSets, same) || among(among, project.configurations);
}

bool ProjectTree::Select(const std::filesystem::path& project, const std::filesystem::path& file)
{
    const auto shows = [&file](const Node& node) { return node.file && EqualNoCase(*node.file, file.native()); };
    const auto select = [this](HTREEITEM item) {
        if (item) {
            TreeView_SelectItem(tree_, item); // expands those above it
            TreeView_EnsureVisible(tree_, item);
        }
        return item != nullptr;
    };
    const HTREEITEM root = TreeView_GetRoot(tree_);
    if (!root || (project.empty() && file.empty())) {
        return false;
    }
    const bool group = !Info(root)->project;
    if (group && !file.empty() && shows(*Info(root))) {
        return select(root);
    }
    const Project* selected = SelectedProject();
    const Project* active   = content_.active < content_.projects.size() ? &content_.projects[content_.active] : nullptr;
    HTREEITEM best = nullptr;
    int rank = 0;
    for (HTREEITEM item = group ? TreeView_GetChild(tree_, root) : root; item; item = TreeView_GetNextSibling(tree_, item)) {
        if (!Info(item)->project) { // the configurations and platforms of the group
            continue;
        }
        const Project& present = *Info(item)->project;
        const bool wanted = !project.empty() && EqualNoCase(present.path.native(), project.native());
        if (file.empty() ? !wanted : !Contains(present, file.native())) {
            continue;
        }
        const int value = wanted ? 4 : &present == selected ? 3 : &present == active ? 2 : 1;
        if (value > rank) {
            best = item;
            rank = value;
        }
    }
    if (!best || file.empty() || shows(*Info(best))) {
        return select(best);
    }
    // The node that is selected already may be one of several for the file.
    if (const HTREEITEM present = TreeView_GetSelection(tree_); present && shows(*Info(present)) && SelectedProject() == Info(best)->project) {
        return select(present);
    }
    if (!Filtered()) {
        Populate(best);
    }
    return select(FindBelow(best, shows));
}

void ProjectTree::SelectFolder(const std::wstring& id)
{
    SelectInProject([&id](const Node& node) { return node.folder && EqualNoCase(node.folder->id, id); });
}

void ProjectTree::SelectConfiguration(const std::wstring& name)
{
    SelectInProject([&name](const Node& node) { return node.configuration && EqualNoCase(*node.configuration, name); });
}

void ProjectTree::SelectPlatform(const std::wstring& name)
{
    SelectInProject([&name](const Node& node) { return node.platform && EqualNoCase(*node.platform, name); });
}

bool ProjectTree::ProjectNodeSelected() const
{
    const Node* info = Info(TreeView_GetSelection(tree_));
    return info && info->project;
}

std::optional<TextPosition> ProjectTree::SelectedPosition() const
{
    const auto hit = filter_.contents.find(SelectedFile());
    return hit == filter_.contents.end() ? std::nullopt : std::optional(hit->second);
}

void ProjectTree::ExpandBelow(HTREEITEM first, UINT code)
{
    for (HTREEITEM item = first; item; item = TreeView_GetNextSibling(tree_, item)) {
        if (code == TVE_EXPAND) {
            Populate(item);
        }
        ExpandBelow(TreeView_GetChild(tree_, item), code);
        TreeView_Expand(tree_, item, code);
    }
}

void ProjectTree::ExpandAll(bool expand)
{
    const RedrawLock lock(tree_);
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    ExpandBelow(TreeView_GetRoot(tree_), expand ? TVE_EXPAND : TVE_COLLAPSE);
    SetCursor(previous);
    if (const HTREEITEM selected = TreeView_GetSelection(tree_)) {
        TreeView_EnsureVisible(tree_, selected);
    }
}

void ProjectTree::OnGetInfoTip(NMTVGETINFOTIPW& tip) const
{
    const auto index = static_cast<size_t>(tip.lParam);
    if (index < nodes_.size() && tip.cchTextMax > 0) {
        const Node& node  = nodes_[index];
        std::wstring text = node.tip;
        if (const vc::State state = states_ && node.file ? states_->Of(*node.file) : vc::State::None; state != vc::State::None) {
            text += std::wstring(L"\r\nSubversion: ") + vc::Text(state);
        }
        wcsncpy_s(tip.pszText, static_cast<size_t>(tip.cchTextMax), text.c_str(), _TRUNCATE);
    }
}

LRESULT ProjectTree::OnCustomDraw(const NMTVCUSTOMDRAW& draw) const
{
    const auto index = static_cast<size_t>(draw.nmcd.lItemlParam);
    switch (draw.nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return Filtered() || dropTarget_ ? CDRF_NOTIFYITEMDRAW : CDRF_DODEFAULT;
    case CDDS_ITEMPREPAINT:
        if (dropTarget_ && reinterpret_cast<HTREEITEM>(draw.nmcd.dwItemSpec) == dropTarget_) {
            return CDRF_NOTIFYPOSTPAINT;
        }
        return index < nodes_.size() && nodes_[index].match.second > 0 ? CDRF_NOTIFYPOSTPAINT : CDRF_DODEFAULT;
    case CDDS_ITEMPOSTPAINT:
        if (index < nodes_.size()) {
            const std::wstring_view text = nodes_[index].text;
            const auto [start, length] = nodes_[index].match;
            if (length > 0) {
                DrawTreeText(draw, {{text.substr(0, start)}, {text.substr(start, length), RGB(0, 0, 0), true}});
            }
        }
        if (dropTarget_ && reinterpret_cast<HTREEITEM>(draw.nmcd.dwItemSpec) == dropTarget_) {
            // The selected node, which is dragged, has the same background.
            RECT frame = draw.nmcd.rc;
            for (int i = 0; i < 2; ++i) {
                FrameRect(draw.nmcd.hdc, &frame, Theme::Brush(Theme::Colors().text));
                InflateRect(&frame, -1, -1);
            }
        }
        return CDRF_DODEFAULT;
    default:
        return CDRF_DODEFAULT;
    }
}
