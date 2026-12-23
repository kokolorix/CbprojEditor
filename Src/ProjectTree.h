#pragma once

#include <windows.h>
#include <commctrl.h>

#include <string>
#include <utility>
#include <vector>

#include "Icons.h"
#include "Project.h"

/// The tree view on the left, laid out like the Projects window of C++Builder.
class ProjectTree {
public:
    bool Create(HWND parent, int id);
    HWND Handle() const { return tree_; }

    /// The tree keeps the content. It adds the nodes below a project when that is first expanded,
    /// since a large group has more than a hundred thousand of them.
    void Show(ProjectGroup group);
    /// Adds the projects that are not there yet. Anything but a temporary group becomes one first.
    /// Returns how many were new.
    size_t Add(ProjectGroup more);
    void Clear();
    void ExpandAll(bool expand);

    const ProjectGroup& Content() const { return content_; }
    /// The properties of the selected node; empty if none is selected.
    const std::vector<PropertySection>& SelectedSections() const;
    /// The path of the selected node if it stands for a file, otherwise empty. It may contain
    /// MSBuild macros.
    const std::wstring& SelectedFile() const;
    /// True while Show() or Clear() runs; the selection changes on the way mean nothing.
    bool Updating() const { return updating_; }

    /// For TVN_ITEMEXPANDING: adds the nodes below a project.
    void OnItemExpanding(const NMTREEVIEWW& change);
    /// Answers TVN_GETINFOTIP with the full path of the node.
    void OnGetInfoTip(NMTVGETINFOTIPW& tip) const;

private:
    struct NodeInfo {
        std::wstring tip;
        const std::vector<PropertySection>* sections; ///< In content_; nullptr if there are none.
        const std::wstring* file = nullptr; ///< In content_; the path if the node is a file to look at.
        const Project* pending = nullptr; ///< The project whose nodes are not added yet.
    };

    HTREEITEM AddItem(HTREEITEM parent, const std::wstring& text, Icon icon, std::wstring tip,
                  const std::vector<PropertySection>* sections, bool bold = false);
    HTREEITEM AddProject(HTREEITEM parent, const Project& project, bool active);
    void Populate(HTREEITEM item);
    const NodeInfo* Info(HTREEITEM item) const;
    NodeInfo* Info(HTREEITEM item) { return const_cast<NodeInfo*>(std::as_const(*this).Info(item)); }
    void AddConfigurations(HTREEITEM parent, const std::vector<BuildConfiguration>& configurations,
                           const std::wstring& active);
    void AddOptionSets(HTREEITEM parent, const std::vector<OptionSet>& optionSets);
    void AddFile(HTREEITEM parent, const SourceFile& file);
    void AddFiles(HTREEITEM parent, const std::vector<SourceFile>& files);
    void ExpandBelow(HTREEITEM first, UINT code);

    HWND tree_ = nullptr;
    bool updating_ = false;
    ProjectGroup content_;
    std::vector<NodeInfo> nodes_; ///< An item's lParam is the index.
};
