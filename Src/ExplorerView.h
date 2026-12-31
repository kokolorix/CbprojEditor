#pragma once

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "ExplorerScan.h"
#include "Project.h"
#include "SavedSearches.h"
#include "Settings.h"
#include "TextFile.h"
#include "ZipArchive.h"

/// A file or folder on disk, or an entry of a ZIP archive.
struct ExplorerItem {
    std::filesystem::path file; ///< The item, or the archive that it is in.
    std::wstring entry;         ///< Its path in the archive, separated by '/'; empty if it is not in one.
    bool folder = false;

    /// The path; that of an entry continues the one of its archive.
    std::wstring Title() const;
    /// The path on disk; an entry is unpacked into a temporary folder. Returns an empty path and the
    /// reason if that fails.
    std::filesystem::path OnDisk(uint64_t maxSize, std::wstring& problem) const;
    /// Path, size and time for the list of properties.
    std::vector<PropertySection> Properties() const;
};

/// Opens a window of the Windows Explorer with the file or folder selected, without waiting for
/// it. Returns false if the path is not there.
bool ShowInFileExplorer(const std::filesystem::path& path);

/// The tree of folders and ZIP archives, taken over from ClipWatch: with a filter for file names, a
/// search in the files and, for both, the choice between a tree and a flat list.
///
/// Its roots are the folders of the open projects, until the user chooses others, by dropping them
/// or with the context menu. Folders and archives are read when they are expanded.
class ExplorerView {
public:
    class Owner {
    public:
        /// Another item is selected, a moment ago; with @p focus the file is to get the focus.
        virtual void OnExplorerSelection(bool focus) = 0;
        /// A field or the tree has got the focus.
        virtual void OnExplorerFocus() = 0;
        virtual void OnOpenProjects(std::vector<std::filesystem::path> files, bool add) = 0;
        /// Other items match now, or there is nothing to match any more, see Search().
        virtual void OnExplorerSearch() = 0;
        /// The user wants to keep the search.
        virtual void OnSaveSearch() = 0;

    protected:
        ~Owner() = default;
    };

    static bool Register(HINSTANCE instance);

    /// Hidden at first; the roots are read when it is shown.
    bool Create(HWND parent, int id, const Settings::Explorer& settings, Owner& owner);
    HWND Handle() const { return hwnd_; }

    void Show(bool show);
    void Move(const RECT& area);
    /// The roots, unless the user has chosen others.
    void SetProjectFolders(std::vector<std::filesystem::path> folders);
    /// Opens the folders down to the file and selects it, without telling the owner. Returns false if
    /// it is not below one of the roots, or while the tree shows only what matches.
    bool Select(const std::filesystem::path& path);
    /// Reads everything again.
    void Refresh();
    void CollapseAll();

    /// The selected items, several with Ctrl or Shift.
    std::vector<ExplorerItem> Selection() const;
    /// Where the selected line of the search is in its file.
    std::optional<TextPosition> SelectedPosition() const;

    void FocusFilter() const;
    void FocusSearch() const;
    /// What the fields and buttons say now; nothing if both fields are empty.
    std::optional<SearchParameters> Search() const;
    /// Sets them and shows what matches. Without folders of its own the search is in those of the projects.
    void SetSearch(const SearchParameters& search);
    /// Stops the scan that is running and keeps what it has found. Otherwise clears the field with the focus.
    void OnEscape();

    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();

private:
    enum class Kind {
        Folder,
        File,
        Archive,       ///< A ZIP file, which opens like a folder.
        ArchiveFolder, ///< In an archive.
        ArchiveFile,   ///< In an archive.
        Match,         ///< A line found by the search, below its file.
        Note,          ///< A message.
    };

    struct Node {
        Kind kind = Kind::File;
        std::filesystem::path file; ///< See ExplorerItem.
        std::wstring entry;
        bool populated = false;     ///< Its children are in the tree.
        bool root = false;
        ExplorerScan::Match match;  ///< For Kind::Match.
        size_t detail = 0;          ///< In the flat list, where the folder starts in the text; 0 without one.
        HTREEITEM last = nullptr;   ///< Its last child, so that the tree need not look for it.
    };

    struct Archive {
        Zip::Directory directory;
        Zip::Tree tree;
    };

    struct Scan;

    enum Id {
        kFilter = 100,
        kFilterCase, ///< The options, which are push buttons, in the order of the Tab key.
        kFilterRegex,
        kFlat,
        kSearch,
        kSearchCase,
        kSearchWord,
        kSearchRegex,
        kStatus,
        kTree,
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    static LRESULT CALLBACK TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    bool CreateControls();
    void OnCommand(int id, int code);
    void OnFieldChanged(int id);
    bool ClearField();
    LRESULT OnNotify(NMHDR& header);
    LRESULT OnCustomDraw(NMTVCUSTOMDRAW& draw) const;
    void OnGetInfoTip(NMTVGETINFOTIPW& tip) const;
    void OnContextMenu(POINT point);
    void OnDropFiles(HDROP drop);
    bool OnTreeClick(POINT point, WPARAM keys);
    void Layout();

    // The tree
    void Rebuild();
    void ShowRoots();
    void DeleteItems();
    HTREEITEM Insert(HTREEITEM parent, Kind kind, const std::wstring& text, std::filesystem::path file,
                     std::wstring entry, bool expanded = false);
    void InsertNote(HTREEITEM parent, const std::wstring& text) { Insert(parent, Kind::Note, text, {}, {}); }
    void Populate(HTREEITEM item);
    void PopulateFolder(HTREEITEM item, const std::filesystem::path& folder);
    void PopulateArchive(HTREEITEM item, const Node& node);
    Node* NodeOf(HTREEITEM item) const;
    const Archive& ArchiveOf(const std::filesystem::path& file);
    int IconOf(Kind kind, const std::wstring& name, bool open);
    void SetRoots(std::vector<std::filesystem::path> roots, bool chosen);

    // Filter and search
    ExplorerScan::Query MakeQuery() const;
    void StartScan();
    void CancelScan();
    void ShowHits();
    HTREEITEM AddHit(const ExplorerScan::Hit& hit);
    void AddMatch(HTREEITEM file, const ExplorerScan::Match& match);
    void UpdateStatus();
    void SetStatus(const std::wstring& text, bool problem);

    // Selection
    std::vector<HTREEITEM> SelectedItems() const;
    void ClearExtraSelection();
    void ToggleExtra(HTREEITEM item);
    void SelectRange(HTREEITEM to);
    std::optional<ExplorerItem> ItemOf(HTREEITEM item) const;
    void NotifySelection(bool focus);
    void CopySelection() const;
    enum class PathKind { Name, Relative, Full };
    void CopyPaths(PathKind kind) const;
    std::wstring RelativePath(const ExplorerItem& item) const;
    void ShowSelectionInFileExplorer() const;
    void RemoveMissing();
    void AskForFolders();

    std::wstring Text(int id) const;
    bool Checked(int id) const { return IsDlgButtonChecked(hwnd_, id) == BST_CHECKED; }
    void SaveSettings() const;
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    Owner* owner_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND tree_ = nullptr;
    HWND tips_ = nullptr;
    HFONT font_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    std::map<std::wstring, int> icons_; ///< Indices into the image list of Windows, by extension.

    std::vector<std::filesystem::path> projectFolders_;
    std::vector<std::filesystem::path> roots_;
    bool chosen_ = false;   ///< The user has chosen the roots.
    bool outdated_ = true;  ///< The tree is to be filled when the view is shown.

    std::vector<std::unique_ptr<Node>> nodes_; ///< An item's lParam points to its node.
    std::map<std::filesystem::path, Archive> archives_;
    std::vector<HTREEITEM> extra_; ///< Selected in addition to the caret.
    HTREEITEM anchor_ = nullptr;   ///< Where a range starts.
    bool selecting_ = false;       ///< The selection changes without the user.

    bool scanMode_ = false; ///< The tree shows what matches, not everything.
    bool stopped_ = false;  ///< The user has stopped the scan.
    std::shared_ptr<Scan> scan_;         ///< The one that is running, or whose hits are not all shown yet.
    std::deque<ExplorerScan::Hit> hits_; ///< Taken from it, but not shown yet.
    HTREEITEM hitItem_ = nullptr;        ///< Of the first of these, once it is in the tree.
    size_t hitMatches_ = 0;              ///< The matches of that one that are in the tree.
    bool measured_ = false;              ///< The tree has measured its items since they need a scroll bar.
    std::map<std::wstring, HTREEITEM> scanItems_; ///< Those made for the hits so far, by root and path.
    ExplorerScan::Summary summary_;
    size_t shownFiles_ = 0;
    size_t shownFolders_ = 0;
    size_t shownMatches_ = 0;
    bool problem_ = false; ///< The status is an error.
};
