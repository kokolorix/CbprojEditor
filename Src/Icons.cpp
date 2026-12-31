#include "Icons.h"

#include <objidl.h>

#include <algorithm>

// The GDI+ headers use min and max, which NOMINMAX removes.
namespace Gdiplus {
using std::max;
using std::min;
}
#include <gdiplus.h>

#pragma comment(lib, "gdiplus.lib")

using namespace Gdiplus;

namespace {

// All coordinates are on a grid of 16 x 16 units.

// CreateIcons() sets these two for a light or a dark background.
Color ink;
Color paper;

const Color kWhite(255, 255, 255, 255);
const Color kBlue(255, 45, 125, 200);
const Color kPurple(255, 134, 72, 160);
const Color kGreen(255, 60, 150, 80);
const Color kRed(255, 205, 60, 50);
const Color kFolder(255, 235, 185, 75);
const Color kFolderEdge(255, 176, 128, 30);
const Color kWarning(255, 240, 170, 20);

void Box(Graphics& g, const Color& edge, const Color& fill, REAL x, REAL y, REAL w, REAL h)
{
    SolidBrush brush(fill);
    Pen pen(edge, 1.0f);
    g.FillRectangle(&brush, x, y, w, h);
    g.DrawRectangle(&pen, x, y, w, h);
}

void Line(Graphics& g, const Color& color, REAL width, REAL x1, REAL y1, REAL x2, REAL y2)
{
    Pen pen(color, width);
    g.DrawLine(&pen, x1, y1, x2, y2);
}

void Page(Graphics& g)
{
    const PointF outline[]{{3.5f, 1.5f}, {9.5f, 1.5f}, {12.5f, 4.5f}, {12.5f, 14.5f}, {3.5f, 14.5f}};
    SolidBrush brush(paper);
    Pen pen(ink, 1.0f);
    g.FillPolygon(&brush, outline, ARRAYSIZE(outline));
    g.DrawPolygon(&pen, outline, ARRAYSIZE(outline));
    Line(g, ink, 1.0f, 9.5f, 1.5f, 9.5f, 4.5f);
    Line(g, ink, 1.0f, 9.5f, 4.5f, 12.5f, 4.5f);
}

void Badge(Graphics& g, const Color& color, const wchar_t* text)
{
    Page(g);
    SolidBrush fill(color);
    g.FillRectangle(&fill, 1.0f, 7.0f, 14.0f, 7.0f);
    FontFamily family(L"Segoe UI");
    Font font(&family, 6.5f, FontStyleBold, UnitPixel);
    StringFormat format(StringFormat::GenericTypographic());
    format.SetAlignment(StringAlignmentCenter);
    format.SetLineAlignment(StringAlignmentCenter);
    format.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
    SolidBrush white(kWhite);
    g.DrawString(text, -1, &font, RectF(1.0f, 7.0f, 14.0f, 7.0f), &format, &white);
}

void Window(Graphics& g, const Color& color, REAL x, REAL y, REAL w, REAL h)
{
    Box(g, color, paper, x, y, w, h);
    SolidBrush title(color);
    g.FillRectangle(&title, x, y, w, 3.0f);
}

void Gear(Graphics& g, const Color& color, REAL cx, REAL cy, REAL radius)
{
    const GraphicsState state = g.Save();
    g.TranslateTransform(cx, cy);
    for (int i = 0; i < 8; ++i) {
        Line(g, color, radius * 0.45f, 0.0f, -radius * 0.6f, 0.0f, -radius);
        g.RotateTransform(45.0f);
    }
    Pen ring(color, radius * 0.4f);
    const REAL r = radius * 0.58f;
    g.DrawEllipse(&ring, -r, -r, 2 * r, 2 * r);
    g.Restore(state);
}

void Arc(Graphics& g, const Color& color, REAL start, REAL sweep)
{
    Pen pen(color, 2.4f);
    g.DrawArc(&pen, 2.5f, 2.5f, 11.0f, 11.0f, start, sweep);
}

void PlusMinus(Graphics& g, bool plus)
{
    Box(g, ink, paper, 2.5f, 2.5f, 11.0f, 11.0f);
    Line(g, kBlue, 1.8f, 5.0f, 8.0f, 11.0f, 8.0f);
    if (plus) {
        Line(g, kBlue, 1.8f, 8.0f, 5.0f, 8.0f, 11.0f);
    }
}

/// A hammer.
void Hammer(Graphics& g)
{
    const GraphicsState state = g.Save();
    g.TranslateTransform(8.0f, 8.0f);
    g.RotateTransform(45.0f);
    Line(g, kFolderEdge, 2.4f, 0.0f, -3.0f, 0.0f, 8.5f);
    const PointF head[]{{-5.0f, -6.5f}, {3.5f, -6.5f}, {6.0f, -3.0f}, {3.0f, -2.5f}, {-5.0f, -2.5f}};
    SolidBrush fill(kBlue);
    g.FillPolygon(&fill, head, ARRAYSIZE(head));
    g.Restore(state);
}

/// Two arrows in a circle.
void Circle(Graphics& g)
{
    Pen pen(kBlue, 2.0f);
    SolidBrush fill(kBlue);
    g.DrawArc(&pen, 2.5f, 2.5f, 11.0f, 11.0f, 200.0f, 115.0f);
    g.DrawArc(&pen, 2.5f, 2.5f, 11.0f, 11.0f, 20.0f, 115.0f);
    const PointF right[]{{14.8f, 1.8f}, {14.8f, 7.6f}, {9.0f, 6.4f}};
    const PointF left[]{{1.2f, 14.2f}, {1.2f, 8.4f}, {7.0f, 9.6f}};
    g.FillPolygon(&fill, right, ARRAYSIZE(right));
    g.FillPolygon(&fill, left, ARRAYSIZE(left));
}

void Broom(Graphics& g)
{
    const GraphicsState state = g.Save();
    g.TranslateTransform(8.0f, 8.0f);
    g.RotateTransform(40.0f);
    Line(g, ink, 1.8f, 0.0f, -9.0f, 0.0f, 0.0f);
    const PointF brush[]{{-2.2f, 0.0f}, {2.2f, 0.0f}, {4.5f, 7.5f}, {-4.5f, 7.5f}};
    SolidBrush fill(kFolder);
    Pen edge(kFolderEdge, 1.0f);
    g.FillPolygon(&fill, brush, ARRAYSIZE(brush));
    g.DrawPolygon(&edge, brush, ARRAYSIZE(brush));
    Line(g, kFolderEdge, 0.8f, 0.0f, 2.5f, 0.0f, 7.0f);
    g.Restore(state);
}

/// A cube seen from above.
void Cube(Graphics& g, const Color& color, REAL x, REAL y, REAL size)
{
    const REAL half = size / 2;
    const REAL rise = size / 4;
    const PointF outline[]{{x + half, y},                {x + size, y + rise}, {x + size, y + size - rise},
                           {x + half, y + size},         {x, y + size - rise}, {x, y + rise}};
    SolidBrush fill(paper);
    Pen pen(color, 1.2f);
    g.FillPolygon(&fill, outline, ARRAYSIZE(outline));
    g.DrawPolygon(&pen, outline, ARRAYSIZE(outline));
    Line(g, color, 1.2f, x, y + rise, x + half, y + half);
    Line(g, color, 1.2f, x + size, y + rise, x + half, y + half);
    Line(g, color, 1.2f, x + half, y + half, x + half, y + size);
}

/// For all projects: the same smaller, above the windows of a group.
void OfGroup(Graphics& g, void (*draw)(Graphics&))
{
    const GraphicsState state = g.Save();
    g.ScaleTransform(0.72f, 0.72f);
    draw(g);
    g.Restore(state);
    Window(g, kGreen, 7.5f, 7.5f, 5.5f, 5.5f);
    Window(g, kGreen, 9.8f, 9.8f, 5.5f, 5.5f);
}

void Draw(Graphics& g, Icon icon)
{
    switch (icon) {
    case Icon::Group:
        Window(g, kBlue, 1.5f, 1.5f, 9.0f, 9.0f);
        Window(g, kBlue, 5.5f, 5.5f, 9.0f, 9.0f);
        break;
    case Icon::Project:
        Window(g, kBlue, 1.5f, 2.5f, 13.0f, 11.0f);
        Line(g, ink, 1.0f, 4.0f, 8.0f, 7.0f, 8.0f);
        Line(g, ink, 1.0f, 4.0f, 11.0f, 7.0f, 11.0f);
        Line(g, ink, 1.0f, 9.0f, 8.0f, 12.0f, 8.0f);
        Line(g, ink, 1.0f, 9.0f, 11.0f, 12.0f, 11.0f);
        break;
    case Icon::ProjectError: {
        const PointF triangle[]{{8.0f, 1.5f}, {15.0f, 14.0f}, {1.0f, 14.0f}};
        SolidBrush fill(kWarning);
        g.FillPolygon(&fill, triangle, ARRAYSIZE(triangle));
        Line(g, Color(255, 40, 40, 40), 1.6f, 8.0f, 5.5f, 8.0f, 10.0f);
        Line(g, Color(255, 40, 40, 40), 1.6f, 8.0f, 11.2f, 8.0f, 12.8f);
        break;
    }
    case Icon::Configurations:
        Gear(g, ink, 6.0f, 6.0f, 5.5f);
        Gear(g, kBlue, 11.5f, 11.5f, 4.2f);
        break;
    case Icon::Configuration:
        Gear(g, ink, 8.0f, 8.0f, 6.5f);
        break;
    case Icon::Platforms:
        Arc(g, Color(255, 215, 70, 60), 185.0f, 110.0f);
        Arc(g, kBlue, 305.0f, 110.0f);
        Arc(g, kGreen, 65.0f, 110.0f);
        break;
    case Icon::Platform:
        Box(g, ink, Color(255, 200, 225, 245), 1.5f, 2.5f, 13.0f, 8.0f);
        Line(g, ink, 1.5f, 8.0f, 10.5f, 8.0f, 13.5f);
        Line(g, ink, 1.0f, 4.5f, 13.5f, 11.5f, 13.5f);
        break;
    case Icon::OptionSet:
        Page(g);
        for (const REAL y : {7.0f, 9.5f, 12.0f}) {
            Line(g, ink, 0.8f, 5.0f, y, 11.0f, y);
        }
        Line(g, kBlue, 1.8f, 9.0f, 6.0f, 9.0f, 8.0f);
        Line(g, kBlue, 1.8f, 6.5f, 8.5f, 6.5f, 10.5f);
        Line(g, kBlue, 1.8f, 8.5f, 11.0f, 8.5f, 13.0f);
        break;
    case Icon::Folder: {
        const PointF outline[]{{1.5f, 13.5f}, {1.5f, 2.5f}, {6.0f, 2.5f}, {7.5f, 4.5f}, {14.5f, 4.5f}, {14.5f, 13.5f}};
        SolidBrush fill(kFolder);
        Pen pen(kFolderEdge, 1.0f);
        g.FillPolygon(&fill, outline, ARRAYSIZE(outline));
        g.DrawPolygon(&pen, outline, ARRAYSIZE(outline));
        break;
    }
    case Icon::Unit:
        Page(g);
        Line(g, kGreen, 1.0f, 5.5f, 7.5f, 10.5f, 7.5f);
        Line(g, kGreen, 1.0f, 5.5f, 9.5f, 10.5f, 9.5f);
        Line(g, kGreen, 1.0f, 5.5f, 11.5f, 10.5f, 11.5f);
        break;
    case Icon::Cpp:
        Badge(g, kPurple, L"C++");
        break;
    case Icon::Header:
        Badge(g, kPurple, L"H");
        break;
    case Icon::Pascal:
        Badge(g, kBlue, L"PAS");
        break;
    case Icon::Form:
        Window(g, kPurple, 1.5f, 2.5f, 13.0f, 11.0f);
        Box(g, ink, Color(255, 225, 225, 225), 8.5f, 9.5f, 4.0f, 2.0f);
        break;
    case Icon::File:
        Page(g);
        break;
    case Icon::Open: {
        const PointF back[]{{1.5f, 13.5f}, {1.5f, 2.5f}, {6.0f, 2.5f}, {7.5f, 4.5f}, {13.5f, 4.5f}, {13.5f, 13.5f}};
        const PointF front[]{{1.5f, 13.5f}, {4.0f, 7.5f}, {15.5f, 7.5f}, {13.0f, 13.5f}};
        SolidBrush fill(kFolder);
        SolidBrush light(Color(255, 250, 215, 125));
        Pen pen(kFolderEdge, 1.0f);
        g.FillPolygon(&fill, back, ARRAYSIZE(back));
        g.DrawPolygon(&pen, back, ARRAYSIZE(back));
        g.FillPolygon(&light, front, ARRAYSIZE(front));
        g.DrawPolygon(&pen, front, ARRAYSIZE(front));
        break;
    }
    case Icon::Add:
        Window(g, kBlue, 1.5f, 1.5f, 11.0f, 10.0f);
        Line(g, paper, 5.0f, 11.5f, 7.0f, 11.5f, 16.0f);
        Line(g, paper, 5.0f, 7.0f, 11.5f, 16.0f, 11.5f);
        Line(g, kGreen, 2.4f, 11.5f, 8.0f, 11.5f, 15.0f);
        Line(g, kGreen, 2.4f, 8.0f, 11.5f, 15.0f, 11.5f);
        break;
    case Icon::Save: {
        const PointF outline[]{{2.0f, 2.0f}, {11.5f, 2.0f}, {14.0f, 4.5f}, {14.0f, 14.0f}, {2.0f, 14.0f}};
        SolidBrush fill(kBlue);
        SolidBrush light(kWhite);
        g.FillPolygon(&fill, outline, ARRAYSIZE(outline));
        g.FillRectangle(&light, 5.0f, 2.0f, 5.5f, 4.0f);
        g.FillRectangle(&light, 4.0f, 8.5f, 8.0f, 5.5f);
        Line(g, kBlue, 1.0f, 5.5f, 10.5f, 10.5f, 10.5f);
        Line(g, kBlue, 1.0f, 5.5f, 12.5f, 10.5f, 12.5f);
        break;
    }
    case Icon::Reload: {
        Pen pen(kGreen, 2.0f);
        g.DrawArc(&pen, 3.0f, 3.0f, 10.0f, 10.0f, 0.0f, 290.0f);
        const PointF head[]{{8.6f, 0.4f}, {14.0f, 3.2f}, {9.0f, 7.0f}};
        SolidBrush fill(kGreen);
        g.FillPolygon(&fill, head, ARRAYSIZE(head));
        break;
    }
    case Icon::ExpandAll:
        PlusMinus(g, true);
        break;
    case Icon::CollapseAll:
        PlusMinus(g, false);
        break;
    case Icon::Find: {
        SolidBrush fill(Color(255, 200, 225, 245));
        Pen ring(ink, 1.6f);
        Line(g, ink, 2.6f, 10.0f, 10.0f, 14.0f, 14.0f);
        g.FillEllipse(&fill, 2.0f, 2.0f, 9.0f, 9.0f);
        g.DrawEllipse(&ring, 2.0f, 2.0f, 9.0f, 9.0f);
        break;
    }
    case Icon::Units:
        Box(g, ink, paper, 1.5f, 1.5f, 8.0f, 10.5f);
        Box(g, kBlue, paper, 5.5f, 4.0f, 9.0f, 10.5f);
        for (const REAL y : {7.0f, 9.3f, 11.6f}) {
            Line(g, kBlue, 1.0f, 7.5f, y, 12.5f, y);
        }
        break;
    case Icon::Properties:
        Window(g, ink, 1.5f, 2.5f, 13.0f, 11.0f);
        Box(g, kBlue, Color(255, 200, 225, 245), 9.5f, 5.5f, 5.0f, 8.0f);
        break;
    case Icon::PanelLeft:
    case Icon::PanelBottom:
    case Icon::PanelRight: {
        Box(g, ink, paper, 1.5f, 2.5f, 13.0f, 11.0f);
        SolidBrush fill(kBlue);
        const RectF part = icon == Icon::PanelLeft    ? RectF(2.0f, 3.0f, 4.5f, 10.0f)
                           : icon == Icon::PanelRight ? RectF(9.5f, 3.0f, 4.5f, 10.0f)
                                                      : RectF(2.0f, 8.5f, 12.0f, 4.5f);
        g.FillRectangle(&fill, part);
        break;
    }
    case Icon::CopyJson:
        Badge(g, kBlue, L"{ }");
        break;
    case Icon::Update: {
        const PointF arrow[]{{8.0f, 1.0f}, {14.0f, 7.5f}, {10.5f, 7.5f}, {10.5f, 12.0f}, {5.5f, 12.0f}, {5.5f, 7.5f}, {2.0f, 7.5f}};
        SolidBrush fill(kGreen);
        g.FillPolygon(&fill, arrow, ARRAYSIZE(arrow));
        Line(g, kGreen, 1.6f, 3.0f, 14.2f, 13.0f, 14.2f);
        break;
    }
    case Icon::CFile:
        Badge(g, kPurple, L"C");
        break;
    case Icon::Frame: {
        Pen dashed(kPurple, 1.0f);
        dashed.SetDashStyle(DashStyleDash);
        g.DrawRectangle(&dashed, 1.5f, 2.5f, 13.0f, 11.0f);
        Box(g, ink, Color(255, 225, 225, 225), 8.5f, 9.5f, 4.0f, 2.0f);
        break;
    }
    case Icon::DataModule: {
        SolidBrush fill(Color(255, 200, 225, 245));
        Pen pen(kBlue, 1.0f);
        g.FillRectangle(&fill, 2.5f, 3.5f, 11.0f, 9.0f);
        g.FillEllipse(&fill, 2.5f, 10.5f, 11.0f, 4.0f);
        g.DrawArc(&pen, 2.5f, 10.5f, 11.0f, 4.0f, 0.0f, 180.0f);
        g.DrawArc(&pen, 2.5f, 6.0f, 11.0f, 4.0f, 0.0f, 180.0f);
        Line(g, kBlue, 1.0f, 2.5f, 3.5f, 2.5f, 12.5f);
        Line(g, kBlue, 1.0f, 13.5f, 3.5f, 13.5f, 12.5f);
        g.FillEllipse(&fill, 2.5f, 1.5f, 11.0f, 4.0f);
        g.DrawEllipse(&pen, 2.5f, 1.5f, 11.0f, 4.0f);
        break;
    }
    case Icon::Thread:
        Page(g);
        Gear(g, kBlue, 8.0f, 9.5f, 3.8f);
        break;
    case Icon::AlignGrid:
        for (int x = 0; x < 4; ++x) {
            for (int y = 0; y < 4; ++y) {
                SolidBrush dot(ink);
                g.FillRectangle(&dot, 1.5f + 4.0f * x, 1.5f + 4.0f * y, 1.2f, 1.2f);
            }
        }
        Box(g, kBlue, paper, 6.0f, 6.0f, 8.0f, 8.0f);
        break;
    case Icon::BringToFront:
        Box(g, ink, paper, 1.5f, 1.5f, 8.0f, 8.0f);
        Box(g, kBlue, kBlue, 5.5f, 5.5f, 9.0f, 9.0f);
        break;
    case Icon::SendToBack:
        Box(g, kBlue, kBlue, 1.5f, 1.5f, 9.0f, 9.0f);
        Box(g, ink, paper, 5.5f, 5.5f, 9.0f, 9.0f);
        break;
    case Icon::Align:
        Line(g, ink, 1.2f, 2.0f, 1.0f, 2.0f, 15.0f);
        Box(g, kBlue, paper, 4.5f, 2.5f, 10.0f, 4.0f);
        Box(g, kBlue, paper, 4.5f, 9.5f, 6.0f, 4.0f);
        break;
    case Icon::Size:
        Box(g, ink, paper, 1.5f, 5.5f, 13.0f, 9.0f);
        Line(g, kBlue, 1.4f, 2.0f, 2.5f, 14.0f, 2.5f);
        Line(g, kBlue, 1.4f, 2.0f, 2.5f, 4.0f, 0.8f);
        Line(g, kBlue, 1.4f, 2.0f, 2.5f, 4.0f, 4.2f);
        Line(g, kBlue, 1.4f, 14.0f, 2.5f, 12.0f, 0.8f);
        Line(g, kBlue, 1.4f, 14.0f, 2.5f, 12.0f, 4.2f);
        break;
    case Icon::Scale:
        Box(g, ink, paper, 1.5f, 1.5f, 13.0f, 13.0f);
        Box(g, ink, paper, 1.5f, 8.5f, 6.0f, 6.0f);
        Line(g, kBlue, 1.4f, 8.5f, 7.5f, 12.5f, 3.5f);
        Line(g, kBlue, 1.4f, 12.5f, 3.5f, 9.5f, 3.5f);
        Line(g, kBlue, 1.4f, 12.5f, 3.5f, 12.5f, 6.5f);
        break;
    case Icon::TabOrder:
    case Icon::CreationOrder:
        for (int i = 0; i < 3; ++i) {
            const REAL y = 1.5f + 4.7f * i;
            if (icon == Icon::TabOrder) {
                Box(g, ink, paper, 1.5f, y, 7.0f, 3.2f);
            } else {
                Gear(g, ink, 4.0f, y + 1.7f, 2.4f);
            }
        }
        Line(g, kBlue, 1.4f, 12.0f, 2.0f, 12.0f, 13.5f);
        Line(g, kBlue, 1.4f, 12.0f, 13.5f, 9.8f, 11.0f);
        Line(g, kBlue, 1.4f, 12.0f, 13.5f, 14.2f, 11.0f);
        break;
    case Icon::Flip: {
        const PointF left[]{{6.0f, 2.5f}, {6.0f, 13.5f}, {1.0f, 13.5f}};
        const PointF right[]{{10.0f, 2.5f}, {10.0f, 13.5f}, {15.0f, 13.5f}};
        SolidBrush fill(kBlue);
        Pen edge(ink, 1.0f);
        g.FillPolygon(&fill, left, ARRAYSIZE(left));
        g.DrawPolygon(&edge, right, ARRAYSIZE(right));
        Line(g, ink, 1.0f, 8.0f, 1.0f, 8.0f, 15.0f);
        break;
    }
    case Icon::Back:
        Line(g, kBlue, 2.0f, 2.5f, 8.0f, 14.0f, 8.0f);
        Line(g, kBlue, 2.0f, 2.5f, 8.0f, 7.5f, 3.0f);
        Line(g, kBlue, 2.0f, 2.5f, 8.0f, 7.5f, 13.0f);
        break;
    case Icon::Forward:
        Line(g, kBlue, 2.0f, 2.0f, 8.0f, 13.5f, 8.0f);
        Line(g, kBlue, 2.0f, 13.5f, 8.0f, 8.5f, 3.0f);
        Line(g, kBlue, 2.0f, 13.5f, 8.0f, 8.5f, 13.0f);
        break;
    case Icon::Run: {
        const PointF triangle[]{{3.5f, 1.5f}, {14.0f, 8.0f}, {3.5f, 14.5f}};
        SolidBrush fill(kGreen);
        g.FillPolygon(&fill, triangle, ARRAYSIZE(triangle));
        break;
    }
    case Icon::Stop: {
        SolidBrush fill(kRed);
        g.FillRectangle(&fill, 3.0f, 3.0f, 10.0f, 10.0f);
        break;
    }
    case Icon::Debug: { // Run with a breakpoint
        const PointF triangle[]{{3.5f, 1.5f}, {14.0f, 8.0f}, {3.5f, 14.5f}};
        SolidBrush fill(kGreen);
        SolidBrush gap(paper);
        SolidBrush dot(kRed);
        g.FillPolygon(&fill, triangle, ARRAYSIZE(triangle));
        g.FillEllipse(&gap, 7.5f, 7.5f, 8.5f, 8.5f);
        g.FillEllipse(&dot, 8.5f, 8.5f, 6.5f, 6.5f);
        break;
    }
    case Icon::Pause: {
        SolidBrush fill(kBlue);
        g.FillRectangle(&fill, 3.5f, 2.5f, 3.0f, 11.0f);
        g.FillRectangle(&fill, 9.5f, 2.5f, 3.0f, 11.0f);
        break;
    }
    case Icon::StepOver:
    case Icon::StepInto:
    case Icon::StepOut: { // over a call, down into it or up out of it
        Pen pen(kBlue, 1.8f);
        SolidBrush head(kBlue);
        SolidBrush call(ink);
        if (icon == Icon::StepOver) {
            g.DrawArc(&pen, 2.5f, 3.0f, 10.0f, 10.0f, 180.0f, 160.0f);
            const PointF arrow[]{{9.0f, 7.0f}, {15.0f, 7.0f}, {12.2f, 11.5f}};
            g.FillPolygon(&head, arrow, ARRAYSIZE(arrow));
        } else {
            const bool into = icon == Icon::StepInto;
            g.DrawLine(&pen, 8.0f, into ? 1.0f : 5.0f, 8.0f, into ? 6.5f : 10.0f);
            const PointF down[]{{4.5f, 5.5f}, {11.5f, 5.5f}, {8.0f, 10.0f}};
            const PointF up[]{{4.5f, 5.5f}, {11.5f, 5.5f}, {8.0f, 1.0f}};
            g.FillPolygon(&head, into ? down : up, 3);
        }
        g.FillEllipse(&call, 6.0f, 11.3f, 4.0f, 4.0f);
        break;
    }
    case Icon::Breakpoint: {
        SolidBrush fill(kRed);
        g.FillEllipse(&fill, 3.0f, 3.0f, 10.0f, 10.0f);
        break;
    }
    case Icon::Build:
        Hammer(g);
        break;
    case Icon::Rebuild:
        Circle(g);
        break;
    case Icon::Clean:
        Broom(g);
        break;
    case Icon::BuildAll:
        OfGroup(g, Hammer);
        break;
    case Icon::RebuildAll:
        OfGroup(g, Circle);
        break;
    case Icon::CleanAll:
        OfGroup(g, Broom);
        break;
    case Icon::More: {
        SolidBrush dot(ink);
        for (const REAL x : {1.6f, 6.6f, 11.6f}) {
            g.FillEllipse(&dot, x, 6.6f, 2.9f, 2.9f);
        }
        break;
    }
    case Icon::History: {
        SolidBrush fill(paper);
        Pen ring(kBlue, 1.6f);
        g.FillEllipse(&fill, 2.0f, 2.0f, 12.0f, 12.0f);
        g.DrawEllipse(&ring, 2.0f, 2.0f, 12.0f, 12.0f);
        Line(g, ink, 1.6f, 8.0f, 4.5f, 8.0f, 8.4f);
        Line(g, ink, 1.6f, 8.0f, 8.4f, 11.0f, 10.0f);
        break;
    }
    case Icon::Symbols: {
        Cube(g, kPurple, 1.0f, 1.0f, 10.0f);
        Pen ring(ink, 1.4f);
        SolidBrush fill(Color(255, 200, 225, 245));
        Line(g, ink, 2.2f, 12.6f, 12.6f, 15.0f, 15.0f);
        g.FillEllipse(&fill, 7.5f, 7.5f, 6.0f, 6.0f);
        g.DrawEllipse(&ring, 7.5f, 7.5f, 6.0f, 6.0f);
        break;
    }
    case Icon::References: {
        SolidBrush dot(kBlue);
        Pen thin(ink, 1.2f);
        g.DrawEllipse(&thin, 1.0f, 1.0f, 8.0f, 8.0f);
        g.FillEllipse(&dot, 3.2f, 3.2f, 3.6f, 3.6f);
        Pen ring(ink, 1.4f);
        SolidBrush fill(Color(255, 200, 225, 245));
        Line(g, ink, 2.2f, 12.6f, 12.6f, 15.0f, 15.0f);
        g.FillEllipse(&fill, 7.5f, 7.5f, 6.0f, 6.0f);
        g.DrawEllipse(&ring, 7.5f, 7.5f, 6.0f, 6.0f);
        break;
    }
    case Icon::Reference: {
        SolidBrush dot(kBlue);
        Pen ring(ink, 1.2f);
        g.DrawEllipse(&ring, 4.0f, 4.0f, 8.0f, 8.0f);
        g.FillEllipse(&dot, 6.0f, 6.0f, 4.0f, 4.0f);
        break;
    }
    case Icon::SymbolClass:
        Line(g, ink, 1.0f, 5.0f, 5.0f, 11.0f, 5.0f);
        Line(g, ink, 1.0f, 8.0f, 5.0f, 8.0f, 12.0f);
        Line(g, ink, 1.0f, 8.0f, 12.0f, 11.0f, 12.0f);
        Box(g, kFolderEdge, kFolder, 1.5f, 2.5f, 5.0f, 5.0f);
        Box(g, kFolderEdge, kFolder, 10.5f, 3.0f, 4.0f, 4.0f);
        Box(g, kFolderEdge, kFolder, 10.5f, 10.0f, 4.0f, 4.0f);
        break;
    case Icon::SymbolEnum:
        Box(g, kFolderEdge, paper, 2.5f, 1.5f, 11.0f, 13.0f);
        for (const REAL y : {5.0f, 8.0f, 11.0f}) {
            Line(g, kFolderEdge, 1.6f, 4.5f, y, 6.0f, y);
            Line(g, ink, 1.0f, 7.5f, y, 11.5f, y);
        }
        break;
    case Icon::SymbolEnumerator:
        Box(g, kFolderEdge, paper, 1.5f, 4.5f, 13.0f, 7.0f);
        Line(g, kFolderEdge, 1.8f, 3.5f, 8.0f, 5.5f, 8.0f);
        Line(g, ink, 1.0f, 7.0f, 8.0f, 12.5f, 8.0f);
        break;
    case Icon::SymbolFunction:
        Cube(g, kPurple, 2.0f, 2.0f, 12.0f);
        break;
    case Icon::SymbolVariable: {
        const PointF outline[]{{1.5f, 7.0f}, {9.0f, 3.5f}, {14.5f, 6.0f}, {14.5f, 9.5f}, {7.0f, 13.0f}, {1.5f, 10.5f}};
        SolidBrush fill(paper);
        Pen pen(kBlue, 1.2f);
        g.FillPolygon(&fill, outline, ARRAYSIZE(outline));
        g.DrawPolygon(&pen, outline, ARRAYSIZE(outline));
        Line(g, kBlue, 1.2f, 1.5f, 7.0f, 7.0f, 9.5f);
        Line(g, kBlue, 1.2f, 7.0f, 9.5f, 14.5f, 6.0f);
        Line(g, kBlue, 1.2f, 7.0f, 9.5f, 7.0f, 13.0f);
        break;
    }
    case Icon::SymbolType:
        Line(g, kGreen, 2.0f, 3.0f, 3.5f, 13.0f, 3.5f);
        Line(g, kGreen, 2.0f, 8.0f, 3.5f, 8.0f, 14.0f);
        break;
    case Icon::SymbolMacro:
        Line(g, kPurple, 1.4f, 6.5f, 2.0f, 4.5f, 14.0f);
        Line(g, kPurple, 1.4f, 11.5f, 2.0f, 9.5f, 14.0f);
        Line(g, kPurple, 1.4f, 2.5f, 6.0f, 14.0f, 6.0f);
        Line(g, kPurple, 1.4f, 2.0f, 10.0f, 13.5f, 10.0f);
        break;
    case Icon::Commit:
        Line(g, kGreen, 2.2f, 8.0f, 11.5f, 8.0f, 2.5f);
        Line(g, kGreen, 2.2f, 8.0f, 2.2f, 4.0f, 6.2f);
        Line(g, kGreen, 2.2f, 8.0f, 2.2f, 12.0f, 6.2f);
        Line(g, ink, 1.6f, 2.5f, 14.2f, 13.5f, 14.2f);
        break;
    case Icon::UpdateCopy:
        Line(g, kBlue, 2.2f, 8.0f, 1.5f, 8.0f, 10.5f);
        Line(g, kBlue, 2.2f, 8.0f, 11.0f, 4.0f, 7.0f);
        Line(g, kBlue, 2.2f, 8.0f, 11.0f, 12.0f, 7.0f);
        Line(g, ink, 1.6f, 2.5f, 14.2f, 13.5f, 14.2f);
        break;
    case Icon::Differences:
        Box(g, ink, paper, 1.5f, 2.5f, 5.5f, 11.0f);
        Box(g, ink, paper, 9.0f, 2.5f, 5.5f, 11.0f);
        Line(g, kRed, 1.6f, 3.0f, 6.0f, 5.6f, 6.0f);
        Line(g, kGreen, 1.6f, 10.5f, 6.0f, 13.1f, 6.0f);
        Line(g, kGreen, 1.6f, 10.5f, 9.0f, 13.1f, 9.0f);
        break;
    case Icon::Revert: {
        Pen pen(kBlue, 2.0f);
        g.DrawArc(&pen, 3.0f, 4.5f, 10.0f, 9.0f, 250.0f, 200.0f);
        Line(g, kBlue, 2.0f, 6.5f, 4.6f, 3.0f, 4.6f);
        const PointF head[]{{5.6f, 0.8f}, {5.6f, 8.4f}, {0.8f, 4.6f}};
        SolidBrush fill(kBlue);
        g.FillPolygon(&fill, head, ARRAYSIZE(head));
        break;
    }
    case Icon::Branch:
    case Icon::Merge: {
        const bool up = icon == Icon::Branch; // the arrows are at the two ends, otherwise at the common one
        Line(g, kBlue, 2.0f, 8.0f, 14.0f, 8.0f, up ? 9.0f : 3.0f);
        Line(g, kBlue, 2.0f, 8.0f, 9.0f, 3.5f, up ? 4.5f : 13.0f);
        Line(g, kBlue, 2.0f, 8.0f, 9.0f, 12.5f, up ? 4.5f : 13.0f);
        const PointF left[]{{1.2f, 6.8f}, {1.6f, 2.0f}, {6.2f, 3.4f}};
        const PointF right[]{{14.8f, 6.8f}, {14.4f, 2.0f}, {9.8f, 3.4f}};
        const PointF top[]{{4.4f, 5.4f}, {8.0f, 0.8f}, {11.6f, 5.4f}};
        SolidBrush fill(kBlue);
        if (up) {
            g.FillPolygon(&fill, left, ARRAYSIZE(left));
            g.FillPolygon(&fill, right, ARRAYSIZE(right));
        } else {
            g.FillPolygon(&fill, top, ARRAYSIZE(top));
        }
        break;
    }
    case Icon::Unversioned: // files with a question mark
    case Icon::Ignored: {
        Box(g, ink, paper, 2.5f, 1.5f, 8.0f, 12.5f);
        if (icon == Icon::Unversioned) {
            Pen pen(kBlue, 1.8f);
            g.DrawArc(&pen, 7.0f, 4.5f, 5.5f, 5.5f, 180.0f, 225.0f);
            Line(g, kBlue, 1.8f, 9.7f, 10.4f, 9.7f, 11.6f);
            Line(g, kBlue, 1.8f, 9.7f, 13.2f, 9.7f, 15.0f);
        } else { // or a sign for no entry
            Pen pen(kRed, 1.6f);
            g.DrawEllipse(&pen, 6.8f, 6.8f, 7.6f, 7.6f);
            Line(g, kRed, 1.6f, 8.2f, 13.0f, 13.0f, 8.2f);
        }
        break;
    }
    case Icon::Check:
        Line(g, ink, 2.0f, 3.0f, 8.0f, 6.7f, 11.7f);
        Line(g, ink, 2.0f, 6.0f, 11.7f, 13.0f, 4.5f);
        break;
    case Icon::Count:
        break;
    }
}

/// On a grid of 10 x 16 units.
void DrawDot(Graphics& g, vc::State state)
{
    if (state == vc::State::None || state == vc::State::Ignored) {
        return;
    }
    const RectF area(2.0f, 5.0f, 6.0f, 6.0f);
    if (state == vc::State::Unversioned) {
        Pen ring(ink, 1.4f);
        g.DrawEllipse(&ring, area);
        return;
    }
    SolidBrush fill(state == vc::State::Normal                                      ? kGreen
                    : state == vc::State::Conflicted || state == vc::State::Missing ? kRed
                                                                                    : kWarning);
    g.FillEllipse(&fill, area);
}

/// On a grid of 16 x 16 units.
void DrawSign(Graphics& g, vc::State state)
{
    switch (state) {
    case vc::State::Normal: // a folder that has changes below
        Line(g, kGreen, 2.0f, 3.0f, 8.5f, 6.5f, 12.0f);
        Line(g, kGreen, 2.0f, 6.0f, 12.0f, 13.0f, 4.0f);
        break;
    case vc::State::Added:
        Line(g, kGreen, 2.4f, 8.0f, 3.0f, 8.0f, 13.0f);
        Line(g, kGreen, 2.4f, 3.0f, 8.0f, 13.0f, 8.0f);
        break;
    case vc::State::Modified: {
        const GraphicsState before = g.Save();
        g.TranslateTransform(8.0f, 8.0f);
        g.RotateTransform(45.0f);
        SolidBrush body(kWarning);
        g.FillRectangle(&body, -1.9f, -7.0f, 3.8f, 10.0f);
        const PointF tip[]{{-1.9f, 3.6f}, {1.9f, 3.6f}, {0.0f, 7.4f}};
        SolidBrush point(ink);
        g.FillPolygon(&point, tip, ARRAYSIZE(tip));
        g.Restore(before);
        break;
    }
    case vc::State::Replaced:
        Circle(g);
        break;
    case vc::State::Deleted:
        Line(g, kRed, 2.4f, 3.5f, 3.5f, 12.5f, 12.5f);
        Line(g, kRed, 2.4f, 12.5f, 3.5f, 3.5f, 12.5f);
        break;
    case vc::State::Missing:
    case vc::State::Conflicted: {
        const PointF triangle[]{{8.0f, 1.0f}, {15.0f, 14.0f}, {1.0f, 14.0f}};
        SolidBrush fill(state == vc::State::Missing ? kWarning : kRed);
        g.FillPolygon(&fill, triangle, ARRAYSIZE(triangle));
        const Color mark = state == vc::State::Missing ? Color(255, 60, 60, 60) : kWhite;
        Line(g, mark, 1.8f, 8.0f, 5.5f, 8.0f, 9.8f);
        Line(g, mark, 1.8f, 8.0f, 11.2f, 8.0f, 13.0f);
        break;
    }
    case vc::State::Ignored: {
        Pen pen(ink, 1.4f);
        g.DrawEllipse(&pen, 3.0f, 3.0f, 10.0f, 10.0f);
        Line(g, ink, 1.4f, 4.8f, 11.2f, 11.2f, 4.8f);
        break;
    }
    case vc::State::Unversioned: {
        Pen pen(ink, 1.8f);
        g.DrawArc(&pen, 4.8f, 2.2f, 6.0f, 6.0f, 180.0f, 225.0f);
        Line(g, ink, 1.8f, 8.0f, 9.0f, 8.0f, 10.4f);
        Line(g, ink, 1.8f, 8.0f, 12.0f, 8.0f, 13.8f);
        break;
    }
    default:
        break;
    }
}

void SetColors(bool dark)
{
    ink   = dark ? Color(255, 190, 190, 190) : Color(255, 90, 90, 90);
    paper = dark ? Color(255, 50, 50, 50) : kWhite;
}

/// Draws an icon on a grid that is 16 units high.
template <typename F>
void AddIcon(HIMAGELIST list, int width, int height, const F& draw)
{
    Bitmap bitmap(width, height, PixelFormat32bppARGB);
    {
        Graphics g(&bitmap);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.ScaleTransform(height / 16.0f, height / 16.0f);
        draw(g);
    }
    HICON icon = nullptr;
    if (bitmap.GetHICON(&icon) == Ok) {
        ImageList_AddIcon(list, icon);
        DestroyIcon(icon);
    }
}

} // namespace

HIMAGELIST CreateIcons(int size, bool dark)
{
    SetColors(dark);
    constexpr int count = static_cast<int>(Icon::Count);
    HIMAGELIST list = ImageList_Create(size, size, ILC_COLOR32, count, 0);
    for (int i = 0; list && i < count; ++i) {
        AddIcon(list, size, size, [i](Graphics& g) { Draw(g, static_cast<Icon>(i)); });
    }
    return list;
}

HIMAGELIST CreateStateIcons(int height, bool dark, bool dots)
{
    SetColors(dark);
    const int width     = dots ? MulDiv(height, 10, 16) : height;
    constexpr int count = static_cast<int>(vc::State::Conflicted) + 1;
    HIMAGELIST list = ImageList_Create(width, height, ILC_COLOR32, count + 1, 0);
    for (int i = -1; list && i < count; ++i) { // a tree never shows the first one
        AddIcon(list, width, height, [i, dots](Graphics& g) {
            const auto state = static_cast<vc::State>(std::max(i, 0));
            if (state == vc::State::None || (dots && state == vc::State::Ignored)) { // a picture without any alpha would be taken for a black one
                const SolidBrush faint(Color(1, 128, 128, 128));
                g.FillRectangle(&faint, 0, 0, 1, 1);
                return;
            }
            dots ? DrawDot(g, state) : DrawSign(g, state);
        });
    }
    return list;
}

HBITMAP CreateIconBitmap(HIMAGELIST icons, std::initializer_list<Icon> row)
{
    int width  = 0;
    int height = 0;
    ImageList_GetIconSize(icons, &width, &height);
    BITMAPINFO info{{sizeof(BITMAPINFOHEADER), width * static_cast<int>(row.size()), -height, 1, 32, BI_RGB}};
    void* bits = nullptr;
    const HDC dc = CreateCompatibleDC(nullptr);
    const HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    const HGDIOBJ before = SelectObject(dc, bitmap);
    int x = 0;
    for (const Icon icon : row) {
        if (icon != Icon::Count) {
            const HICON picture = ImageList_GetIcon(icons, static_cast<int>(icon), ILD_NORMAL);
            DrawIconEx(dc, x, 0, picture, width, height, 0, nullptr, DI_NORMAL); // on nothing, so its transparency stays
            DestroyIcon(picture);
        }
        x += width;
    }
    SelectObject(dc, before);
    DeleteDC(dc);
    return bitmap;
}

void SetMenuPicture(HMENU menu, UINT id, HBITMAP bitmap)
{
    MENUITEMINFOW item{sizeof(item)};
    item.fMask    = MIIM_BITMAP;
    item.hbmpItem = bitmap;
    SetMenuItemInfoW(menu, id, FALSE, &item);
}
