#pragma once

#include <windows.h>
#include <commctrl.h>

#include <filesystem>
#include <string>
#include <vector>

/// The page with the files that the user works on, like the Working Files List for Visual Studio: the open ones and
/// those with changes that are not saved yet, by project, with a field that filters them.
class WorkingFilesView {
public:
    class Owner {
    public:
        /// @param focus  The file is to get the focus.
        virtual void OnWorkingFile(const std::filesystem::path& path, bool focus) = 0;
        virtual void OnCloseWorkingFile(const std::filesystem::path& path) = 0;
        /// @param point  In screen coordinates.
        virtual void OnWorkingFileMenu(const std::filesystem::path& path, POINT point) = 0;

    protected:
        ~Owner() = default;
    };

    struct Entry {
        std::filesystem::path path;
        std::wstring title;   ///< The full name, also in an archive.
        std::wstring project; ///< The heading; empty for a file that belongs to none.
        bool modified = false;
        bool open = true;     ///< Has a tab.
        bool active = false;  ///< Is the one that is shown.

        bool operator==(const Entry&) const = default;
    };

    WorkingFilesView() = default;
    ~WorkingFilesView();
    WorkingFilesView(const WorkingFilesView&) = delete;
    WorkingFilesView& operator=(const WorkingFilesView&) = delete;

    static bool Register(HINSTANCE instance);
    /// Hidden at first.
    bool Create(HWND parent, int id, Owner& owner);
    HWND Handle() const { return hwnd_; }

    void Show(bool show) { ShowWindow(hwnd_, show ? SW_SHOWNA : SW_HIDE); }
    void Move(const RECT& area);
    /// In any order.
    void Set(std::vector<Entry> entries);
    void FocusFilter() const;
    /// Clears the field. Returns false if it is empty.
    bool OnEscape();

    void SetFont(HFONT font, UINT dpi);
    void SetIcons(HIMAGELIST icons);
    void ApplyTheme();

private:
    enum Id { kFilter = 100, kTree };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    static LRESULT CALLBACK TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    bool CreateControls();
    LRESULT OnNotify(NMHDR& header);
    LRESULT OnCustomDraw(const NMTVCUSTOMDRAW& draw) const;
    void OnContextMenu(POINT point);
    void Rebuild();
    void SelectActive();
    void Layout();
    const Entry* EntryOf(HTREEITEM item) const;
    const Entry* EntryAt(POINT point) const;
    void Choose(const Entry* entry, bool focus);
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    Owner* owner_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND edit_ = nullptr;
    HWND tree_ = nullptr;
    HFONT font_ = nullptr;
    HFONT bold_ = nullptr; ///< Of the active file.
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    std::vector<Entry> entries_;  ///< By heading and name. An item's lParam is the index, or -1 for a heading.
    std::vector<std::wstring> folders_; ///< Of each entry, as the item shows it after the name.
    std::vector<HTREEITEM> items_;      ///< Of each entry; nullptr if the filter hides it.
    std::filesystem::path pressed_;     ///< With the middle button.
};
