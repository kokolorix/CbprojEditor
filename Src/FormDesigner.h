#pragma once

#include <windows.h>
#include <commctrl.h>

#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "DocWiki.h"
#include "FormEdit.h"
#include "FormItems.h"
#include "FormModel.h"
#include "FormProperties.h"
#include "FormView.h"
#include "PaletteView.h"
#include "ProjectUses.h"
#include "PropertyGrid.h"
#include "TabStrip.h"
#include "TextFile.h"
#include "Unit.h"

/// The designer for form files: the form in the middle and, in a panel on the right, its structure above the
/// properties and events of what is selected. All of them show one text. A change replaces only the values that
/// it concerns, and the owner gets the new text; it then has to call Show() again. New components come from the
/// palette, and the class in the header follows.
class FormDesigner : private FormView::Owner, private PropertyGrid::Owner, private PaletteView::Owner {
public:
    /// Another file that changes together with the form.
    struct FormFile {
        std::filesystem::path path;
        std::string before;
        std::string after;
    };

    /// What another name of the form means for the projects.
    struct FormRename {
        std::vector<FormFile> files;      ///< The projects that have it and their main sources.
        std::vector<code::FileUses> uses; ///< Where others name it, which stay as they are.
    };

    class Owner {
    public:
        /// All of it is undone in one step. Returns false if the change is not possible; the user knows why then.
        virtual bool OnFormEdit(const std::filesystem::path& file, const std::string& before, const std::string& after,
                                const std::vector<FormFile>& others) = 0;
        /// Where other files of the projects use components of the form, see code::FindInFiles().
        virtual std::vector<code::FileUses> OnFindUses(const std::filesystem::path& form, const std::string& className,
                                                       const std::string& variable,
                                                       const std::vector<std::string>& members) = 0;
        /// Throws xml::Error if the form cannot have the name.
        virtual FormRename OnRenameForm(const std::filesystem::path& form, const unit::Form& from, const unit::Form& to) = 0;
        /// The user wants to go on in the header or the source of the form.
        ///
        /// @param position  In the bytes of the file.
        virtual void OnShowCode(const std::filesystem::path& file, size_t position) = 0;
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

    /// What the Edit menu does with the components, in the order of the commands from IDM_FORM_ALIGN_GRID on.
    enum class Command {
        AlignToGrid,
        BringToFront,
        SendToBack,
        Align,
        Size,
        Scale,
        TabOrder,
        CreationOrder,
        FlipAll,
        FlipSelected,
        Lock,        ///< The owner keeps this one and the next, see SetLocked() and ShowNonVisual().
        HideNonVisual,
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
    void SetViewFont(HFONT font, UINT dpi) { view_.SetFont(font, dpi); }
    void SetPanelFont(HFONT font, UINT dpi);
    void ApplyTheme();
    /// Applies what is typed into a value.
    void FinishEdit() { grid_.FinishEdit(); }

    /// Selects the component whose text contains the place.
    void Reveal(const TextPosition& position);
    void Reveal(size_t offset);
    /// The place of the selection in the text; nothing if it is only in an ancestor.
    std::optional<TextPosition> SelectedPosition() const;

    /// What the online help has about the property with the focus, or about what is selected.
    docwiki::Topic HelpTopic() const;

    /// For the status bar.
    std::wstring SelectionText() const;
    std::wstring Description() const;
    int Zoom() const { return view_.Zoom(); }
    void SetZoom(int percent) { view_.SetZoom(percent); }
    void ShowZoomMenu(POINT point);

    /// See FormView::SetAids.
    void SetAids(bool grid, bool guidelines) { view_.SetAids(grid, guidelines); }

    void SetLocked(bool locked);
    void ShowNonVisual(bool show) { view_.ShowIcons(show); }
    /// Whether the command does something with the selection.
    bool CanRun(Command command);
    void Run(Command command);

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
    static LRESULT CALLBACK FilterProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    static LRESULT CALLBACK TreeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void OnViewSelect(const form::Components& components) override;
    void OnViewSelectItem(const form::ActionItem& item) override;
    void OnViewPlace(const std::vector<FormView::Place>& places) override;
    void OnViewCreate(const form::Component& wanted, const RECT& place, bool keep) override;
    void OnViewToolCancelled() override { ReleaseTool(); }
    void OnViewCommand(FormView::Command command) override;
    void OnViewOpen(const form::Component& component) override;
    void OnViewEnter() override;
    void OnViewMenu(POINT point) override { ShowMenu(point, false); }
    void OnViewStatus() override { owner_->OnFormStatus(); }
    std::wstring OnGridValue(const form::Row& row, const std::wstring& value) override;
    void OnGridExpand(const form::Row& row, bool expand) override;
    void OnGridReset(const form::Row& row) override;
    void OnGridDialog(const form::Row& row) override;
    void OnGridOpen(const form::Row& row) override;
    void OnGridMenu(POINT point) override { ShowMenu(point, true); }
    void OnGridLeave() override { SetFocus(view_.Handle()); }
    void OnGridMessage(const std::wstring& text) override { owner_->OnFormMessage(text); }

    void OnPaletteChoose(const vcl::Creation& component) override;
    void OnPaletteAdd(const vcl::Creation& component) override;
    void OnPaletteLeave() override;

    /// The unit of the form.
    struct Code {
        std::string className;
        std::string variable;
        std::filesystem::path header;
        std::filesystem::path source;
        std::string headerBytes;
        std::string sourceBytes;
        bool hasSource = false;
    };
    // These throw xml::Error with the reason if something is not possible.
    Code ReadCode() const;
    bool Commit(const form::Changed& changed, const Code& code, const std::string& header, const std::string& source,
                std::vector<FormFile> others = {});
    form::Taken TakenNames(const Code& code, const form::Component* except = nullptr) const;
    void Add(const vcl::Creation& component, const form::Component& wanted, const std::optional<RECT>& place);
    void Delete(bool ask);
    void Rename(const form::Component& component, const std::wstring& name);
    /// The form itself, with its class.
    void RenameForm(const std::wstring& name);
    bool AskRename(const std::wstring& from, const std::wstring& to, const std::vector<code::FileUses>& other,
                   const std::vector<code::FileUses>& present) const;
    void RenameMethod(const std::wstring& method, const std::wstring& name);
    /// The header and the source with a new name for a member; nothing if the user does not want it after all.
    std::optional<std::pair<std::string, std::string>> RenameInCode(const Code& code, const std::wstring& from,
                                                                    const std::wstring& to);
    void Copy();
    void Paste();
    void MoveInto(const form::Component& wanted);
    void OpenEvent(const form::Row& row, std::wstring name);
    void OpenDefaultEvent();

    /// Something that the context menu adds or moves.
    struct ItemCommand {
        std::wstring text;
        std::wstring menu; ///< The one that it is in, if it is not the first level.
        std::function<void()> run;
    };
    /// What can be added at the selection. The first one is for Ins.
    std::vector<ItemCommand> AddCommands();
    /// The selected component if it has images that EditSelectedImages() can change.
    const form::Component* SelectedImages() const;
    void EditSelectedImages();
    void AddMenuItem(const form::Component& host, size_t place, bool separator);
    void AddAction(const form::Component& list, const vcl::StandardAction* standard);
    void AddEntry(const form::Entry& entry, const form::Component& host, size_t place);
    void ChangeItems(const std::function<form::Changed()>& change);
    std::set<size_t> SelectedItems() const;
    std::vector<size_t> MovedOrder(bool up) const;
    bool CanMoveItems(bool up) const;
    void MoveItems(bool up);
    /// The first caption of an entry of a menu also names it.
    bool NameByCaption(const form::Row& row, const std::wstring& caption);
    bool ShowMethod(const Code& code, const std::string& method);
    void ShowInherited(const form::Method& method);

    form::Model Load(const std::string& bytes) const;
    void Try(const std::function<void()>& command);
    bool Ask(const std::wstring& question) const;
    std::wstring ClipboardText() const;
    void StartRename();
    void ReleaseTool();

    /// Those in the same parent as the first one, with their places.
    std::vector<form::Placed> PlacedSelection() const;
    void Reorder(const std::function<std::string()>& change);
    void AskOrder(Command command);
    void ShowMenu(POINT point, bool property);
    void Select(form::Selection selection, std::vector<form::Path> others = {}, std::set<size_t> items = {});
    /// Marks the selection in the form.
    void ShowSelection();
    void SelectComponents(const form::Components& components);
    /// What is selected, the first one in front.
    form::Components Selected() const;
    bool Several() const { return !others_.empty(); }
    /// Ctrl+click or Shift+click in the structure.
    void ExtendSelection(HTREEITEM item, bool range);
    const Node* NodeOf(HTREEITEM item) const;
    LRESULT OnTreeDraw(NMTVCUSTOMDRAW& draw) const;
    void ShowRows();
    std::wstring FilterText() const;
    /// Removes the filter if it hides the row.
    void NeedRow(const std::wstring& path);
    void ShowStructure();
    void AppendNodes(const form::Component& component, int depth, std::vector<Node>& nodes) const;
    void AppendItems(const form::Selection& owner, const std::vector<const dfm::Owner*>& layers, int depth,
                     std::vector<Node>& nodes) const;
    void SelectNode();
    /// What the user enters for a row, for each of the selected components with its own row.
    using MakeAssignments = std::function<std::vector<form::Assignment>(const form::Target& target, const form::Row& row)>;
    std::vector<form::Change> ForSelected(const form::Row& row, const MakeAssignments& make) const;
    bool Change(std::vector<form::Change> changes);
    /// Adds what follows from a place or a size that is entered as a value.
    void Follow(std::vector<form::Change>& changes);
    void ShowPage();
    void LayoutPanel();
    /// The component under the mouse while others are dragged in the structure.
    const form::Component* DropTarget(POINT point) const;
    void FinishDrop(bool apply);
    /// What a dialog belongs to: the main window, or that of the panel if it has one of its own and the focus.
    HWND Window() const;
    RECT SplitterRect() const;
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    Owner* owner_ = nullptr;
    FormView view_;
    HWND panel_ = nullptr;
    HWND tree_ = nullptr;
    PropertyGrid grid_;
    PaletteView palette_; ///< In place of the grid.
    enum Tab { kPropertiesTab, kEventsTab, kPaletteTab };
    TabStrip tabs_;         ///< Above the page.
    HWND filter_ = nullptr; ///< Beside the tabs if there is room, otherwise below them. The palette has its own.
    const vcl::Creation* tool_ = nullptr; ///< What the next click on the form adds.
    bool dropping_ = false;               ///< Components are dragged in the structure.
    static constexpr UINT kJumpMessage = WM_APP + 1;
    std::pair<std::filesystem::path, size_t> jump_; ///< Where that goes.
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    int structureHeight_ = 35;
    bool dividing_ = false;
    int dragOffset_ = 0;

    std::filesystem::path path_;
    std::string bytes_;
    std::optional<form::Model> model_;
    std::wstring problem_;
    bool editable_ = false;
    bool locked_ = false;
    form::Selection selection_;
    std::vector<form::Path> others_; ///< The other ones of several components.
    std::set<size_t> otherItems_;    ///< Likewise of several items in one collection.
    std::vector<Node> nodes_;
    std::vector<HTREEITEM> items_; ///< Of the nodes.
    bool updating_ = false;        ///< The tree selects a node by itself.
    std::set<std::wstring> expanded_;
};
