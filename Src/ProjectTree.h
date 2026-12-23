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

    /// Answers TVN_GETINFOTIP with the full path of the node.
    void OnGetInfoTip(NMTVGETINFOTIPW& tip) const;

private:
    HTREEITEM Add(HTREEITEM parent, const std::wstring& text, Icon icon, std::wstring tip, bool bold = false);
    HTREEITEM AddProject(HTREEITEM parent, const Project& project, bool active);
    void AddConfigurations(HTREEITEM parent, const std::vector<BuildConfiguration>& configurations,
                           const std::wstring& active);
    void AddFile(HTREEITEM parent, const SourceFile& file);
    void ExpandBelow(HTREEITEM first, UINT code);

    HWND tree_ = nullptr;
    std::vector<std::wstring> tips_; ///< The tooltips; an item's lParam is the index.
};
