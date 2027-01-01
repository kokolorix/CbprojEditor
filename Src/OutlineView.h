#pragma once

#include <windows.h>
#include <commctrl.h>

#include <map>
#include <string>
#include <vector>

#include "Outline.h"

/// The page with the structure of the C++ file that is shown, like the VA Outline of Visual Assist: what it declares in
/// the order of the text, the methods of a class below a node of their own, with a field that filters them. Dragging an
/// item, or Alt+Up and Alt+Down, moves it in the file together with its comment.
class OutlineView {
public:
    class Owner {
    public:
        /// All of them are for an item of the outline that was set last.
        ///
        /// @param focus  The file is to get the focus.
        virtual void OnOutlineItem(size_t item, bool focus) = 0;
        virtual void OnSelectOutlineItem(size_t item) = 0;
        /// It is to go before or behind another one.
        virtual void OnMoveOutlineItem(size_t item, size_t target, bool after) = 0;
        /// Something to tell, such as why an item cannot be moved; empty if that is over.
        virtual void OnOutlineNote(const std::wstring& text) = 0;
        virtual void OnOutlineComments(bool show) = 0;

    protected:
        ~Owner() = default;
    };

    OutlineView() = default;
    ~OutlineView();
    OutlineView(const OutlineView&) = delete;
    OutlineView& operator=(const OutlineView&) = delete;

    static bool Register(HINSTANCE instance);
    /// Hidden at first.
    bool Create(HWND parent, int id, Owner& owner);
    HWND Handle() const { return hwnd_; }

    void Show(bool show);
    void Move(const RECT& area);
    /// @param file  Whose outline it is; what is collapsed stays for the same one.
    void Set(const std::wstring& file, outline::Outline outline);
    const outline::Outline& Content() const { return outline_; }
    /// The place in the text, whose item is bold. Without the focus it is selected as well.
    ///
    /// @param select  Also with the focus.
    void SetCaret(size_t position, bool select = false);
    void ShowComments(bool show);
    void FocusFilter() const;
    /// Ends dragging an item. Returns false if none is dragged.
    bool CancelDrop();
    /// Clears the field. Returns false if it is empty already.
    bool OnEscape();

    void SetFont(HFONT font, UINT dpi);
    void SetIcons(HIMAGELIST icons);
    void ApplyTheme();

private:
    enum Id { kFilter = 100, kTree };

    /// What the tree shows: an item, or a heading for several ones that follow each other.
    struct Row {
        size_t item = 0;       ///< Of a heading the first one below it.
        size_t last = 0;       ///< Of a heading the last one.
        bool heading = false;
        std::wstring text;
        std::wstring comment;  ///< Gray behind the text.
        std::wstring key;      ///< For whether it is open.
        size_t parent = outline::kNone; ///< A row.
        bool shown = false;
        HTREEITEM handle = nullptr;
    };
    struct Drop {
        size_t target = outline::kNone; ///< An item; kNone if there is no place for it.
        bool after = false;
        HTREEITEM mark = nullptr; ///< The line is before or behind this one.
        bool markAfter = false;
        std::wstring problem;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    static LRESULT CALLBACK TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    bool CreateControls();
    LRESULT OnNotify(NMHDR& header);
    LRESULT OnCustomDraw(const NMTVCUSTOMDRAW& draw) const;
    void OnContextMenu(POINT point);
    void Layout();

    void ReadRows();
    void ReadRows(size_t parent, size_t row, const std::wstring& key, const std::vector<std::vector<size_t>>& children);
    void AddRow(Row row, size_t parent, const std::wstring& key);
    void Rebuild();
    void ShowCurrent(bool select);
    void ExpandAll(bool expand);
    bool OpenAtFirst(const Row& row) const;
    std::wstring TipOf(const Row& row) const;

    const Row* RowOf(HTREEITEM item) const;
    const Row* RowAt(POINT point) const;
    const Row* Selected() const { return RowOf(TreeView_GetSelection(tree_)); }
    void MoveSelected(bool down);

    void StartDrop(HTREEITEM item);
    Drop DropAt(POINT point) const;
    void Drag();
    void FinishDrop();

    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    Owner* owner_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND edit_ = nullptr;
    HWND tree_ = nullptr;
    HFONT font_ = nullptr;
    HFONT bold_ = nullptr; ///< Of the item at the caret.
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    std::wstring file_;
    outline::Outline outline_;
    std::vector<Row> rows_;              ///< A tree item's lParam is the index.
    std::vector<size_t> rowOfItem_;      ///< kNone for what is not shown.
    std::map<std::wstring, bool> open_;  ///< What the user has opened or closed, by its key.
    bool building_ = false;
    bool comments_ = true;
    size_t caret_ = 0;
    size_t current_ = outline::kNone;    ///< The row at the caret.
    size_t dragged_ = outline::kNone;    ///< The item.
    std::wstring note_;                  ///< The last one while dragging.
};
