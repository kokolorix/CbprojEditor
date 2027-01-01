#pragma once

#include <windows.h>
#include <commctrl.h>

#include <functional>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "ContentSearch.h"
#include "Icons.h"
#include "NamePattern.h"
#include "Project.h"
#include "VersionControl.h"

/// By the extension.
Icon FileIcon(const std::wstring& path);

/// The tree view on the left, laid out like the Projects window of C++Builder.
///
/// With a filter it shows only the projects and files that match, and what leads to them, as the
/// Solution Explorer of Visual Studio does.
class ProjectTree {
public:
    struct Filter {
        NamePattern names;      ///< Empty to show everything.
        bool references = true; ///< Also in the nodes "Requires".
        ContentHits contents;   ///< Files that match because of their content.
    };

    /// What a node stands for, as far as the commands for it differ.
    enum class Kind {
        None, ///< No node is selected.
        Group,
        Project,
        Settings, ///< Configurations, platforms and option sets.
        Contains,
        Folder,    ///< A virtual one.
        Directory, ///< Groups the files that are in no virtual folder.
        File,      ///< Of the project, also one within a unit.
        Requires,
        Reference
    };

    bool Create(HWND parent, int id);
    HWND Handle() const { return tree_; }

    /// The tree keeps the content. It adds the nodes below a project when that is first expanded,
    /// since a large group has more than a hundred thousand of them.
    ///
    /// @param again  The same as before was read again. Of the state of the tree only a selection that the filter hides
    ///               is kept, since the caller cannot restore that.
    void Show(ProjectGroup group, bool again = false);
    /// Adds the projects that are not there yet. Anything but a temporary group becomes one first.
    /// Returns how many were new.
    size_t Add(ProjectGroup more);
    /// Changes the content and builds the tree again. What is expanded and selected stays, as far as it
    /// is still there; otherwise the node above it is selected.
    void Update(const std::function<void(ProjectGroup&)>& change);
    void Clear();
    /// Whether a group shows its projects by name; otherwise they are in its order, in which they are built.
    void SortByName(bool byName);
    void ExpandAll(bool expand);

    /// Keeps the selection if the node is still there. Without a filter the tree is again as it was
    /// before, with the last selected node. Returns true if another node is selected now.
    bool SetFilter(Filter filter);
    bool Filtered() const { return !filter_.names.Empty(); }
    /// The number of nodes that match, and whether there are more than the tree shows.
    size_t Matches() const { return matches_; }
    bool Limited() const { return limited_; }
    /// The files whose content can be searched, each one once.
    std::vector<std::wstring> TextFiles() const;
    /// Selects the first match if nothing is selected.
    void SelectFirstMatch();

    const ProjectGroup& Content() const { return content_; }
    /// The properties of the selected node; empty if none is selected.
    const std::vector<PropertySection>& SelectedSections() const;
    /// The path of the selected node if it stands for a file, otherwise empty. It may contain
    /// MSBuild macros.
    const std::wstring& SelectedFile() const;
    /// The project that the selected node belongs to, nullptr if it is none.
    const Project* SelectedProject() const;
    /// The same, but while the filter hides the selected node that of this node, which is selected again without the
    /// filter.
    const Project* LastSelectedProject() const;
    /// The file of a project that is selected, with a header or a form the unit; otherwise nullptr.
    const SourceFile* SelectedSource() const;
    /// The configuration or the platform that is selected, otherwise nullptr. Without a selected project it is one
    /// for all projects of the group.
    const std::wstring* SelectedConfiguration() const;
    const std::wstring* SelectedPlatform() const;
    /// Whether the node above all configurations or platforms of a project is selected.
    bool ConfigurationsNodeSelected() const;
    bool PlatformsNodeSelected() const;
    /// The option set that is selected, otherwise nullptr.
    const OptionSet* SelectedOptionSet() const;
    const std::wstring& SelectedText() const;
    Kind SelectedKind() const;
    /// The virtual folder that is selected or holds the selected file, otherwise nullptr.
    const VirtualFolder* SelectedFolder() const;
    /// A place in the project of the selected node where its files can be dropped.
    struct DropPlace {
        HTREEITEM item = nullptr; ///< The virtual folder, or "Contains".
        std::wstring folder;      ///< The ID of the folder; empty for "Contains".
    };
    /// The place at a point of the tree. A file or a directory stands for what it is in.
    std::optional<DropPlace> DropPlaceAt(POINT point) const;
    /// Marks the node, or none.
    void ShowDropTarget(HTREEITEM item);
    /// Whether the selected node is a virtual folder itself.
    bool FolderNodeSelected() const;
    /// The folder on the disk of the selected file or directory, otherwise that of the project.
    std::filesystem::path SelectedDirectory() const;
    /// Selects a file or a virtual folder in the project of the selected node, if the tree shows it.
    void SelectFile(const std::filesystem::path& file);
    /// Selects the node of a file in any project; it can also be a project, the group or an option set. The
    /// first choice is the given project, then the one of the selected node, then the active one.
    ///
    /// @param project  Empty if it does not matter.
    /// @param file     Empty for the node of the project.
    /// @return False if the tree does not show it, such as with a filter.
    bool Select(const std::filesystem::path& project, const std::filesystem::path& file);
    void SelectFolder(const std::wstring& id);
    /// Likewise a configuration or a platform in the project of the selected node.
    void SelectConfiguration(const std::wstring& name);
    void SelectPlatform(const std::wstring& name);
    /// Whether the selected node is a project itself.
    bool ProjectNodeSelected() const;
    /// Where the filter has found its text in the selected file.
    std::optional<TextPosition> SelectedPosition() const;
    /// True while the nodes are replaced; the selection changes on the way mean nothing.
    bool Updating() const { return updating_; }
    /// For TVN_SELCHANGING: true while the tree gets the focus. Without a selection it would take the first node by itself,
    /// and what the filter hides would no longer be the selected one.
    bool GettingFocus() const { return gettingFocus_; }

    /// The state of the files in version control, as a dot before each node. A project and a folder show whether there is a
    /// change in them. The snapshot has to stay until the next call.
    void SetStates(const vc::Snapshot& states);

    /// For TVN_ITEMEXPANDING: adds the nodes below a project.
    void OnItemExpanding(const NMTREEVIEWW& change);
    /// Answers TVN_GETINFOTIP with the full path of the node.
    void OnGetInfoTip(NMTVGETINFOTIPW& tip) const;
    /// Answers NM_CUSTOMDRAW: marks what matches the filter.
    LRESULT OnCustomDraw(const NMTVCUSTOMDRAW& draw) const;

private:
    /// Tells the same node after the tree was built again, also from changed content. It is made of
    /// the names from the root on.
    using Key = size_t;

    /// What a node of the tree shows.
    struct Node {
        std::wstring text;
        Icon icon = Icon::File;
        std::wstring tip;
        const std::vector<PropertySection>* sections = nullptr; ///< In content_; nullptr if there are none.
        Key key = 0; ///< Made in Insert().
        std::wstring identity = {}; ///< Its name among those next to it, if neither file nor text will do.
        const std::wstring* file = nullptr; ///< In content_; the path if the node is a file to look at.
        bool bold = false;
        bool searched = false;              ///< The filter looks at it, not only at what is below.
        bool contains = false;              ///< It is the node "Contains".
        bool references = false;            ///< It is the node "Requires".
        const Project* pending = nullptr;   ///< The project whose nodes are not added yet.
        const Project* project = nullptr;   ///< In content_, if the node is a project.
        const SourceFile* source = nullptr; ///< In content_, if the node is a file of a project.
        const OptionSet* optionSet = nullptr; ///< In content_, if the node is an option set.
        const VirtualFolder* folder = nullptr; ///< In content_, if the node is a virtual folder.
        const std::wstring* configuration = nullptr; ///< In content_, its name if the node is one.
        const std::wstring* platform = nullptr;      ///< Likewise.
        std::wstring directory = {};          ///< Its path, if the node groups the files of a directory.
        std::vector<Node> children;
        std::pair<size_t, size_t> match{};  ///< Start and length in the text; no length if it does not match.
        bool expanded = false;
    };

    static Node MakeNode(std::wstring text, Icon icon, std::wstring tip, const std::vector<PropertySection>* sections);
    static Node MakeProject(const Project& project, bool active);
    static Node MakeFile(const SourceFile& file);
    static Node MakeFiles(const wchar_t* text, const std::vector<SourceFile>& files);
    static Node MakeFolder(const VirtualFolder& folder, const std::vector<SourceFile>& files);
    static void AddFolders(Node& node, const std::vector<VirtualFolder>& folders, const std::vector<SourceFile>& files);
    static Node MakeContained(const Project& project);
    static std::vector<Node> MakeOptionSets(const std::vector<OptionSet>& optionSets);
    static std::vector<Node> MakeConfigurations(const std::vector<BuildConfiguration>& configurations,
                                                const std::wstring& active);
    static std::vector<Node> MakeContent(const Project& project);
    static std::vector<Node> MakeLevels(const ProjectGroup& group);

    HTREEITEM Insert(HTREEITEM parent, Node node);
    vc::State StateOf(const Project& project) const;
    vc::State UpdateStates(HTREEITEM item);
    void UpdateAllStates();
    void Build();
    void Rebuild();
    void InsertProjects(HTREEITEM parent);
    bool Match(Node& node);
    void Populate(HTREEITEM item);
    const Node* Info(HTREEITEM item) const;
    Node* Info(HTREEITEM item) { return const_cast<Node*>(std::as_const(*this).Info(item)); }
    HTREEITEM FindChild(HTREEITEM parent, Key key) const;
    void Remember();
    void RememberExpanded(HTREEITEM first);
    void Expand(HTREEITEM first);
    bool SelectRemembered(bool nearest);
    HTREEITEM FindPath(const std::vector<Key>& path, bool nearest);
    std::vector<Key> PathOf(HTREEITEM item) const;
    void ExpandBelow(HTREEITEM first, UINT code);
    HTREEITEM FindBelow(HTREEITEM parent, const std::function<bool(const Node&)>& wanted) const;
    void SelectInProject(const std::function<bool(const Node&)>& wanted);

    static LRESULT CALLBACK TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data);

    HWND tree_ = nullptr;
    bool updating_ = false;
    bool gettingFocus_ = false;
    HTREEITEM dropTarget_ = nullptr; ///< Of a file that is dragged.
    ProjectGroup content_;
    const vc::Snapshot* states_ = nullptr;
    bool pictures_ = false; ///< The nodes show the states.
    std::vector<Node> nodes_; ///< An item's lParam is the index. Without the children.

    bool byName_ = false; ///< The order of the projects.
    Filter filter_;
    bool showsAll_ = true;             ///< The tree was built without a filter.
    size_t matches_ = 0;
    bool limited_ = false;
    std::vector<Key> selected_;        ///< The last selected node with those above it, from the top.
    std::wstring selectedProject_;     ///< The path of its project; empty if it has none.
    std::unordered_set<Key> expanded_; ///< From the last time without a filter.
};
