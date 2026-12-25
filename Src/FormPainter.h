#pragma once

#include <windows.h>
#include <commctrl.h>
#include <uxtheme.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include "FormLayout.h"

namespace Gdiplus {
class Bitmap;
}

namespace form {

/// The font of a component, in the pixels of the form.
struct Font {
    std::wstring name = L"Tahoma";
    int height = -11;
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strikeOut = false;
    int charset = DEFAULT_CHARSET;
    std::wstring color = L"clWindowText";
};

/// Its own one or that of the parent.
Font FontOf(const Component& component);
/// The background: its own color or that of the parent.
COLORREF ColorOf(const Component& component);

/// Its size, whatever the scale is.
TEXTMETRICW MetricsOf(const Font& font);

/// Draws a form as it looks in Windows, in its own colors, whatever the theme of the application is. GDI+
/// must be running.
class Painter {
public:
    Painter() = default;
    ~Painter();
    Painter(const Painter&) = delete;
    Painter& operator=(const Painter&) = delete;

    /// Pixels on the screen for one of the form. Theme and fonts follow.
    void SetScale(double scale);
    double Scale() const { return scale_; }
    int Scaled(int value) const;
    RECT Scaled(const RECT& rect) const;
    /// The dots on the form, with their distance in its pixels; 0 for none.
    void SetGrid(int distance) { grid_ = distance; }
    /// Forgets the pictures, as they belong to the text of the form.
    void Reset();

    /// The viewport origin of the device context is the corner of the client area.
    void Paint(HDC dc, const Model& model, const Layout& layout);
    /// Title bar, menu bar and border around the client area, for a form. The rectangle is on the screen,
    /// relative to the client area.
    void PaintFrame(HDC dc, const Model& model, const Layout& layout);
    /// How much the frame adds on each side, in pixels of the screen.
    RECT FrameSize(const Model& model, const Layout& layout) const;

    /// For Layout, in the pixels of the form.
    SIZE Measure(const Component& component, const std::wstring& text);

private:
    using FontKey = std::tuple<std::wstring, int, int, int>;

    void PaintBox(HDC dc, const Box& box, const Layout& layout);
    void PaintControl(HDC dc, const Component& component, const RECT& rect, const Layout& layout);
    void PaintIcon(HDC dc, const Component& component, const RECT& rect);
    HTHEME ThemeFor(const wchar_t* name);
    HFONT Handle(const Font& font);
    void Text(HDC dc, const Component& component, const std::wstring& text, RECT rect, UINT format,
              const wchar_t* color = nullptr);
    void EditFrame(HDC dc, const Component& component, RECT& rect);
    void Themed(HDC dc, const wchar_t* theme, int part, int state, const RECT& rect);
    void ScrollBars(HDC dc, RECT& rect, bool horizontal, bool vertical);
    void Lines(HDC dc, const Component& component, const std::vector<std::wstring>& lines, RECT rect, bool checks);
    void PaintGrid(HDC dc, const Component& component, RECT rect);
    void PaintDots(HDC dc, const Component& component, const RECT& rect, const Layout& layout);
    void PaintButton(HDC dc, const Component& component, const RECT& rect, bool flat);
    void PaintCheck(HDC dc, const Component& component, const RECT& rect, bool radio);
    void PaintLabel(HDC dc, const Component& component, const RECT& rect);
    void PaintPanel(HDC dc, const Component& component, RECT rect);
    void PaintTabs(HDC dc, const Component& component, const RECT& rect, const Layout& layout);
    void PaintShape(HDC dc, const Component& component, const RECT& rect);
    void PaintBevel(HDC dc, const Component& component, const RECT& rect);
    void PaintGroup(HDC dc, const Component& component, const RECT& rect);
    void PaintUnknown(HDC dc, const Component& component, const RECT& rect);
    bool PaintPicture(HDC dc, const Component& component, const wchar_t* property, const RECT& rect);
    void PaintToolButton(HDC dc, const Component& component, const RECT& rect);
    void PaintStatusBar(HDC dc, const Component& component, const RECT& rect);
    // In RibbonPainter.cpp
    void ColorText(HDC dc, const Component& component, const std::wstring& text, RECT rect, UINT format, COLORREF color);
    void LabelText(HDC dc, const Component& component, const std::wstring& text, RECT rect, UINT format, COLORREF color);
    void PaintRibbonSpin(HDC dc, const Component& component, const RECT& rect);
    void Arrow(HDC dc, int x, int y, COLORREF color);
    void PaintRibbon(HDC dc, const Component& component, const RECT& rect, const Layout& layout);
    void PaintRibbonPage(HDC dc, const Component& component, const RECT& rect);
    void PaintRibbonGroup(HDC dc, const Component& component, const RECT& rect);
    void PaintApplicationButton(HDC dc, const RECT& rect);
    void PaintQuickAccess(HDC dc, const Component& component, const RECT& rect);
    void PaintAction(HDC dc, const ActionBox& action);
    void EditButtons(HDC dc, const Component& component, RECT& rect);
    void DrawImage(HDC dc, const Component* images, long long index, const RECT& rect);

    Gdiplus::Bitmap* Picture(const dfm::Value& value);
    HIMAGELIST Images(const Component& component);

    double scale_ = 1;
    int grid_ = 0;
    std::map<std::wstring, HTHEME> themes_;
    std::map<FontKey, HFONT> fonts_;
    std::map<const dfm::Value*, std::unique_ptr<Gdiplus::Bitmap>> pictures_;
    std::map<const Component*, HIMAGELIST> images_;
};

} // namespace form
