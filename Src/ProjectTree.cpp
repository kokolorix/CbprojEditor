#include "ProjectTree.h"

#include <algorithm>
#include <filesystem>
#include <iterator>

namespace {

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
    return true;
}

HTREEITEM ProjectTree::AddItem(HTREEITEM parent, const std::wstring& text, Icon icon, std::wstring tip,
                           const std::vector<PropertySection>* sections, bool bold)
{
    nodes_.push_back({std::move(tip), sections});

    TVINSERTSTRUCTW insert{};
    insert.hParent             = parent;
    insert.hInsertAfter        = TVI_LAST;
    insert.itemex.mask         = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_PARAM | TVIF_STATE;
    insert.itemex.pszText      = const_cast<wchar_t*>(text.c_str());
    insert.itemex.iImage       = static_cast<int>(icon);
    insert.itemex.iSelectedImage = static_cast<int>(icon);
    insert.itemex.lParam       = static_cast<LPARAM>(nodes_.size() - 1);
    insert.itemex.stateMask    = TVIS_BOLD;
    insert.itemex.state        = bold ? TVIS_BOLD : 0;
    return TreeView_InsertItem(tree_, &insert);
}

void ProjectTree::AddConfigurations(HTREEITEM parent, const std::vector<BuildConfiguration>& configurations,
                                    const std::wstring& active)
{
    for (const BuildConfiguration& configuration : configurations) {
        const HTREEITEM item = AddItem(parent, configuration.name, Icon::Configuration, {}, &configuration.sections,
                                   EqualNoCase(configuration.name, active));
        AddOptionSets(item, configuration.optionSets);
        AddConfigurations(item, configuration.children, active);
    }
}

void ProjectTree::AddOptionSets(HTREEITEM parent, const std::vector<OptionSet>& optionSets)
{
    for (const OptionSet& set : optionSets) {
        const std::wstring path = set.path.wstring();
        AddItem(parent, set.name, set.error.empty() ? Icon::OptionSet : Icon::ProjectError,
            set.error.empty() ? path : path + L"\r\n" + set.error, &set.sections);
        nodes_.back().file = &set.path.native();
    }
}

void ProjectTree::AddFile(HTREEITEM parent, const SourceFile& file)
{
    const HTREEITEM item =
        AddItem(parent, file.name, file.members.empty() ? FileIcon(file.path) : Icon::Unit, file.path,
            &file.sections);
    nodes_.back().file = &file.path;
    AddFiles(item, file.members);
}

void ProjectTree::AddFiles(HTREEITEM parent, const std::vector<SourceFile>& files)
{
    for (const SourceFile& file : files) {
        AddFile(parent, file);
    }
}

HTREEITEM ProjectTree::AddProject(HTREEITEM parent, const Project& project, bool active)
{
    if (!project.error.empty()) {
        const HTREEITEM item = AddItem(parent, project.name, Icon::ProjectError,
                                       project.path.wstring() + L"\r\n" + project.error, &project.sections, active);
        nodes_.back().file = &project.path.native();
        return item;
    }

    const HTREEITEM root = AddItem(parent, project.name, Icon::Project, project.path.wstring(), &project.sections, active);
    nodes_.back().file    = &project.path.native();
    nodes_.back().pending = &project;
    TVITEMW button{}; // to expand it, although there are no children yet
    button.mask      = TVIF_CHILDREN;
    button.hItem     = root;
    button.cChildren = 1;
    TreeView_SetItem(tree_, &button);
    return root;
}

const ProjectTree::NodeInfo* ProjectTree::Info(HTREEITEM item) const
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

void ProjectTree::Populate(HTREEITEM root)
{
    NodeInfo* info = Info(root);
    if (!info || !info->pending) {
        return;
    }
    const Project& project = *info->pending;
    info->pending = nullptr;

    const HTREEITEM configurations =
        AddItem(root, WithActive(L"Build Configurations", project.activeConfiguration), Icon::Configurations, {},
            &project.baseSections);
    AddOptionSets(configurations, project.baseOptionSets);
    AddConfigurations(configurations, project.configurations, project.activeConfiguration);

    const HTREEITEM platforms =
        AddItem(root, WithActive(L"Target Platforms", PlatformDisplayName(project.activePlatform)),
            Icon::Platforms, {}, &project.platformSections);
    for (const TargetPlatform& platform : project.platforms) {
        AddItem(platforms, PlatformDisplayName(platform.name), Icon::Platform, {}, &platform.sections,
            EqualNoCase(platform.name, project.activePlatform));
    }

    if (project.package) {
        AddFiles(AddItem(root, L"Contains", Icon::Folder, {}, nullptr), project.files);
        AddFiles(AddItem(root, L"Requires", Icon::Folder, {}, nullptr), project.requiredPackages);
    } else {
        AddFiles(root, project.files);
    }
}

void ProjectTree::OnItemExpanding(const NMTREEVIEWW& change)
{
    if (change.action & TVE_EXPAND) {
        Populate(change.itemNew.hItem);
    }
}

void ProjectTree::Show(ProjectGroup group)
{
    const RedrawLock lock(tree_);
    Clear();
    content_ = std::move(group);
    updating_ = true;
    if (content_.kind == ProjectGroup::Kind::Single) {
        const HTREEITEM root = AddProject(TVI_ROOT, content_.projects.front(), true);
        Populate(root);
        TreeView_Expand(tree_, root, TVE_EXPAND);
        TreeView_SelectItem(tree_, root);
        updating_ = false;
        return;
    }
    const HTREEITEM root = AddItem(TVI_ROOT, content_.name, Icon::Group, content_.path.wstring(), &content_.sections);
    nodes_.back().file = &content_.path.native(); // empty for a temporary group
    HTREEITEM active = root;
    for (size_t i = 0; i < content_.projects.size(); ++i) {
        const HTREEITEM item = AddProject(root, content_.projects[i], i == content_.active);
        if (i == content_.active) {
            active = item;
        }
    }
    TreeView_Expand(tree_, root, TVE_EXPAND);
    TreeView_SelectItem(tree_, active);
    updating_ = false;
}

size_t ProjectTree::Add(ProjectGroup more)
{
    std::erase_if(more.projects, [this](const Project& project) {
        return std::ranges::any_of(content_.projects, [&project](const Project& present) {
            return EqualNoCase(present.path.native(), project.path.native());
        });
    });
    const size_t added = more.projects.size();

    if (content_.kind != ProjectGroup::Kind::Temporary) {
        ProjectGroup group = MakeTemporaryGroup();
        group.projects = std::move(content_.projects);
        group.loadTime = content_.loadTime + more.loadTime;
        std::ranges::move(more.projects, std::back_inserter(group.projects));
        DescribeGroup(group);
        Show(std::move(group));
        return added;
    }

    // The nodes that are there stay, and with them what is expanded and selected.
    HTREEITEM last = nullptr;
    {
        const RedrawLock lock(tree_);
        for (Project& project : more.projects) {
            content_.projects.push_back(std::move(project));
            last = AddProject(TreeView_GetRoot(tree_), content_.projects.back(), false);
        }
    }
    content_.loadTime += more.loadTime;
    DescribeGroup(content_);
    if (last) {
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
    updating_ = false;
}

const std::vector<PropertySection>& ProjectTree::SelectedSections() const
{
    static const std::vector<PropertySection> none;
    const NodeInfo* info = Info(TreeView_GetSelection(tree_));
    return info && info->sections ? *info->sections : none;
}

const std::wstring& ProjectTree::SelectedFile() const
{
    static const std::wstring none;
    const NodeInfo* info = Info(TreeView_GetSelection(tree_));
    return info && info->file ? *info->file : none;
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
        wcsncpy_s(tip.pszText, static_cast<size_t>(tip.cchTextMax), nodes_[index].tip.c_str(), _TRUNCATE);
    }
}
