#pragma once

#include <windows.h>
#include <commctrl.h>

#include <string>
#include <vector>

#include "Icons.h"
#include "Project.h"

/// The tree view on the left, laid out like the Projects window of C++Builder.
class ProjectTree {
public:
    bool Create(HWND parent, int id);
    HWND Handle() const { return tree_; }

    void Show(const ProjectGroup& group);
    void Show(const Project& project);
    void Clear();
    void ExpandAll(bool expand);

    /// The properties of the selected node; empty if none is selected.
    const std::vector<PropertySection>& SelectedSections() const;
    /// True while Show() or Clear() runs; the selection changes on the way mean nothing.
    bool Updating() const { return updating_; }

    /// Answers TVN_GETINFOTIP with the full path of the node.
    void OnGetInfoTip(NMTVGETINFOTIPW& tip) const;

private:
    struct NodeInfo {
        std::wstring tip;
        std::vector<PropertySection> sections;
    };

    HTREEITEM Add(HTREEITEM parent, const std::wstring& text, Icon icon, std::wstring tip,
                  const std::vector<PropertySection>& sections, bool bold = false);
    HTREEITEM AddProject(HTREEITEM parent, const Project& project, bool active);
    void AddConfigurations(HTREEITEM parent, const std::vector<BuildConfiguration>& configurations,
                           const std::wstring& active);
    void AddOptionSets(HTREEITEM parent, const std::vector<OptionSet>& optionSets);
    void AddFile(HTREEITEM parent, const SourceFile& file);
    void ExpandBelow(HTREEITEM first, UINT code);

    HWND tree_ = nullptr;
    bool updating_ = false;
    std::vector<NodeInfo> nodes_; ///< An item's lParam is the index.
};
