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

    const auto page = [&] { // with a folded corner
        const PointF points[]{{7, 5}, {17, 5}, {21, 9}, {21, 23}, {7, 23}, {7, 5}};
        g.DrawLines(&line, points, 6);
        g.DrawLine(&line, 17.F, 5.F, 17.F, 9.F);
        g.DrawLine(&line, 17.F, 9.F, 21.F, 9.F);
    };
    const auto bolt = [&](float x, float y) { // about 8 by 12
        const PointF points[]{{x + 5, y}, {x, y + 7}, {x + 3.5F, y + 7}, {x + 2, y + 12}, {x + 8, y + 4.5F}, {x + 4.5F, y + 4.5F}};
        g.FillPolygon(&yellow, points, 6);
    };
    const auto cylinder = [&](float x, float y, float width, float height) {
        g.DrawEllipse(&accent, x, y, width, 4.F);
        g.DrawLine(&accent, x, y + 2, x, y + height - 2);
        g.DrawLine(&accent, x + width, y + 2, x + width, y + height - 2);
        g.DrawArc(&accent, x, y + height - 4, width, 4.F, 0.F, 180.F);
        g.DrawArc(&accent, x, y + height / 2 - 2, width, 4.F, 0.F, 180.F);
    };
    const auto folder = [&] {
        g.FillRectangle(&yellow, 5.F, 7.F, 7.F, 4.F);
        g.FillRectangle(&yellow, 5.F, 9.F, 17.F, 11.F);
    };
    const auto lens = [&](float x, float y) {
        g.DrawEllipse(&line, x, y, 7.F, 7.F);
        g.DrawLine(&line, x + 6, y + 6, x + 9, y + 9);
    };
    const auto bubble = [&](float x, float y, float width, float height) {
        const PointF points[]{{x + 3, y + height}, {x + 3, y + height + 4}, {x + 7, y + height}};
        g.FillRectangle(&fill, x, y, width, height);
        g.FillPolygon(&fill, points, 3);
    };

    // The more special ones first.
    if (is({L"TXMLDocument"})) {
        page();
        const PointF left[]{{12, 12}, {9.5F, 15}, {12, 18}};
        const PointF right[]{{16, 12}, {18.5F, 15}, {16, 18}};
        g.DrawLines(&accent, left, 3);
        g.DrawLines(&accent, right, 3);
    } else if (is({L"TCustomApplicationEvents"})) { // a window and a bolt
        frame(5, 6, 16, 14);
        g.FillRectangle(&fill, 5.F, 6.F, 16.F, 4.F);
        bolt(14, 11);
    } else if (is({L"TColorDialog"})) {
        const Gdiplus::SolidBrush red(Color(0xD0, 0x50, 0x45));
        const Gdiplus::SolidBrush green(Color(0x4F, 0xA3, 0x5B));
        g.FillRectangle(&red, 6.F, 6.F, 7.F, 7.F);
        g.FillRectangle(&yellow, 15.F, 6.F, 7.F, 7.F);
        g.FillRectangle(&green, 6.F, 15.F, 7.F, 7.F);
        g.FillRectangle(&fill, 15.F, 15.F, 7.F, 7.F);
    } else if (is({L"TFontDialog"})) { // two letters
        const PointF large[]{{5, 21}, {10.5F, 6}, {16, 21}};
        g.DrawLines(&accent, large, 3);
        g.DrawLine(&accent, 7.F, 16.F, 14.F, 16.F);
        g.DrawEllipse(&line, 17.F, 15.F, 5.F, 6.F);
        g.DrawLine(&line, 22.F, 14.5F, 22.F, 21.5F);
    } else if (is({L"TPrintDialog", L"TPrinterSetupDialog", L"TPageSetupDialog"})) {
        frame(9, 5, 10, 6);
        g.FillRectangle(&fill, 5.F, 11.F, 18.F, 7.F);
        const Gdiplus::SolidBrush paper(dark ? Color(0x2B, 0x2B, 0x2B) : Color(0xFF, 0xFF, 0xFF));
        g.FillRectangle(&paper, 9.F, 15.F, 10.F, 8.F);
        frame(9, 15, 10, 8);
    } else if (is({L"TFindDialog"})) {
        g.DrawEllipse(&accent, 6.F, 6.F, 11.F, 11.F);
        g.DrawLine(&accent, 15.5F, 15.5F, 22.F, 22.F);
    } else if (is({L"TSaveDialog", L"TSavePictureDialog", L"TCustomFileSaveDialog"})) { // into the folder
        folder();
        g.DrawLine(&accent, 17.F, 10.F, 17.F, 20.F);
        down(17, 21);
    } else if (is({L"TCommonDialog", L"TCustomFileDialog"})) {
        folder();
        const PointF front[]{{5, 20}, {9, 13}, {25, 13}, {21, 20}};
        g.FillPolygon(&fill, front, 4);
    } else if (is({L"TCustomTaskDialog"})) {
        frame(5, 6, 18, 16);
        g.FillEllipse(&fill, 8.F, 9.F, 5.F, 5.F);
        g.DrawLine(&line, 15.F, 11.5F, 20.F, 11.5F);
        g.FillRectangle(&solid, 15.F, 17.F, 6.F, 3.F);
    } else if (is({L"TCustomTrayIcon"})) {
        bubble(9, 5, 13, 8);
        g.FillRectangle(&solid, 4.F, 19.F, 20.F, 4.F);
    } else if (is({L"TCustomHint"})) {
        bubble(5, 7, 18, 10);
    } else if (is({L"TTimer"})) {
        g.DrawEllipse(&accent, 6.F, 7.F, 16.F, 16.F);
        g.DrawLine(&accent, 11.F, 4.5F, 17.F, 4.5F);
        g.DrawLine(&line, 14.F, 15.F, 14.F, 10.F);
        g.DrawLine(&line, 14.F, 15.F, 18.F, 15.F);
    } else if (is({L"TPopupMenu"})) {
        frame(9, 8, 13, 14);
        g.FillRectangle(&fill, 11.F, 13.F, 9.F, 3.5F);
        g.DrawLine(&line, 11.F, 11.F, 18.F, 11.F);
        g.DrawLine(&line, 11.F, 19.F, 18.F, 19.F);
        const PointF pointer[]{{5, 4}, {5, 12}, {7.2F, 10}, {10.5F, 10}};
        g.FillPolygon(&solid, pointer, 4);
    } else if (is({L"TMenu"})) { // a bar with an open menu
        g.FillRectangle(&fill, 4.F, 6.F, 20.F, 4.F);
        frame(6, 10, 11, 12);
        for (const float y : {13.F, 16.F, 19.F}) {
            g.DrawLine(&line, 8.5F, y, 14.5F, y);
        }
    } else if (is({L"TCustomActionManager"})) { // actions on bars
        frame(4, 6, 20, 16);
        for (const float x : {7.F, 12.F, 17.F}) {
            g.FillRectangle(&fill, x, 8.5F, 3.5F, 3.5F);
        }
        g.DrawLine(&line, 4.F, 14.F, 24.F, 14.F);
        bolt(10, 12.5F);
    } else if (is({L"TContainedActionList"})) {
        bolt(4, 8);
        for (const float y : {9.F, 14.F, 19.F}) {
            g.DrawLine(&accent, 14.F, y, 23.F, y);
        }
    } else if (is({L"TBaseImageList", L"TCustomImageCollection"})) { // a picture before others
        g.DrawLine(&line, 10.F, 5.F, 23.F, 5.F);
        g.DrawLine(&line, 23.F, 5.F, 23.F, 17.F);
        frame(5, 9, 15, 13);
        g.FillEllipse(&yellow, 14.F, 11.F, 3.5F, 3.5F);
        const PointF points[]{{6, 21}, {10, 14}, {13, 18}, {15, 16.5F}, {19, 21}};
        g.FillPolygon(&fill, points, 5);
    } else if (is({L"TDataSource"})) {
        frame(6, 7, 10, 14);
        g.DrawLine(&accent, 11.F, 14.F, 22.F, 14.F);
        g.DrawLine(&accent, 19.F, 11.F, 22.F, 14.F);
        g.DrawLine(&accent, 19.F, 17.F, 22.F, 14.F);
    } else if (is({L"TFDCustomTransaction"})) {
        cylinder(5, 5, 12, 16);
        check(15, 15);
    } else if (is({L"TFDTable", L"TADOTable", L"TSQLTable", L"TCustomClientDataSet", L"TFDCustomMemTable"})) {
        frame(5, 6, 18, 16);
        g.FillRectangle(&fill, 5.F, 6.F, 18.F, 5.F);
        g.DrawLine(&line, 5.F, 16.5F, 23.F, 16.5F);
        g.DrawLine(&line, 14.F, 6.F, 14.F, 22.F);
    } else if (is({L"TFDCustomStoredProc", L"TADOStoredProc", L"TSQLStoredProc", L"TADOCommand", L"TFDCustomCommand", L"TFDScript"})) {
        cylinder(5, 5, 12, 16);
        const PointF run[]{{16, 13}, {24, 18}, {16, 23}};
        g.FillPolygon(&yellow, run, 3);
    } else if (is({L"TDataSet"})) { // what looks for data
        cylinder(5, 5, 12, 16);
        lens(14, 13);
    } else if (is({L"TCustomConnection"})) { // a cylinder with a line
        cylinder(11, 5, 12, 17);
        g.DrawLine(&line, 4.F, 14.F, 11.F, 14.F);
        g.FillEllipse(&solid, 3.F, 12.F, 4.F, 4.F);
    } else if (is({L"TCustomProvider"})) {
        cylinder(4, 6, 9, 15);
        g.DrawLine(&line, 15.F, 11.F, 23.F, 11.F);
        g.DrawLine(&line, 20.F, 8.F, 23.F, 11.F);
        g.DrawLine(&line, 15.F, 17.F, 23.F, 17.F);
        g.DrawLine(&line, 15.F, 17.F, 18.F, 20.F);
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
