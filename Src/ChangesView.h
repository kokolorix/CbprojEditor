#pragma once

#include <windows.h>
#include <commctrl.h>

#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "VersionControl.h"

/// The page with the changed files of the working copies, by folder, like the Pending Changes of VisualSVN for Visual
/// Studio, with a toolbar for the commands.
class ChangesView {
public:
    class Owner {
    public:
        /// A changed file was clicked.
        virtual void OnChange(const std::filesystem::path& path) = 0;
        /// A button, or a double click, which stands for IDM_SVN_ITEM_DIFF. It is for the selection, if that matters.
        virtual void OnChangesCommand(int id) = 0;
        virtual bool CanRunChangesCommand(int id) const = 0;
        /// @param point  In screen coordinates.
        virtual void OnChangesMenu(POINT point) = 0;

    protected:
        ~Owner() = default;
    };

    /// What is selected: a file, a folder with changes below it, or a whole working copy.
    struct Selection {
        std::filesystem::path root;
        std::wstring path; ///< From the root; empty for the working copy.
        vc::State state = vc::State::Normal;
        bool folder = false;
    };

    ChangesView() = default;
    ChangesView(const ChangesView&) = delete;
    ChangesView& operator=(const ChangesView&) = delete;

    static bool Register(HINSTANCE instance);
    /// Hidden at first.
    bool Create(HWND parent, int id, Owner& owner);
    HWND Handle() const { return hwnd_; }

    void Show(bool show) { ShowWindow(hwnd_, show ? SW_SHOWNA : SW_HIDE); }
    void Move(const RECT& area);
    /// What is selected and closed stays, as far as it is still there.
    ///
    /// @param open  Whether there is a project at all.
    void Set(const std::vector<vc::WorkingCopy>& copies, bool open);
    /// Files that are not versioned, and those that are ignored. The others are always there.
    void ShowOthers(bool unversioned, bool ignored);
    std::optional<Selection> Selected() const;
    void UpdateButtons();

    void SetFont(HFONT font, UINT dpi);
    void SetIcons(HIMAGELIST icons, HIMAGELIST states);
    void ApplyTheme();

private:
    enum Id { kToolbar = 100, kTree };

    struct Node {
        size_t copy = kNone; ///< Index into copies_; kNone for a message.
        std::wstring path;   ///< See Selection.
        vc::State state = vc::State::Normal;
        bool folder = true;
    };
    static constexpr size_t kNone = static_cast<size_t>(-1);

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    bool CreateControls();
    LRESULT OnNotify(NMHDR& header);
    void OnContextMenu(POINT point);
    void Rebuild(const std::wstring& selected);
    HTREEITEM Insert(HTREEITEM parent, const std::wstring& text, int icon, Node node);
    void Layout();
    const Node* NodeOf(HTREEITEM item) const;
    std::wstring KeyOf(const Node& node) const;
    std::wstring SelectedKey() const;
    std::filesystem::path PathOf(const Node& node) const;
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    Owner* owner_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND toolbar_ = nullptr;
    HWND tree_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    bool open_ = false;
    bool unversioned_ = false; ///< See ShowOthers().
    bool ignored_ = false;
    bool building_ = false;         ///< The tree changes without the user.
    std::vector<vc::WorkingCopy> copies_;
    std::vector<Node> nodes_;       ///< An item's lParam is the index.
    std::set<std::wstring> closed_; ///< The folders that the user has closed, by KeyOf().
};
