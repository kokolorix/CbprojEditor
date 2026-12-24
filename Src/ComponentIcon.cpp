#include "ComponentIcon.h"

#include <objidl.h>

#include <algorithm>

// The GDI+ headers use min and max, which NOMINMAX removes.
namespace Gdiplus {
using std::max;
using std::min;
}
#include <gdiplus.h>

namespace form {

void DrawComponentIcon(Gdiplus::Graphics& g, const vcl::Class* type, bool dark)
{
    using Gdiplus::Color;
    using Gdiplus::PointF;
    const Color accentColor = dark ? Color(0x6C, 0xB0, 0xF0) : Color(0x2B, 0x6C, 0xB0);
    const Color lineColor   = dark ? Color(0xB8, 0xB8, 0xB8) : Color(0x60, 0x60, 0x60);
    const Gdiplus::Pen line(lineColor, 1.4F);
    const Gdiplus::Pen accent(accentColor, 1.6F);
    const Gdiplus::SolidBrush fill(accentColor);
    const Gdiplus::SolidBrush solid(lineColor);
    const Gdiplus::SolidBrush yellow(Color(0xE8, 0xB3, 0x39));
    const auto is = [type](std::initializer_list<const wchar_t*> names) {
        return type && std::ranges::any_of(names, [type](const wchar_t* name) { return type->Is(name); });
    };
    const auto frame = [&](float x, float y, float width, float height) { g.DrawRectangle(&line, x, y, width, height); };
    const auto down = [&](float x, float y) { // a small arrow
        const PointF points[]{{x - 3, y - 1.5F}, {x + 3, y - 1.5F}, {x, y + 2}};
        g.FillPolygon(&fill, points, 3);
    };
    const auto check = [&](float x, float y) {
        const PointF points[]{{x, y + 3}, {x + 2.5F, y + 5.5F}, {x + 7, y}};
        g.DrawLines(&accent, points, 3);
    };

    // The more special ones first.
    if (is({L"TCommonDialog", L"TCustomFileDialog"})) { // a folder
        g.FillRectangle(&yellow, 6.F, 8.F, 7.F, 4.F);
        g.FillRectangle(&yellow, 6.F, 10.F, 16.F, 10.F);
    } else if (is({L"TTimer"})) {
        g.DrawEllipse(&accent, 6.F, 6.F, 16.F, 16.F);
        g.DrawLine(&line, 14.F, 14.F, 14.F, 9.F);
        g.DrawLine(&line, 14.F, 14.F, 18.F, 14.F);
    } else if (is({L"TMenu", L"TCustomActionList"})) {
        frame(6, 6, 16, 16);
        for (const float y : {10.F, 14.F, 18.F}) {
            g.DrawLine(&accent, 9.F, y, 19.F, y);
        }
    } else if (is({L"TCustomImageList"})) {
        frame(5, 5, 13, 13);
        g.FillRectangle(&fill, 10.F, 10.F, 13.F, 13.F);
    } else if (is({L"TDataSource"})) {
        frame(6, 7, 10, 14);
        g.DrawLine(&accent, 11.F, 14.F, 22.F, 14.F);
        g.DrawLine(&accent, 19.F, 11.F, 22.F, 14.F);
        g.DrawLine(&accent, 19.F, 17.F, 22.F, 14.F);
    } else if (is({L"TDataSet", L"TCustomConnection"})) { // a cylinder
        g.DrawEllipse(&accent, 7.F, 6.F, 14.F, 5.F);
        g.DrawLine(&accent, 7.F, 8.5F, 7.F, 19.5F);
        g.DrawLine(&accent, 21.F, 8.5F, 21.F, 19.5F);
        g.DrawArc(&accent, 7.F, 17.F, 14.F, 5.F, 0.F, 180.F);
    } else if (is({L"TCustomCheckBox", L"TDBCheckBox"})) {
        frame(7, 7, 14, 14);
        check(10.5F, 11);
    } else if (is({L"TRadioButton"})) {
        g.DrawEllipse(&line, 7.F, 7.F, 14.F, 14.F);
        g.FillEllipse(&fill, 11.F, 11.F, 6.F, 6.F);
    } else if (is({L"TCustomRadioGroup", L"TCustomGroupBox"})) {
        frame(5, 8, 18, 14);
        g.FillRectangle(&fill, 8.F, 6.F, 8.F, 3.F);
    } else if (is({L"TCustomButton", L"TSpeedButton", L"TToolButton"})) {
        frame(4, 9, 20, 10);
        g.DrawLine(&accent, 9.F, 14.F, 19.F, 14.F);
    } else if (is({L"TCustomLabel", L"TSkLabel", L"TCustomStaticText", L"TCustomLinkLabel"})) { // an A
        const PointF points[]{{8, 21}, {14, 7}, {20, 21}};
        g.DrawLines(&accent, points, 3);
        g.DrawLine(&accent, 10.F, 16.F, 18.F, 16.F);
    } else if (is({L"TCustomCombo", L"TCustomComboBoxEx", L"TDateTimePicker", L"TCommonCalendar"})) {
        frame(4, 9, 20, 10);
        down(19, 14);
        g.DrawLine(&line, 7.F, 14.F, 13.F, 14.F);
    } else if (is({L"TCustomMemo"})) {
        frame(5, 6, 18, 16);
        for (const float y : {10.F, 14.F, 18.F}) {
            g.DrawLine(&line, 8.F, y, y == 18.F ? 15.F : 20.F, y);
        }
    } else if (is({L"TCustomEdit"})) {
        frame(4, 9, 20, 10);
        g.DrawLine(&accent, 8.F, 11.F, 8.F, 17.F);
    } else if (is({L"TCustomGrid"})) {
        frame(5, 6, 18, 16);
        g.FillRectangle(&fill, 5.F, 6.F, 18.F, 4.F);
        g.DrawLine(&line, 5.F, 14.F, 23.F, 14.F);
        g.DrawLine(&line, 5.F, 18.F, 23.F, 18.F);
        g.DrawLine(&line, 11.F, 6.F, 11.F, 22.F);
        g.DrawLine(&line, 17.F, 6.F, 17.F, 22.F);
    } else if (is({L"TCustomTreeView", L"TCustomOutline"})) {
        g.FillRectangle(&fill, 6.F, 6.F, 5.F, 5.F);
        g.DrawLine(&line, 8.5F, 11.F, 8.5F, 20.F);
        g.DrawLine(&line, 8.5F, 14.F, 13.F, 14.F);
        g.DrawLine(&line, 8.5F, 20.F, 13.F, 20.F);
        g.FillRectangle(&solid, 13.F, 12.F, 8.F, 4.F);
        g.FillRectangle(&solid, 13.F, 18.F, 8.F, 4.F);
    } else if (is({L"TCustomListBox", L"TCustomMultiSelectListControl", L"TCustomListView", L"TCustomListControl"})) {
        frame(5, 6, 18, 16);
        g.FillRectangle(&fill, 7.F, 12.F, 14.F, 4.F);
        g.DrawLine(&line, 8.F, 9.5F, 18.F, 9.5F);
        g.DrawLine(&line, 8.F, 18.5F, 16.F, 18.5F);
    } else if (is({L"TCustomTabControl"})) {
        frame(5, 10, 18, 12);
        g.FillRectangle(&fill, 5.F, 6.F, 7.F, 4.F);
        frame(12, 6, 6, 4);
    } else if (is({L"TToolBar", L"TCoolBar", L"TCustomControlBar", L"TCustomActionBar"})) {
        frame(4, 9, 20, 10);
        for (const float x : {7.F, 12.F, 17.F}) {
            g.FillRectangle(&fill, x, 12.F, 3.5F, 4.F);
        }
    } else if (is({L"TCustomStatusBar"})) {
        frame(4, 6, 20, 16);
        g.FillRectangle(&fill, 4.F, 18.F, 20.F, 4.F);
    } else if (is({L"TProgressBar", L"TCustomGauge", L"TGauge"})) {
        frame(4, 10, 20, 8);
        g.FillRectangle(&fill, 6.F, 12.F, 10.F, 4.F);
    } else if (is({L"TTrackBar"})) {
        g.DrawLine(&line, 4.F, 14.F, 24.F, 14.F);
        g.FillRectangle(&fill, 11.F, 9.F, 4.F, 10.F);
    } else if (is({L"TScrollBar", L"TCustomUpDown", L"TSpinButton"})) {
        frame(10, 5, 8, 18);
        down(14, 19);
        const PointF points[]{{11, 10.5F}, {17, 10.5F}, {14, 7}};
        g.FillPolygon(&fill, points, 3);
    } else if (is({L"TImage", L"TDBImage", L"TCustomImage", L"TVirtualImage", L"TSkSvg", L"TSkAnimatedImage"})) {
        frame(5, 6, 18, 16);
        g.FillEllipse(&yellow, 16.F, 8.F, 4.F, 4.F);
        const PointF points[]{{6, 21}, {11, 13}, {15, 18}, {17, 16}, {22, 21}};
        g.FillPolygon(&fill, points, 5);
    } else if (is({L"TShape"})) {
        g.FillRectangle(&fill, 5.F, 6.F, 10.F, 10.F);
        g.DrawEllipse(&line, 11.F, 11.F, 11.F, 11.F);
    } else if (is({L"TBevel", L"TSplitter"})) {
        g.DrawLine(&line, 14.F, 5.F, 14.F, 23.F);
        g.DrawLine(&accent, 9.F, 14.F, 5.F, 14.F);
        g.DrawLine(&accent, 19.F, 14.F, 23.F, 14.F);
    } else if (is({L"TPaintBox", L"TSkPaintBox", L"TSkAnimatedPaintBox"})) {
        frame(5, 6, 18, 16);
        const PointF points[]{{8, 18}, {11, 10}, {15, 17}, {20, 9}};
        g.DrawCurve(&accent, points, 4);
    } else if (is({L"TCustomPanel", L"TScrollingWinControl", L"TCustomFrame"})) {
        frame(5, 6, 18, 16);
        g.DrawLine(&accent, 5.F, 22.F, 23.F, 22.F);
        g.DrawLine(&accent, 23.F, 6.F, 23.F, 22.F);
    } else if (is({L"TControl"})) {
        frame(5, 7, 18, 14);
        g.FillRectangle(&fill, 5.F, 7.F, 18.F, 4.F);
    } else { // a part with a plug
        frame(7, 9, 14, 12);
        g.FillRectangle(&fill, 10.F, 6.F, 3.F, 3.F);
        g.FillRectangle(&fill, 15.F, 6.F, 3.F, 3.F);
    }
}

HIMAGELIST CreateComponentIcons(const std::vector<const vcl::Class*>& types, int size, bool dark)
{
    const HIMAGELIST list = ImageList_Create(size, size, ILC_COLOR32, static_cast<int>(types.size()), 1);
    for (const vcl::Class* type : types) {
        Gdiplus::Bitmap bitmap(size, size, PixelFormat32bppPARGB);
        {
            Gdiplus::Graphics graphics(&bitmap);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            const float scale = static_cast<float>(size) / 22; // without most of the margin
            graphics.ScaleTransform(scale, scale);
            graphics.TranslateTransform(-3, -3);
            DrawComponentIcon(graphics, type, dark);
        }
        HBITMAP picture = nullptr;
        bitmap.GetHBITMAP(Gdiplus::Color(0, 0, 0, 0), &picture);
        ImageList_Add(list, picture, nullptr);
        DeleteObject(picture);
    }
    return list;
}

} // namespace form
