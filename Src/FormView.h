#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <utility>

#include "FormArrange.h"
#include "FormLayout.h"
#include "FormModel.h"
#include "FormPainter.h"
#include "FormPlacing.h"
#include "Guidelines.h"

/// Shows a form as the designer of C++Builder does, with handles around the selected components. The mouse
/// and the arrow keys move them and change their size. The view changes nothing itself, it tells its owner.
class FormView {
public:
    using Place = form::Place;

    enum class Command { Delete, Cut, Copy, Paste, Rename, ToggleIcons };

    class Owner {
    public:
        /// The first one is what the others follow, for example in the status bar.
        virtual void OnViewSelect(const form::Components& components) = 0;
        /// Something on a ribbon or a toolbar, which an item of an action manager stands for.
        virtual void OnViewSelectItem(const form::ActionItem& item) = 0;
        virtual void OnViewPlace(const std::vector<Place>& places) = 0;
        /// A component of the palette goes here, see SetTool().
        ///
        /// @param wanted  What is under the mouse.
        /// @param place   In the client area of the form, without a size after a click.
        /// @param keep    There will be another one.
        virtual void OnViewCreate(const form::Component& wanted, const RECT& place, bool keep) = 0;
        /// Escape instead of that.
        virtual void OnViewToolCancelled() = 0;
        virtual void OnViewCommand(Command command) = 0;
        /// A double click.
        virtual void OnViewOpen(const form::Component& component) = 0;
        /// Enter: on to the properties.
        virtual void OnViewEnter() = 0;
        /// At a point on the screen.
        virtual void OnViewMenu(POINT point) = 0;
        /// The zoom, or the place while something is moved.
        virtual void OnViewStatus() = 0;

    protected:
        ~Owner() = default;
    };

    static constexpr int kMinZoom = 25; ///< In percent.
    static constexpr int kMaxZoom = 400;

    static bool Register(HINSTANCE instance);
    bool Create(HWND parent, int id, Owner& owner);
    HWND Handle() const { return hwnd_; }

    /// The model has to stay until the next call. For the same form the place and the shown pages stay.
    void Show(const form::Model& model, bool same);
    /// Shows a text instead of a form.
    void ShowProblem(const std::wstring& problem);
    /// Forgets the model.
    void Clear();
    /// Shows the page that the first one is on.
    void Select(const form::Components& components);
    /// Marks an item on a bar and shows its page. Returns false if there is none, and nothing is marked then.
    bool MarkItem(const form::Component* manager, const std::vector<std::pair<std::wstring, size_t>>& path);
    void SetEditable(bool editable) { editable_ = editable; }
    /// The mouse now shows where a new component of the class goes, until ClearTool().
    void SetTool(const std::wstring& className);
    void ClearTool();
    /// The dots of the grid, and the lines where controls line up. Without the dots the grid is still there.
    void SetAids(bool grid, bool guidelines);
    /// The mouse and the keys then neither move nor resize anything.
    void SetLocked(bool locked);
    /// Whether the components that are not visual are shown.
    void ShowIcons(bool show);
    /// Where the children of a component are, from the corner of the client area of the form; nothing if it is not
    /// shown.
    std::optional<RECT> ClientOf(const form::Component& component) const;
    SIZE Measure(const form::Component& component, const std::wstring& text) { return painter_.Measure(component, text); }

    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();
    void Move(const RECT& area);
    void SetVisible(bool visible) { ShowWindow(hwnd_, visible ? SW_SHOWNA : SW_HIDE); }

    /// 100 is the size that the form has when it runs on this monitor.
    int Zoom() const { return zoom_; }
    void SetZoom(int percent);
    /// Place and size of a component as shown, also while it is moved; nothing if it has none.
    std::optional<RECT> BoundsOf(const form::Component& component) const;
    /// Likewise with what can be changed about that, also if the controls are locked.
    std::optional<form::Placed> PlacedOf(const form::Component& component) const;
    /// All of the form, with the pages that are behind and what is hidden.
    form::Layout Whole() { return form::Layout(*model_, pages_, Measuring(), {}, true); }
    form::Layout::Measure Measuring();
    /// The page of a page control that is shown; nullptr if it has none.
    const form::Component* ActivePage(const form::Component& pageControl) const { return layout_.ActivePage(pageControl); }
    /// The size that the component can have, for the form that of its client area.
    form::Limits LimitsOf(const form::Component& component) const { return layout_.LimitsOf(component); }
    /// Applies places together with all that follows from them. The caller then changes the form accordingly.
    form::Placing Arrange(const std::vector<Place>& places);

private:
    enum Edge {
        kLeft   = form::Guidelines::kLeft,
        kTop    = form::Guidelines::kTop,
        kRight  = form::Guidelines::kRight,
        kBottom = form::Guidelines::kBottom,
        kMove   = 16
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    bool OnKey(WPARAM key);

    void Rebuild();
    void UpdateScrollBars();
    void Scroll(int bar, int request);
    void ScrollTo(int x, int y);
    void Reveal(const form::Component& component);
    void Reveal(const RECT& rect);
    const form::ActionBox* Marked() const;
    void Redraw();
    /// Turns to the pages that the component is on. Returns whether they were behind.
    bool TurnTo(const form::Component* component);
    void Paint(HDC dc);
    void PaintHandles(HDC dc);
    void PaintGuidelines(HDC dc);

    SIZE ContentSize() const;
    POINT Origin() const; ///< Of the client area of the form, in the window.
    POINT ToForm(POINT point) const;
    /// The first one that is selected; nullptr if nothing is.
    const form::Component* First() const { return selected_.empty() ? nullptr : selected_.front(); }
    bool IsSelected(const form::Component& component) const;
    /// A component in the window.
    std::optional<RECT> RectOf(const form::Component* component) const;
    RECT HandleRect(const RECT& rect, int edges) const;
    int HandleAt(POINT point) const;
    /// Which edges can be dragged, and whether it can be moved.
    int Possible(const form::Component& component) const { return locked_ ? 0 : Edges(component); }
    /// Likewise if nothing is locked.
    int Edges(const form::Component& component) const;

    void OnButtonDown(POINT point);
    void OnMouseMove(POINT point);
    void OnButtonUp();
    /// The one of the moved components that the others follow.
    const Place& Lead() const;
    /// Gets ready to line up a component, or a new one of the tool in the parent.
    void PrepareGuidelines(const form::Component* component, const form::Component& parent);
    void ShowGuidelines(const RECT& box, int edges);
    void DropGuidelines();
    /// Where the tool is, on the grid or on a line, from the corner of the client area of the form.
    void MoveTool(POINT point);
    /// Notes where the selected components are that can be moved or sized, without those in another one.
    void Start(int edges);
    void Preview(const std::vector<Place>& places);
    void Finish(bool apply);
    /// Selects what the frame touches in the container where it began.
    void FinishFrame(bool apply);
    void SelectAll();
    void Toggle(const form::Component& component);
    void SelectNeighbor(int dx, int dy);
    void Nudge(int dx, int dy, bool size, int step);
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND hwnd_ = nullptr;
    Owner* owner_ = nullptr;
    HFONT font_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    const form::Model* model_ = nullptr;
    std::wstring problem_;
    form::Painter painter_;
    form::Pages pages_;
    form::Layout layout_;
    form::Layout base_; ///< While something is moved: how it was when that began.
    form::Anchorings anchorings_;
    form::Components selected_;
    const form::Component* manager_ = nullptr; ///< Of the marked item.
    std::vector<std::pair<std::wstring, size_t>> marked_;
    bool editable_ = true;
    bool tool_ = false;
    std::wstring toolClass_;
    const form::Component* toolHost_ = nullptr; ///< Where it would go.
    RECT toolPlace_{};
    bool locked_ = false;
    bool icons_ = true;
    bool showGuidelines_ = true;
    std::optional<form::Guidelines> guidelines_; ///< While the mouse moves something.
    std::vector<form::Guideline> lines_;         ///< Those that are shown.
    int zoom_ = 100;
    int wheel_ = 0;  ///< What is left of a turn that was too small.
    POINT scroll_{};

    HBITMAP picture_ = nullptr; ///< The window without the handles.
    SIZE pictureSize_{};
    bool stale_ = true;

    int dragging_ = 0; ///< The edges that the mouse moves; 0 for none.
    bool started_ = false; ///< The mouse has moved far enough.
    bool nudging_ = false; ///< Likewise with the keys, until they are released.
    bool sizing_ = false;  ///< With the keys.
    const form::Component* clicked_ = nullptr; ///< One of several, which a click without moving selects alone.
    POINT start_{};
    std::vector<Place> places_; ///< The new bounds are not yet applied.
    const form::Component* container_ = nullptr; ///< In which the mouse draws a frame; nullptr if it does not.
    POINT corner_{}; ///< Of the frame, opposite to where it began.
};
