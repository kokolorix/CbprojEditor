#pragma once

#include <windows.h>

#include <functional>
#include <vector>

#include "ProjectOptions.h"

/// A list view with names and values that are edited in place, for the entries of a text such as "Name=Value;Other=1".
class PairList {
public:
    struct Texts {
        const wchar_t* name;
        const wchar_t* value;
    };
    /// @param remove   The button that is enabled while a line is selected.
    /// @param changed  Called after the user has changed the entries.
    void Attach(HWND list, HWND remove, const Texts& columns, std::function<void()> changed);

    void Show(std::vector<options::Pair> pairs);
    const std::vector<options::Pair>& Pairs() const { return pairs_; }

    /// Adds a line and asks for its name.
    void Add();
    void Delete();
    /// Moves the selected line up or down.
    void Move(int step);
    /// Ends typing, if the user does.
    void Close(bool apply);

    /// For the notifications of the list. Returns false if it is none that matters.
    bool OnNotify(const NMHDR& header);

private:
    static LRESULT CALLBACK CellProc(HWND cell, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data);
    static LRESULT CALLBACK ListProc(HWND list, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data);

    int Selected() const;
    void Fill();
    void Changed();
    void Open(int row, int column);

    HWND list_   = nullptr;
    HWND remove_ = nullptr;
    HWND cell_   = nullptr; ///< Edits a name or a value, within the list.
    std::function<void()> changed_;
    std::vector<options::Pair> pairs_;
    int row_    = -1; ///< Of the cell.
    int column_ = 0;
};
