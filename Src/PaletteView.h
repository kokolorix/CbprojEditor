#pragma once

#include <windows.h>
#include <commctrl.h>

#include <string>
#include <vector>

#include "VclPalette.h"

/// The components that can be put on a form, by the pages of the Tool Palette of C++Builder, with a box to
/// search them. The view changes nothing itself, it tells its owner.
class PaletteView {
public:
    class Owner {
    public:
        /// The user has chosen a component and now shows where it goes.
        virtual void OnPaletteChoose(const vcl::Creation& component) = 0;
        /// A double click or Enter: it goes into what is selected.
        virtual void OnPaletteAdd(const vcl::Creation& component) = 0;
        /// Escape: back to the form.
        virtual void OnPaletteLeave() = 0;

    protected:
        ~Owner() = default;
    };

    static bool Register(HINSTANCE instance);
    bool Create(HWND parent, int id, Owner& owner);
    HWND Handle() const { return hwnd_; }

    /// nullptr if it is none, but a page.
    const vcl::Creation* Selected() const;
    /// After the component was added or that was cancelled.
    void Release();
    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();

private:
    enum Id { kEdit = 1, kTree };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK ChildProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    /// Returns true if the key is done with.
    bool OnKey(HWND from, WPARAM key);
    void Fill();
    void Layout();
    void UpdateIcons();
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND hwnd_ = nullptr;
    HWND edit_ = nullptr;
    HWND tree_ = nullptr;
    Owner* owner_ = nullptr;
    HFONT font_ = nullptr;
    HIMAGELIST icons_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    std::vector<const vcl::Creation*> classes_; ///< Of the icons.
    bool updating_ = false;
};
