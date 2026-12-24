#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <utility>

#include "FormLayout.h"
#include "FormModel.h"
#include "FormPainter.h"

/// Shows a form as the designer of C++Builder does, with handles around the selected component. The mouse
/// and the arrow keys move it and change its size. The view changes nothing itself, it tells its owner.
class FormView {
public:
    class Owner {
    public:
        virtual void OnViewSelect(const form::Component& component) = 0;
        /// Its bounds in the parent before and after; for the form itself those of the client area.
        virtual void OnViewPlace(const form::Component& component, const RECT& from, const RECT& to) = 0;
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
    /// Shows the page that it is on; nullptr for nothing.
    void Select(const form::Component* component);
    void SetEditable(bool editable) { editable_ = editable; }

    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();
    void Move(const RECT& area);
    void SetVisible(bool visible) { ShowWindow(hwnd_, visible ? SW_SHOWNA : SW_HIDE); }

    /// 100 is the size that the form has when it runs on this monitor.
    int Zoom() const { return zoom_; }
    void SetZoom(int percent);
    /// Place and size of a component as shown, also while it is moved; nothing if it has none.
    std::optional<RECT> BoundsOf(const form::Component& component) const;

private:
    enum Edge { kLeft = 1, kTop = 2, kRight = 4, kBottom = 8, kMove = 16 };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    bool OnKey(WPARAM key);

    void Rebuild();
    void UpdateScrollBars();
    void Scroll(int bar, int request);
    void ScrollTo(int x, int y);
    void Reveal(const form::Component& component);
    void Redraw();
    void Paint(HDC dc);
    void PaintHandles(HDC dc);

    SIZE ContentSize() const;
    POINT Origin() const; ///< Of the client area of the form, in the window.
    POINT ToForm(POINT point) const;
    /// The selected component in the window.
    std::optional<RECT> SelectedRect() const;
    RECT HandleRect(const RECT& rect, int edges) const;
    int HandleAt(POINT point) const;
    /// Which edges can be dragged, and whether it can be moved.
    int Possible(const form::Component& component) const;

    void OnButtonDown(POINT point);
    void OnMouseMove(POINT point);
    void Preview(const RECT& bounds);
    void Finish(bool apply);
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
    const form::Component* selected_ = nullptr;
    bool editable_ = true;
    int zoom_ = 100;
    int wheel_ = 0;  ///< What is left of a turn that was too small.
    POINT scroll_{};

    HBITMAP picture_ = nullptr; ///< The window without the handles.
    SIZE pictureSize_{};
    bool stale_ = true;

    int dragging_ = 0; ///< The edges that the mouse moves; 0 for none.
    bool started_ = false; ///< The mouse has moved far enough.
    bool nudging_ = false; ///< Likewise with the keys, until they are released.
    POINT start_{};
    RECT before_{};
    std::optional<RECT> moved_; ///< The new bounds in the parent, not yet applied.
};
