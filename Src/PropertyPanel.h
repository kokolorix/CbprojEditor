#pragma once

#include <windows.h>
#include <commctrl.h>

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Project.h"

/// The properties on the right: a list in sections and, below it, the selected value in full, since a
/// list cell cuts off long ones such as library lists. A click on a value lays an edit control over
/// the cell. Values with a position in the file can be changed in both places, the others only
/// be selected and copied.
class PropertyPanel {
public:
    /// The parent gets WM_COMMAND with this code after the user has changed values; TakeEdits() then
    /// returns them. The panel shows a new value only after the next Show().
    static constexpr int kEdited = 1;

    struct Edit {
        std::filesystem::path file;
        size_t position; ///< See Property::position.
        std::wstring value;
    };

    bool Create(HWND parent, int listId, int valueId);
    HWND ListHandle() const { return list_; }
    HWND ValueHandle() const { return value_; }

    /// The file is the project or the option set that the positions belong to; without it nothing can be changed. The
    /// selection stays if the properties are the same ones.
    void Show(const std::vector<PropertySection>& sections, const std::filesystem::path& file = {});
    void Select(const std::wstring& level, const std::wstring& name);
    /// The name of the selected property; empty without one.
    std::wstring SelectedName() const;
    /// Whether the focus is in the list or in a value.
    bool HasFocus() const;
    /// The selected property if it belongs to a level of the file and can be removed.
    const Property* Removable() const;

    /// Ends the input of a value as if the focus had left it.
    void FinishEdit();
    std::vector<Edit> TakeEdits() { return std::exchange(edits_, {}); }
    void SetFont(HFONT font, UINT dpi);
    /// Takes over the colors of the theme.
    void ApplyTheme();
    void Move(const RECT& area);
    void SetVisible(bool visible);

    /// Handles a notification of the list.
    void OnNotify(const NMHDR& header);

    /// Copies the value of the selected row. Does nothing without a selection.
    void CopyValue() const;
    /// Copies all properties as a JSON object with one object for each section.
    void CopyAllAsJson() const;

private:
    static LRESULT CALLBACK ListProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                     DWORD_PTR self);
    static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                     DWORD_PTR self);

    struct Row {
        size_t section;
        size_t property;
    };

    const Row* RowOf(int item) const;
    const Property* PropertyOf(int item) const;
    bool Editable(const Property& property) const;
    bool SameRows(const std::vector<PropertySection>& sections) const;
    void ShowValue(int item);
    void Commit(HWND edit, const std::optional<Property>& property);
    int SelectedItem() const;
    void OpenCell(int item);
    void CloseCell();
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND list_ = nullptr;
    HWND value_ = nullptr;
    HWND cell_ = nullptr; ///< The edit control over a value, hidden while not in use.
    UINT dpi_ = 0;
    std::vector<PropertySection> sections_;
    std::vector<Row> rows_; ///< An item's lParam is the index.
    std::filesystem::path file_;
    std::optional<Property> cellProperty_;  ///< What the edit control over a value changes.
    std::optional<Property> valueProperty_; ///< Likewise the one below the list.
    std::vector<Edit> edits_;
};
