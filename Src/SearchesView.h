#pragma once

#include <windows.h>
#include <commctrl.h>

#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "SavedSearches.h"

/// The tab with the saved searches, like the sessions in Beyond Compare: the automatically saved ones by day, and
/// below them the folders and searches of the user. The parameters of the selected one are below the tree.
class SearchesView {
public:
    class Owner {
    public:
        /// Shows the results of a search in its tab.
        virtual void OnRunSearch(const SearchParameters& search) = 0;

    protected:
        ~Owner() = default;
    };

    static bool Register(HINSTANCE instance);

    /// Hidden at first.
    bool Create(HWND parent, int id, std::filesystem::path file, Owner& owner);
    HWND Handle() const { return hwnd_; }

    /// Reads the file again if another window has changed it.
    void Show(bool show);
    void Move(const RECT& area);
    void ExpandAll(bool expand);
    /// Ends dragging an entry. Returns false if none is dragged.
    bool CancelDrop();

    /// The search in the other tabs, which can be saved; nothing if there is none.
    void SetCurrent(std::optional<SearchParameters> search);
    /// Saves that in the selected folder and lets the user type its name. The view has to be shown.
    void SaveCurrent();
    /// Adds a search to those that are saved automatically. Returns false if that is not possible now, since the
    /// user is working in the tree.
    bool AddRecent(const SearchParameters& search);

    void SetFont(HFONT font, UINT dpi);
    void SetIcons(HIMAGELIST icons);
    void ApplyTheme();

private:
    enum class Kind {
        AutoSaved, ///< Holds the days.
        Day,       ///< Holds the automatically saved searches.
        Recent,    ///< One of them.
        Folder,
        Search,
        Note, ///< A message.
    };

    struct Node {
        Kind kind = Kind::Note;
        unsigned id = 0;  ///< In searches_, for Recent, Folder and Search.
        std::wstring key; ///< The names from the root on; tells the same folder after the tree was built again.
    };

    enum Id { kSave = 100, kTree, kDetails };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    static LRESULT CALLBACK LabelProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    bool CreateControls();
    LRESULT OnNotify(NMHDR& header);
    void OnContextMenu(POINT point);
    void Layout();

    // The file
    void Reload();
    bool Save();
    bool Change(const std::function<bool()>& change, unsigned select = 0);

    // The tree
    void Rebuild(unsigned select);
    HTREEITEM Insert(HTREEITEM parent, Kind kind, const std::wstring& text, unsigned id, bool hasChildren = false);
    void InsertEntries(HTREEITEM parent, const std::vector<SearchEntry>& entries);
    const Node* NodeOf(HTREEITEM item) const;
    const Node* Selected() const { return NodeOf(TreeView_GetSelection(tree_)); }
    HTREEITEM ItemOf(unsigned id) const;
    unsigned SelectedFolder() const;
    const SearchParameters* SearchOf(const Node* node) const;
    void ShowDetails();

    // Commands
    void RunSelected();
    void AddAndName(SearchEntry entry, unsigned folder);
    void NewFolder();
    void SaveRecent();
    void ReplaceSelected();
    void RenameSelected() const;
    void DeleteSelected();
    int Ask(const std::wstring& text, UINT flags);

    // Dragging an entry to a folder
    void StartDrop(HTREEITEM item);
    std::optional<unsigned> DropFolderAt(POINT point, HTREEITEM& item) const;
    void Drag();
    void FinishDrop();

    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    Owner* owner_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND tree_ = nullptr;
    HFONT font_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    std::filesystem::path file_;
    std::filesystem::file_time_type fileTime_{}; ///< When it was read or written.
    std::wstring problem_; ///< Why the file cannot be read; it stays as it is then.
    SavedSearches searches_;
    std::optional<SearchParameters> current_;

    std::vector<Node> nodes_;       ///< An item's lParam is the index.
    std::set<std::wstring> closed_; ///< What the user has closed.
    std::set<std::wstring> opened_; ///< Days that the user has opened.
    bool building_ = false;         ///< The tree changes without the user.
    bool busy_ = false;             ///< A menu or a question is open.
    unsigned dragged_ = 0;          ///< The ID of the entry that is dragged, or 0.
    unsigned renamed_ = 0;          ///< The ID of the entry whose name was typed, until that is applied.
    std::wstring newName_;
};
