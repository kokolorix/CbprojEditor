#pragma once

#include <windows.h>
#include <commctrl.h>

#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "FormModel.h"
#include "FormProperties.h"
#include "FormView.h"
#include "PropertyGrid.h"
#include "TabStrip.h"
#include "TextFile.h"

/// The designer for form files: the form in the middle and, in a panel on the right, its structure above the
/// properties and events of what is selected. All of them show one text. A change replaces only the values that
/// it concerns, and the owner gets the new text; it then has to call Show() again.
class FormDesigner : private FormView::Owner, private PropertyGrid::Owner {
public:
    class Owner {
    public:
        /// Returns false if the change is not possible; the user knows why then.
        virtual bool OnFormEdit(const std::filesystem::path& file, const std::string& before, const std::string& after) = 0;
        /// See form::FindHeader and form::ReadBytes.
        virtual std::optional<std::filesystem::path> OnFindHeader(const std::filesystem::path& from,
                                                                  const std::wstring& include) = 0;
        virtual bool OnReadForm(const std::filesystem::path& file, std::string& bytes) = 0;
        /// The selection, its place or the zoom has changed.
        virtual void OnFormStatus() = 0;
        virtual void OnFormMessage(const std::wstring& text) = 0;
        /// The user wants to see the place of the selection in the text.
        virtual void OnShowFormText() = 0;

    protected:
        ~Owner() = default;
    };

    static constexpr int kMinStructure = 15; ///< Height of the structure, in percent of the panel.
    static constexpr int kMaxStructure = 85;

    static bool Register(HINSTANCE instance);
    bool Create(HWND parent, int viewId, int panelId, Owner& owner);
    HWND ViewHandle() const { return view_.Handle(); }
    HWND PanelHandle() const { return panel_; }

    /// Shows a form. For the one that is shown already the selection stays. A text with errors, or a binary form,
    /// is shown as a message.
    void Show(const std::filesystem::path& path, const std::string& bytes, bool editable);
    void Clear();
    /// Whether a form is shown, and not a message.
    bool HasForm() const { return model_.has_value(); }
    void SetVisible(bool view, bool panel);
    void MoveView(const RECT& area) { view_.Move(area); }
    void MovePanel(const RECT& area);
    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();
    /// Applies what is typed into a value.
    void FinishEdit() { grid_.FinishEdit(); }

    /// Selects the component whose text contains the place.
    void Reveal(const TextPosition& position);
    void Reveal(size_t offset);
    /// The place of the selection in the text; nothing if it is only in an ancestor.
    std::optional<TextPosition> SelectedPosition() const;

    /// For the status bar.
    std::wstring SelectionText() const;
    std::wstring Description() const;
    int Zoom() const { return view_.Zoom(); }
    void SetZoom(int percent) { view_.SetZoom(percent); }
    void ShowZoomMenu(POINT point);

    int StructureHeight() const { return structureHeight_; }
    void SetStructureHeight(int percent) { structureHeight_ = percent; }

private:
    /// A row of the structure.
    struct Node {
        form::Selection selection;
        std::wstring collection; ///< The property if the row stands for a collection.
        std::wstring text;
        int depth = 0;
        bool operator==(const Node&) const = default;
    };

    static LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void OnViewSelect(const form::Component& component) override;
    void OnViewPlace(const form::Component& component, const RECT& from, const RECT& to) override;
    void OnViewEnter() override;
    void OnViewMenu(POINT point) override { ShowMenu(point, false); }
    void OnViewStatus() override { owner_->OnFormStatus(); }
    std::wstring OnGridValue(const form::Row& row, const std::wstring& value) override;
    void OnGridExpand(const form::Row& row, bool expand) override;
    void OnGridReset(const form::Row& row) override;
    void OnGridDialog(const form::Row& row) override;
    void OnGridMenu(POINT point) override { ShowMenu(point, true); }
    void OnGridLeave() override { SetFocus(view_.Handle()); }
    void OnGridMessage(const std::wstring& text) override { owner_->OnFormMessage(text); }

    void ShowMenu(POINT point, bool property);
    void Select(form::Selection selection);
    void ShowRows();
    void ShowStructure();
    void AppendNodes(const form::Component& component, int depth, std::vector<Node>& nodes) const;
    void AppendItems(const form::Selection& owner, const std::vector<const dfm::Owner*>& layers, int depth,
                     std::vector<Node>& nodes) const;
    void SelectNode();
    bool Change(const std::vector<form::Assignment>& assignments);
    void LayoutPanel();
    RECT SplitterRect() const;
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    Owner* owner_ = nullptr;
    FormView view_;
    HWND panel_ = nullptr;
    HWND tree_ = nullptr;
    PropertyGrid grid_;
    TabStrip tabs_; ///< Properties and events.
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    int structureHeight_ = 35;
    bool dividing_ = false;
    int dragOffset_ = 0;

    std::filesystem::path path_;
    std::string bytes_;
    std::optional<form::Model> model_;
    std::wstring problem_;
    bool editable_ = false;
    form::Selection selection_;
    std::vector<Node> nodes_;
    std::vector<HTREEITEM> items_; ///< Of the nodes.
    bool updating_ = false;        ///< The tree selects a node by itself.
    std::set<std::wstring> expanded_;
};
