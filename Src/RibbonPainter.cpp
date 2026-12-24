// The part of form::Painter for ribbons and other bars of an action manager. The colors resemble those of the
// styles of the VCL.

#include "FormPainter.h"

#include <objidl.h>

#include <algorithm>
#include <cmath>

// The GDI+ headers use min and max, which NOMINMAX removes.
namespace Gdiplus {
using std::max;
using std::min;
}
#include <gdiplus.h>

#include "Project.h"

namespace form {
namespace {

/// The first and the last color of a gradient from top to bottom.
struct Fade {
    COLORREF from;
    COLORREF to;
};

struct RibbonColors {
    Fade title;
    Fade titleBelow;
    COLORREF titleText;
    COLORREF tabs;
    COLORREF tabText;
    COLORREF activeText;
    Fade activeTab;
    COLORREF line;
    Fade page;
    Fade pageBelow;
    COLORREF groupLine;
    Fade groupCaption;
    COLORREF groupText;
    COLORREF text;
    COLORREF field;
};

constexpr RibbonColors kLuna{{RGB(227, 235, 250), RGB(216, 230, 249)}, {RGB(202, 222, 247), RGB(228, 243, 254)}, RGB(62, 106, 170),
                             RGB(191, 219, 255), RGB(21, 45, 130), RGB(21, 45, 130), {RGB(251, 253, 255), RGB(225, 234, 246)},
                             RGB(141, 178, 227), {RGB(226, 235, 246), RGB(207, 221, 239)}, {RGB(201, 217, 237), RGB(230, 241, 254)},
                             RGB(162, 193, 219), {RGB(194, 216, 241), RGB(194, 216, 241)}, RGB(21, 45, 130), RGB(21, 45, 130),
                             RGB(234, 242, 251)};
constexpr RibbonColors kObsidian{{RGB(67, 71, 82), RGB(58, 61, 70)}, {RGB(47, 48, 48), RGB(57, 57, 57)}, RGB(225, 225, 225),
                                 RGB(83, 83, 83), RGB(255, 255, 255), RGB(30, 30, 30), {RGB(252, 252, 252), RGB(206, 210, 217)},
                                 RGB(190, 190, 190), {RGB(222, 225, 229), RGB(193, 198, 207)}, {RGB(180, 187, 197), RGB(235, 235, 235)},
                                 RGB(165, 166, 169), {RGB(182, 184, 184), RGB(157, 159, 159)}, RGB(255, 255, 255), RGB(60, 60, 60),
                                 RGB(232, 232, 232)};
constexpr RibbonColors kSilver{{RGB(225, 226, 227), RGB(198, 202, 207)}, {RGB(186, 193, 202), RGB(225, 227, 231)}, RGB(83, 92, 105),
                               RGB(208, 212, 221), RGB(76, 83, 92), RGB(76, 83, 92), {RGB(252, 252, 252), RGB(227, 231, 239)},
                               RGB(190, 190, 190), {RGB(243, 246, 249), RGB(225, 230, 238)}, {RGB(213, 219, 231), RGB(240, 249, 250)},
                               RGB(177, 179, 181), {RGB(223, 227, 239), RGB(197, 201, 211)}, RGB(76, 83, 92), RGB(30, 30, 30),
                               RGB(232, 234, 236)};
constexpr COLORREF kDisabledText = RGB(141, 141, 141);

const RibbonColors& ColorsOf(const Component& component)
{
    const Component* ribbon = &component;
    while (ribbon->parent && !ribbon->Is(L"TCustomRibbon")) {
        ribbon = ribbon->parent;
    }
    const std::wstring style = ribbon->Text(L"StyleName");
    return style.find(L"Obsidian") != std::wstring::npos ? kObsidian : style.find(L"Silver") != std::wstring::npos ? kSilver : kLuna;
}

void Fill(HDC dc, const RECT& rect, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void Fill(HDC dc, const RECT& rect, const Fade& fade)
{
    const auto vertex = [](LONG x, LONG y, COLORREF color) {
        return TRIVERTEX{x, y, static_cast<COLOR16>(GetRValue(color) << 8), static_cast<COLOR16>(GetGValue(color) << 8),
                         static_cast<COLOR16>(GetBValue(color) << 8), 0};
    };
    TRIVERTEX corners[]{vertex(rect.left, rect.top, fade.from), vertex(rect.right, rect.bottom, fade.to)};
    GRADIENT_RECT area{0, 1};
    GradientFill(dc, corners, 2, &area, 1, GRADIENT_FILL_RECT_V);
}

/// With round corners, and not filled.
void RoundFrame(HDC dc, const RECT& rect, int corner, COLORREF color)
{
    const HGDIOBJ pen   = SelectObject(dc, GetStockObject(DC_PEN));
    const HGDIOBJ brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    SetDCPenColor(dc, color);
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, corner, corner);
    SelectObject(dc, brush);
    SelectObject(dc, pen);
}

} // namespace

void Painter::ColorText(HDC dc, const Component& component, const std::wstring& text, RECT rect, UINT format, COLORREF color)
{
    LabelText(dc, component, text, rect, format | DT_NOPREFIX, color);
}

/// Like ColorText, but a & underlines the character after it.
void Painter::LabelText(HDC dc, const Component& component, const std::wstring& text, RECT rect, UINT format, COLORREF color)
{
    const HGDIOBJ previous = SelectObject(dc, Handle(FontOf(component)));
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rect, format);
    SelectObject(dc, previous);
}

/// A small triangle that points down.
void Painter::Arrow(HDC dc, int x, int y, COLORREF color)
{
    const int size = std::max(2, Scaled(3));
    for (int i = 0; i < size; ++i) {
        Fill(dc, {x - size + 1 + i, y + i, x + size - i, y + i + 1}, color);
    }
}

void Painter::PaintRibbon(HDC dc, const Component& component, const RECT& rect, const Layout& layout)
{
    const RibbonColors& colors = ColorsOf(component);
    const int title  = rect.top + Scaled(kRibbonTitle);
    const int header = rect.top + Scaled(kRibbonHeader);
    Fill(dc, {rect.left, rect.top, rect.right, rect.top + Scaled(8)}, colors.title);
    Fill(dc, {rect.left, rect.top + Scaled(8), rect.right, title}, colors.titleBelow);
    Fill(dc, {rect.left, title, rect.right, rect.bottom}, colors.tabs);
    Fill(dc, {rect.left, header, rect.right, header + 1}, colors.line);

    std::wstring caption = component.Text(L"Caption");
    if (const std::wstring document = component.Text(L"DocumentName"); !document.empty()) {
        caption = document + L" - " + caption;
    }
    ColorText(dc, component, caption, {rect.left + Scaled(kRibbonFirstTab), rect.top, rect.right - Scaled(kRibbonFirstTab), title},
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, colors.titleText);

    const Component* active = layout.ActivePage(component);
    for (const auto& [page, place] : layout.Tabs(component)) {
        RECT tab = Scaled(place);
        const bool shown = page && page == active;
        const RibbonTab* text = nullptr;
        const std::vector<RibbonTab> tabs = TabsOf(component);
        for (const RibbonTab& other : tabs) {
            text = !text && other.page == page ? &other : text;
        }
        if (shown) {
            Fill(dc, {tab.left + 1, tab.top + 1, tab.right - 1, tab.bottom + 1}, colors.activeTab);
            const HRGN clip = CreateRectRgn(0, 0, 0, 0);
            const bool clipped = GetClipRgn(dc, clip) == 1;
            IntersectClipRect(dc, tab.left, tab.top, tab.right, tab.bottom + 1);
            RoundFrame(dc, {tab.left, tab.top, tab.right, tab.bottom + Scaled(10)}, Scaled(5), colors.line);
            SelectClipRgn(dc, clipped ? clip : nullptr);
            DeleteObject(clip);
        }
        if (text) {
            ColorText(dc, component, text->caption, tab, DT_CENTER | DT_VCENTER | DT_SINGLELINE,
                      shown ? colors.activeText : colors.tabText);
        }
    }
    if (component.Boolean(L"ShowHelpButton", true)) {
        const int size = Scaled(12);
        const RECT place{rect.right - Scaled(17), title + Scaled(7), rect.right - Scaled(17) + size, title + Scaled(7) + size};
        { // GDI+ has to be done before GDI goes on
            Gdiplus::Graphics graphics(dc);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            const Gdiplus::SolidBrush blue(Gdiplus::Color(40, 86, 170));
            graphics.FillEllipse(&blue, static_cast<int>(place.left), static_cast<int>(place.top), size, size);
        }
        ColorText(dc, component, L"?", {place.left, place.top, place.right + 1, place.bottom},
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, RGB(255, 255, 255));
    }
}

void Painter::PaintRibbonPage(HDC dc, const Component& component, const RECT& rect)
{
    const RibbonColors& colors = ColorsOf(component);
    const int middle = std::min<int>(rect.bottom, rect.top + Scaled(18));
    Fill(dc, {rect.left, rect.top + 1, rect.right, middle}, colors.page);
    Fill(dc, {rect.left, middle, rect.right, rect.bottom - Scaled(2)}, colors.pageBelow);
    Fill(dc, {rect.left, rect.bottom - Scaled(2), rect.right, rect.bottom}, colors.line);
}

void Painter::PaintRibbonGroup(HDC dc, const Component& component, const RECT& rect)
{
    const RibbonColors& colors = ColorsOf(component);
    RECT caption = rect;
    caption.top = rect.bottom - Scaled(kRibbonGroupBelow);
    InflateRect(&caption, -1, 0);
    Fill(dc, {caption.left, caption.top, caption.right, caption.bottom - 1}, colors.groupCaption);
    ColorText(dc, component, WithoutKeys(component.Text(L"Caption")), caption,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, colors.groupText);
    RoundFrame(dc, rect, Scaled(5), colors.groupLine);
}

/// The round button in the corner, empty as in C++Builder.
void Painter::PaintApplicationButton(HDC dc, const RECT& rect)
{
    const float s = static_cast<float>(scale_);
    const Gdiplus::RectF circle(static_cast<float>(rect.left) + 4 * s, static_cast<float>(rect.top) + 4 * s, 36 * s, 36 * s);
    Gdiplus::Graphics graphics(dc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    const Gdiplus::LinearGradientBrush metal(circle, Gdiplus::Color(248, 249, 252), Gdiplus::Color(178, 184, 200),
                                             Gdiplus::LinearGradientModeVertical);
    graphics.FillEllipse(&metal, circle);
    const Gdiplus::RectF shine(circle.X + 3 * s, circle.Y + 2 * s, circle.Width - 6 * s, circle.Height / 2);
    const Gdiplus::SolidBrush light(Gdiplus::Color(110, 255, 255, 255));
    graphics.FillEllipse(&light, shine);
    const Gdiplus::Pen edge(Gdiplus::Color(120, 128, 150), std::max(1.0F, s));
    graphics.DrawEllipse(&edge, circle);
    graphics.Flush(Gdiplus::FlushIntentionSync);
}

void Painter::PaintQuickAccess(HDC dc, const Component& component, const RECT& rect)
{
    const RibbonColors& colors = ColorsOf(component);
    RoundFrame(dc, {rect.left - Scaled(4), rect.top, rect.right - Scaled(15), rect.bottom}, Scaled(20), colors.line);
    const int x = rect.right - Scaled(7);
    const int y = (rect.top + rect.bottom) / 2;
    Fill(dc, {x - Scaled(3), y - Scaled(3), x + Scaled(3), y - Scaled(3) + 1}, colors.titleText);
    Arrow(dc, x, y, colors.titleText);
}

/// What an action manager puts on a bar.
/// Flat, unlike other fields: a gray frame and two arrows without buttons.
void Painter::PaintRibbonSpin(HDC dc, const Component& component, const RECT& rect)
{
    const RibbonColors& colors = ColorsOf(component);
    Fill(dc, rect, RGB(0xFF, 0xFF, 0xFF));
    RoundFrame(dc, rect, Scaled(2), RGB(0x8D, 0x8D, 0x8D));
    const bool enabled = component.Boolean(L"Enabled", true);
    const COLORREF arrow = !enabled ? kDisabledText : &colors == &kLuna ? RGB(0x56, 0x7D, 0xB1) : RGB(0x60, 0x60, 0x60);
    const int x      = rect.right - Scaled(10);
    const int middle = (rect.top + rect.bottom) / 2;
    const int rows   = Scaled(3);
    for (int i = 0; i < rows; ++i) { // each row is wider than the one before
        const int up   = middle - Scaled(6) + i;
        const int down = middle + Scaled(4) + rows - 1 - i;
        Fill(dc, {x - i, up, x + i + 1, up + 1}, arrow);
        Fill(dc, {x - i, down, x + i + 1, down + 1}, arrow);
    }
    ColorText(dc, component, std::to_wstring(component.Integer(L"Value", 0)),
              {rect.left + Scaled(3), rect.top, rect.right - Scaled(16), rect.bottom}, DT_SINGLELINE | DT_VCENTER,
              enabled ? colors.text : kDisabledText);
}

void Painter::PaintAction(HDC dc, const ActionBox& action)
{
    const ActionItem& item = action.item;
    const Component& bar   = *action.bar;
    if (bar.Is(L"TRibbonApplicationMenuBar")) {
        return; // the button is drawn as a whole
    }
    const RECT rect   = Scaled(action.bounds);
    const bool ribbon = bar.Is(L"TCustomRibbonGroup") || bar.Is(L"TCustomRibbonQuickAccessToolbar");
    const RibbonColors& colors = ColorsOf(bar);
    const COLORREF text = !item.enabled ? kDisabledText : ribbon ? colors.text : GetSysColor(COLOR_WINDOWTEXT);
    constexpr UINT kLine = DT_SINGLELINE | DT_VCENTER;

    if (item.kind == ActionItem::Kind::Separator) {
        const COLORREF line = ribbon ? colors.groupLine : RGB(0xA0, 0xA0, 0xA0);
        if (ribbon && Scaled(3) >= rect.bottom - rect.top) {
            Fill(dc, {rect.left, rect.top + Scaled(1), rect.right, rect.top + Scaled(1) + 1}, line);
        } else {
            const int x = (rect.left + rect.right) / 2;
            Fill(dc, {x, rect.top + Scaled(2), x + 1, rect.bottom - Scaled(2)}, line);
        }
        return;
    }
    if (item.checked && item.kind == ActionItem::Kind::Button) { // pressed
        if (ribbon) {
            const LONG middle = rect.top + (rect.bottom - rect.top) * 2 / 5;
            Fill(dc, {rect.left, rect.top, rect.right, middle}, {RGB(246, 204, 155), RGB(250, 177, 99)});
            Fill(dc, {rect.left, middle, rect.right, rect.bottom}, {RGB(249, 151, 52), RGB(253, 233, 164)});
            RoundFrame(dc, rect, Scaled(3), RGB(142, 129, 101));
        } else {
            Themed(dc, L"TOOLBAR", 1, 5, rect); // TP_BUTTON, TS_CHECKED
        }
    }
    if (item.kind == ActionItem::Kind::Check || item.kind == ActionItem::Kind::Radio) {
        const bool radio = item.kind == ActionItem::Kind::Radio;
        const int size = Scaled(13);
        const int top  = (rect.top + rect.bottom - size) / 2;
        const RECT box{rect.left + Scaled(4), top, rect.left + Scaled(4) + size, top + size};
        // BP_CHECKBOX and BP_RADIOBUTTON, whose states begin with those that are not checked.
        Themed(dc, L"BUTTON", radio ? 2 : 3, (item.checked ? 5 : 1) + (item.enabled ? 0 : 3), box);
        ColorText(dc, bar, item.caption, {rect.left + Scaled(radio ? 24 : 25), rect.top, rect.right, rect.bottom}, kLine, text);
        return;
    }
    if (item.kind == ActionItem::Kind::Control || item.kind == ActionItem::Kind::Combo) {
        if (item.kind == ActionItem::Kind::Control) { // the only items on a ribbon whose key is underlined
            LabelText(dc, bar, item.label, {rect.left + Scaled(3), rect.top + Scaled(4), rect.right, rect.bottom}, kLine, text);
        } else {
            ColorText(dc, bar, item.caption, {rect.left + Scaled(5), rect.top, rect.right, rect.bottom}, kLine, text);
            const int label = item.labelWidth >= 0 ? item.labelWidth : static_cast<int>(Measure(bar, item.caption).cx) + 11;
            const RECT field{std::min<LONG>(rect.right, rect.left + Scaled(label)), rect.top, rect.right, rect.bottom};
            if (field.right > field.left) {
                Fill(dc, field, colors.field);
                RoundFrame(dc, field, 0, colors.groupLine);
                Arrow(dc, field.right - Scaled(7), (field.top + field.bottom) / 2 - Scaled(1), text);
            }
        }
        return;
    }
    if (item.large) {
        const auto width = [&](const std::wstring& part) { return static_cast<int>(Measure(bar, part).cx); };
        const std::vector<std::wstring> lines = LargeLines(item.caption, width);
        DrawImage(dc, item.images, item.image, {rect.left, rect.top + Scaled(3), rect.right, rect.top + Scaled(38)});
        for (size_t i = 0; i < lines.size(); ++i) {
            const int top = rect.top + Scaled(39 + 13 * static_cast<int>(i));
            const bool arrow = item.drop && i == 1;
            const RECT line{rect.left, top, rect.right - (arrow ? Scaled(8) : 0), top + Scaled(13)};
            ColorText(dc, bar, lines[i], line, DT_CENTER | kLine | DT_NOCLIP, text);
            if (arrow) {
                const int half = Scaled(width(lines[i])) / 2;
                Arrow(dc, (line.left + line.right) / 2 + half + Scaled(6), top + Scaled(5), text);
            }
        }
        if (item.drop && lines.size() == 1) {
            Arrow(dc, (rect.left + rect.right) / 2, rect.top + Scaled(56), text);
        }
        return;
    }
    RECT place = rect;
    if (item.drop) {
        place.right -= Scaled(11);
        Arrow(dc, place.right + Scaled(5), (rect.top + rect.bottom) / 2 - Scaled(1), text);
    }
    if (!ribbon && rect.bottom - rect.top > Scaled(30)) { // the picture above the text
        DrawImage(dc, item.images, item.image, {place.left, place.top, place.right, place.bottom - Scaled(17)});
        ColorText(dc, bar, item.caption, {place.left, place.bottom - Scaled(18), place.right, place.bottom}, DT_CENTER | kLine, text);
        return;
    }
    if (item.image >= 0) {
        const bool alone = item.caption.empty();
        DrawImage(dc, item.images, item.image, {place.left, place.top, alone ? place.right : place.left + Scaled(24), place.bottom});
        place.left += Scaled(24);
    } else {
        place.left += Scaled(ribbon ? 5 : 3);
    }
    ColorText(dc, bar, item.caption, place, kLine, text);
}

} // namespace form
