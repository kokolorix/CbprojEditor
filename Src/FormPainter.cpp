#include "FormPainter.h"

#include <objidl.h>
#include <shlwapi.h>
#include <vssym32.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <utility>

// The GDI+ headers use min and max, which NOMINMAX removes.
namespace Gdiplus {
using std::max;
using std::min;
}
#include <gdiplus.h>

#include "ComponentIcon.h"
#include "Project.h"

#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "shlwapi.lib")

using Microsoft::WRL::ComPtr;

namespace form {
namespace {

constexpr int kTitleHeight = 30; // pixels of the form
constexpr int kMenuHeight  = 20;
constexpr int kScrollSize  = 17;
constexpr COLORREF kFrameColor = RGB(0x9A, 0x9A, 0x9A);

int Width(const RECT& rect)
{
    return rect.right - rect.left;
}

int Height(const RECT& rect)
{
    return rect.bottom - rect.top;
}

bool Same(std::wstring_view a, std::wstring_view b)
{
    return EqualNoCase(a, b);
}

/// Fills without a brush of its own.
void Fill(HDC dc, const RECT& rect, COLORREF color)
{
    const COLORREF previous = SetBkColor(dc, color);
    ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &rect, nullptr, 0, nullptr);
    SetBkColor(dc, previous);
}

void Frame(HDC dc, const RECT& rect, COLORREF color)
{
    Fill(dc, {rect.left, rect.top, rect.right, rect.top + 1}, color);
    Fill(dc, {rect.left, rect.bottom - 1, rect.right, rect.bottom}, color);
    Fill(dc, {rect.left, rect.top, rect.left + 1, rect.bottom}, color);
    Fill(dc, {rect.right - 1, rect.top, rect.right, rect.bottom}, color);
}

/// A raised or sunken edge.
void Edge(HDC dc, const RECT& rect, int width, bool raised)
{
    const COLORREF light = GetSysColor(COLOR_BTNHIGHLIGHT);
    const COLORREF dark  = GetSysColor(COLOR_BTNSHADOW);
    for (int i = 0; i < width; ++i) {
        const RECT r{rect.left + i, rect.top + i, rect.right - i, rect.bottom - i};
        Fill(dc, {r.left, r.top, r.right, r.top + 1}, raised ? light : dark);
        Fill(dc, {r.left, r.top, r.left + 1, r.bottom}, raised ? light : dark);
        Fill(dc, {r.left, r.bottom - 1, r.right, r.bottom}, raised ? dark : light);
        Fill(dc, {r.right - 1, r.top, r.right, r.bottom}, raised ? dark : light);
    }
}

/// The dashed frame that C++Builder draws around what shows nothing.
void DashedFrame(HDC dc, const RECT& rect, COLORREF color = RGB(0x80, 0x80, 0x80))
{
    const HPEN pen = CreatePen(PS_DOT, 1, color);
    const HGDIOBJ previousPen   = SelectObject(dc, pen);
    const HGDIOBJ previousBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    const int mode = SetBkMode(dc, TRANSPARENT);
    Rectangle(dc, rect.left, rect.top, rect.right, rect.bottom);
    SetBkMode(dc, mode);
    SelectObject(dc, previousBrush);
    SelectObject(dc, previousPen);
    DeleteObject(pen);
}

UINT HorizontalFormat(const std::wstring& alignment)
{
    return Same(alignment, L"taCenter") ? DT_CENTER : Same(alignment, L"taRightJustify") ? DT_RIGHT : DT_LEFT;
}

/// What a control bound to a field shows while there is no data: its name.
bool IsDataControl(const Component& component)
{
    return component.like && component.like->Find(L"DataField");
}

/// Its own one or that of the parent.
Font StoredFontOf(const Component& component)
{
    const bool own = std::ranges::any_of(component.layers, [](const dfm::Object* layer) {
        return std::ranges::any_of(layer->properties, [](const dfm::Property& p) { return p.name.starts_with(L"Font."); });
    });
    Font font;
    if (component.parent) {
        font = StoredFontOf(*component.parent);
    }
    if (!own || component.Boolean(L"ParentFont", false)) {
        return font;
    }
    font.height = static_cast<int>(component.Integer(L"Font.Height", font.height));
    if (const std::wstring name = component.Text(L"Font.Name"); !name.empty()) {
        font.name = name;
    }
    font.color     = component.Name(L"Font.Color", font.color);
    font.bold      = component.Has(L"Font.Style", L"fsBold", font.bold);
    font.italic    = component.Has(L"Font.Style", L"fsItalic", font.italic);
    font.underline = component.Has(L"Font.Style", L"fsUnderline", font.underline);
    font.strikeOut = component.Has(L"Font.Style", L"fsStrikeOut", font.strikeOut);
    return font;
}

} // namespace

Font FontOf(const Component& component)
{
    Font font = StoredFontOf(component);
    if (component.Is(L"TCustomRibbon") || component.Is(L"TCustomRibbonPage") || component.Is(L"TCustomRibbonGroup")) {
        font.name = L"Segoe UI"; // so does C++Builder: the widths of the groups that it stores are those of this font
    } else if (component.Is(L"TCustomActionMainMenuBar") && !component.Find(L"Font.Height")) {
        font = {}; // that of the menus of Windows
        font.name   = L"Segoe UI";
        font.height = -12;
    }
    return font;
}

COLORREF ColorOf(const Component& component)
{
    if (const std::wstring name = component.Name(L"Color"); !name.empty() && !component.Boolean(L"ParentColor", false)) {
        if (const auto color = vcl::ParseColor(name); color && !Same(name, L"clNone") && !Same(name, L"clDefault")) {
            return *color;
        }
    }
    // Lists and fields have a background of their own.
    for (const wchar_t* type : {L"TCustomEdit", L"TCustomCombo", L"TCustomListBox", L"TCustomListControl",
                                L"TCustomMultiSelectListControl", L"TCustomGrid", L"TCustomTreeView"}) {
        if (component.Is(type)) {
            return GetSysColor(COLOR_WINDOW);
        }
    }
    return component.parent ? ColorOf(*component.parent) : GetSysColor(COLOR_BTNFACE);
}

Painter::~Painter()
{
    Reset();
    SetScale(0);
}

void Painter::Reset()
{
    pictures_.clear();
    for (const auto& [component, list] : images_) {
        if (list) {
            ImageList_Destroy(list);
        }
    }
    images_.clear();
}

void Painter::SetScale(double scale)
{
    if (scale == scale_) {
        return;
    }
    scale_ = scale;
    for (const auto& [name, theme] : themes_) {
        if (theme) {
            CloseThemeData(theme);
        }
    }
    themes_.clear();
    for (const auto& [key, font] : fonts_) {
        DeleteObject(font);
    }
    fonts_.clear();
}

int Painter::Scaled(int value) const
{
    return static_cast<int>(std::lround(value * scale_));
}

RECT Painter::Scaled(const RECT& rect) const
{
    return {Scaled(rect.left), Scaled(rect.top), Scaled(rect.right), Scaled(rect.bottom)};
}

HTHEME Painter::ThemeFor(const wchar_t* name)
{
    const auto [it, added] = themes_.try_emplace(name);
    if (added) {
        it->second = OpenThemeDataForDpi(nullptr, name, static_cast<UINT>(std::max(48, Scaled(USER_DEFAULT_SCREEN_DPI))));
    }
    return it->second;
}

HFONT CreateHandle(const Font& font, double scale)
{
    const int height = font.height == 0 ? -11 : font.height;
    const int scaled = std::max(1, static_cast<int>(std::lround(std::abs(height) * scale)));
    return CreateFontW(height < 0 ? -scaled : scaled, 0, 0, 0, font.bold ? FW_BOLD : FW_NORMAL, font.italic,
                       font.underline, font.strikeOut, static_cast<DWORD>(font.charset), OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, font.name.c_str());
}

TEXTMETRICW MetricsOf(const Font& font)
{
    const HDC dc = GetDC(nullptr);
    const HFONT handle = CreateHandle(font, 1);
    const HGDIOBJ previous = SelectObject(dc, handle);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    DeleteObject(handle);
    ReleaseDC(nullptr, dc);
    return metrics;
}

HFONT Painter::Handle(const Font& font)
{
    const int style = (font.bold ? 1 : 0) | font.italic << 1 | font.underline << 2 | font.strikeOut << 3;
    HFONT& handle = fonts_[{font.name, font.height, style, font.charset}];
    if (!handle) {
        handle = CreateHandle(font, scale_);
    }
    return handle;
}

SIZE Painter::Measure(const Component& component, const std::wstring& text)
{
    const HDC dc = GetDC(nullptr);
    const HGDIOBJ previous = SelectObject(dc, Handle(FontOf(component)));
    RECT rect{};
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rect, DT_CALCRECT | DT_SINGLELINE);
    SelectObject(dc, previous);
    ReleaseDC(nullptr, dc);
    const double scale = scale_ > 0 ? scale_ : 1;
    return {static_cast<LONG>(std::ceil(rect.right / scale)), static_cast<LONG>(std::lround(rect.bottom / scale))};
}

void Painter::Themed(HDC dc, const wchar_t* theme, int part, int state, const RECT& rect)
{
    if (const HTHEME handle = ThemeFor(theme)) {
        DrawThemeBackground(handle, dc, part, state, &rect, nullptr);
    } else {
        Fill(dc, rect, GetSysColor(COLOR_BTNFACE));
        Edge(dc, rect, 1, true);
    }
}

void Painter::Text(HDC dc, const Component& component, const std::wstring& text, RECT rect, UINT format,
                   const wchar_t* color)
{
    if (text.empty()) {
        return;
    }
    const Font font = FontOf(component);
    const HGDIOBJ previous = SelectObject(dc, Handle(font));
    const bool enabled = component.Boolean(L"Enabled", true);
    SetTextColor(dc, vcl::ParseColor(!enabled ? L"clGrayText" : color ? color : font.color)
                         .value_or(GetSysColor(COLOR_WINDOWTEXT)));
    SetBkMode(dc, TRANSPARENT);
    if ((format & (DT_VCENTER | DT_BOTTOM)) && !(format & DT_SINGLELINE)) { // DrawText does that for one line only
        RECT needed = rect;
        DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &needed, format | DT_CALCRECT);
        const int rest = Height(rect) - Height(needed);
        rect.top += format & DT_BOTTOM ? rest : std::max(0, rest / 2);
        format &= ~static_cast<UINT>(DT_VCENTER | DT_BOTTOM);
    }
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rect, format);
    SelectObject(dc, previous);
}

// --- Pictures ---

/// The value is what the Picture of an image or the Glyph of a button stores: the class of the picture with
/// its length in front, or only a bitmap.
Gdiplus::Bitmap* Painter::Picture(const dfm::Value& value)
{
    const auto [it, added] = pictures_.try_emplace(&value);
    if (!added) {
        return it->second.get();
    }
    std::string_view data = value.binary;
    const auto at = [&data](std::string_view what) { return data.substr(0, 256).find(what); };
    size_t begin = std::string_view::npos;
    using namespace std::string_view_literals;
    for (const std::string_view magic : {"\x89PNG"sv, "\xFF\xD8\xFF"sv, "GIF8"sv, "BM"sv, "\0\0\1\0"sv}) {
        begin = at(magic);
        // The class TBitmap has no "BM", but a picture may have one by chance; its size follows.
        if (magic == "BM"sv && begin != std::string_view::npos && begin + 14 > data.size()) {
            begin = std::string_view::npos;
        }
        if (begin != std::string_view::npos) {
            break;
        }
    }
    if (begin == std::string_view::npos) {
        return nullptr;
    }
    data.remove_prefix(begin);
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(data.data()), static_cast<UINT>(data.size())));
    if (!stream) {
        return nullptr;
    }
    Gdiplus::Bitmap loaded(stream.Get());
    if (loaded.GetLastStatus() != Gdiplus::Ok || loaded.GetWidth() == 0) {
        return nullptr;
    }
    // A copy, so that the stream can go.
    auto bitmap = std::make_unique<Gdiplus::Bitmap>(static_cast<INT>(loaded.GetWidth()),
                                                    static_cast<INT>(loaded.GetHeight()), PixelFormat32bppARGB);
    Gdiplus::Graphics graphics(bitmap.get());
    graphics.DrawImage(&loaded, 0, 0, static_cast<INT>(loaded.GetWidth()), static_cast<INT>(loaded.GetHeight()));
    it->second = std::move(bitmap);
    return it->second.get();
}

HIMAGELIST Painter::Images(const Component& component)
{
    const auto [it, added] = images_.try_emplace(&component);
    const dfm::Property* bitmap = component.Find(L"Bitmap");
    if (added && bitmap && !bitmap->value.binary.empty()) {
        const std::string& data = bitmap->value.binary;
        const size_t begin = std::string_view(data).substr(0, 16).find("IL"); // after a length, if there is one
        if (begin != std::string::npos) {
            ComPtr<IStream> stream;
            stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(data.data() + begin),
                                            static_cast<UINT>(data.size() - begin)));
            it->second = stream ? ImageList_Read(stream.Get()) : nullptr;
        }
    }
    return it->second;
}

void Painter::DrawImage(HDC dc, const Component* images, long long index, const RECT& rect)
{
    const HIMAGELIST list = images ? Images(*images) : nullptr;
    int width  = 0;
    int height = 0;
    if (!list || index < 0 || index >= ImageList_GetImageCount(list) || !ImageList_GetIconSize(list, &width, &height)) {
        return;
    }
    const int w = Scaled(width);
    const int h = Scaled(height);
    const HICON icon = ImageList_GetIcon(list, static_cast<int>(index), ILD_NORMAL);
    DrawIconEx(dc, rect.left + (Width(rect) - w) / 2, rect.top + (Height(rect) - h) / 2, icon, w, h, 0, nullptr, DI_NORMAL);
    DestroyIcon(icon);
}

bool Painter::PaintPicture(HDC dc, const Component& component, const wchar_t* name, const RECT& rect)
{
    const dfm::Property* property = component.Find(name);
    Gdiplus::Bitmap* bitmap = property ? Picture(property->value) : nullptr;
    if (!bitmap) {
        return false;
    }
    double width  = bitmap->GetWidth() * scale_;
    double height = bitmap->GetHeight() * scale_;
    const bool proportional = component.Boolean(L"Proportional", false);
    const bool stretch      = component.Boolean(L"Stretch", false);
    if (proportional && (stretch || width > Width(rect) || height > Height(rect))) {
        const double factor = std::min(Width(rect) / width, Height(rect) / height);
        width *= factor;
        height *= factor;
    } else if (stretch) {
        width  = Width(rect);
        height = Height(rect);
    }
    const bool center = component.Boolean(L"Center", false);
    const double x = rect.left + (center ? (Width(rect) - width) / 2 : 0);
    const double y = rect.top + (center ? (Height(rect) - height) / 2 : 0);
    Gdiplus::Graphics graphics(dc);
    graphics.SetClip(Gdiplus::Rect(rect.left, rect.top, Width(rect), Height(rect)), Gdiplus::CombineModeIntersect);
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    graphics.DrawImage(bitmap, Gdiplus::RectF(static_cast<float>(x), static_cast<float>(y), static_cast<float>(width),
                                              static_cast<float>(height)));
    return true;
}

// --- Controls ---

void Painter::EditFrame(HDC dc, const Component& component, RECT& rect)
{
    const std::wstring border = component.Name(L"BorderStyle", L"bsSingle");
    const COLORREF back = ColorOf(component);
    if (Same(border, L"bsNone")) {
        Fill(dc, rect, back);
        return;
    }
    if (!component.Boolean(L"Ctl3D", true)) {
        Fill(dc, rect, back);
        Frame(dc, rect, GetSysColor(COLOR_WINDOWFRAME));
    } else {
        Themed(dc, L"EDIT", EP_EDITBORDER_NOSCROLL,
               component.Boolean(L"Enabled", true) ? EPSN_NORMAL : EPSN_DISABLED, rect);
        RECT inner = rect;
        InflateRect(&inner, -1, -1);
        Fill(dc, inner, back);
    }
    InflateRect(&rect, -1, -1);
}

/// The pictures at the sides of a TButtonedEdit; the rest is for the text.
void Painter::EditButtons(HDC dc, const Component& component, RECT& rect)
{
    const Component* images = Reference(component, L"Images");
    const HIMAGELIST list   = images ? Images(*images) : nullptr;
    int width  = 0;
    int height = 0;
    if (!list || !ImageList_GetIconSize(list, &width, &height)) {
        return;
    }
    if (component.Boolean(L"LeftButton.Visible", false)) {
        const RECT place{rect.left, rect.top, rect.left + Scaled(width + 2), rect.bottom};
        DrawImage(dc, images, component.Integer(L"LeftButton.ImageIndex", -1), place);
        rect.left = place.right;
    }
    if (component.Boolean(L"RightButton.Visible", false)) {
        const RECT place{rect.right - Scaled(width + 2), rect.top, rect.right, rect.bottom};
        DrawImage(dc, images, component.Integer(L"RightButton.ImageIndex", -1), place);
        rect.right = place.left;
    }
}

void Painter::ScrollBars(HDC dc, RECT& rect, bool horizontal, bool vertical)
{
    const int size = Scaled(kScrollSize);
    if (vertical && Width(rect) > size) {
        RECT bar{rect.right - size, rect.top, rect.right, rect.bottom - (horizontal ? size : 0)};
        Themed(dc, L"SCROLLBAR", SBP_UPPERTRACKVERT, SCRBS_DISABLED, bar);
        const RECT up{bar.left, bar.top, bar.right, std::min(bar.top + size, bar.bottom)};
        const RECT down{bar.left, std::max(bar.bottom - size, bar.top), bar.right, bar.bottom};
        Themed(dc, L"SCROLLBAR", SBP_ARROWBTN, ABS_UPDISABLED, up);
        Themed(dc, L"SCROLLBAR", SBP_ARROWBTN, ABS_DOWNDISABLED, down);
    }
    if (horizontal && Height(rect) > size) {
        RECT bar{rect.left, rect.bottom - size, rect.right - (vertical ? size : 0), rect.bottom};
        Themed(dc, L"SCROLLBAR", SBP_UPPERTRACKHORZ, SCRBS_DISABLED, bar);
        const RECT left{bar.left, bar.top, std::min(bar.left + size, bar.right), bar.bottom};
        const RECT right{std::max(bar.right - size, bar.left), bar.top, bar.right, bar.bottom};
        Themed(dc, L"SCROLLBAR", SBP_ARROWBTN, ABS_LEFTDISABLED, left);
        Themed(dc, L"SCROLLBAR", SBP_ARROWBTN, ABS_RIGHTDISABLED, right);
    }
    if (horizontal && vertical) {
        Fill(dc, {rect.right - size, rect.bottom - size, rect.right, rect.bottom}, GetSysColor(COLOR_BTNFACE));
    }
    rect.right -= vertical ? size : 0;
    rect.bottom -= horizontal ? size : 0;
}

void Painter::Lines(HDC dc, const Component& component, const std::vector<std::wstring>& lines, RECT rect, bool checks)
{
    const int state  = SaveDC(dc);
    const int height = Scaled(std::max(1, static_cast<int>(component.Integer(L"ItemHeight", 0)))) > Scaled(8)
                           ? Scaled(static_cast<int>(component.Integer(L"ItemHeight", 13)))
                           : Scaled(static_cast<int>(Measure(component, L"X").cy));
    IntersectClipRect(dc, rect.left, rect.top, rect.right, rect.bottom);
    for (const std::wstring& line : lines) {
        if (rect.top >= rect.bottom) {
            break;
        }
        RECT row{rect.left, rect.top, rect.right, rect.top + height};
        if (checks) {
            Themed(dc, L"BUTTON", BP_CHECKBOX, CBS_UNCHECKEDNORMAL, {row.left, row.top, row.left + height, row.bottom});
            row.left += height;
        }
        row.left += Scaled(2);
        Text(dc, component, line, row, DT_SINGLELINE | DT_NOPREFIX | DT_VCENTER | DT_EXPANDTABS);
        rect.top += height;
    }
    RestoreDC(dc, state);
}

void Painter::PaintGrid(HDC dc, const Component& component, RECT rect)
{
    EditFrame(dc, component, rect);
    struct Column {
        int width;
        std::wstring title;
        UINT format;
    };
    std::vector<Column> columns;
    int rowHeight = static_cast<int>(component.Integer(L"DefaultRowHeight", 24));
    int rows      = static_cast<int>(component.Integer(L"RowCount", 5));
    int fixedRows = static_cast<int>(component.Integer(L"FixedRows", 1));
    int fixedColumns = static_cast<int>(component.Integer(L"FixedCols", 1));
    bool lines = component.Has(L"Options", L"goVertLine", true);
    const bool data = component.Is(L"TCustomDBGrid");
    if (data) {
        rowHeight = static_cast<int>(Measure(component, L"X").cy) + 4;
        rows      = 2;
        fixedRows = component.Has(L"Options", L"dgTitles", true) ? 1 : 0;
        rows -= 1 - fixedRows;
        fixedColumns = component.Has(L"Options", L"dgIndicator", true) ? 1 : 0;
        lines        = component.Has(L"Options", L"dgColLines", true);
        if (fixedColumns) {
            columns.push_back({11, {}, DT_LEFT});
        }
        const dfm::Property* stored = component.Find(L"Columns");
        for (const dfm::Item& item : stored ? stored->value.items : std::vector<dfm::Item>()) {
            const auto get = [&item](const wchar_t* name) { return item.Find(name); };
            if (const dfm::Property* visible = get(L"Visible"); visible && Same(visible->value.text, L"False")) {
                continue;
            }
            const dfm::Property* title = get(L"Title.Caption");
            const dfm::Property* width = get(L"Width");
            const dfm::Property* align = get(L"Title.Alignment");
            title = title ? title : get(L"FieldName");
            columns.push_back({width ? static_cast<int>(width->value.number) : 64, title ? title->value.text : L"",
                               align ? HorizontalFormat(align->value.text) : DT_LEFT});
        }
        if (columns.size() == static_cast<size_t>(fixedColumns)) {
            columns.push_back({64, {}, DT_LEFT});
        }
    } else if (component.Is(L"TValueListEditor")) {
        const std::vector<std::wstring> titles = component.Strings(L"TitleCaptions");
        const int half = static_cast<int>(Width(rect) / scale_ / 2);
        columns = {{half, titles.empty() ? L"Key" : titles[0], DT_LEFT}, {half, titles.size() > 1 ? titles[1] : L"Value", DT_LEFT}};
        rowHeight    = static_cast<int>(component.Integer(L"DefaultRowHeight", 18));
        fixedColumns = 0;
        rows         = 2;
    } else {
        const auto count = static_cast<size_t>(std::clamp(component.Integer(L"ColCount", 5), 0LL, 200LL));
        const int width  = static_cast<int>(component.Integer(L"DefaultColWidth", 64));
        columns.assign(count, {width, {}, DT_LEFT});
        if (const dfm::Property* widths = component.Find(L"ColWidths")) {
            for (size_t i = 0; i < std::min(widths->value.values.size(), count); ++i) {
                columns[i].width = static_cast<int>(widths->value.values[i].number);
            }
        }
    }
    const std::wstring bars = component.Name(L"ScrollBars", L"ssBoth");
    int total = 0;
    for (const Column& column : columns) {
        total += column.width + 1;
    }
    ScrollBars(dc, rect, (Same(bars, L"ssBoth") || Same(bars, L"ssHorizontal")) && Scaled(total) > Width(rect),
               !data && (Same(bars, L"ssBoth") || Same(bars, L"ssVertical")) && Scaled(rows * (rowHeight + 1)) > Height(rect));

    const int state = SaveDC(dc);
    IntersectClipRect(dc, rect.left, rect.top, rect.right, rect.bottom);
    const COLORREF line  = RGB(0xD0, 0xD0, 0xD0);
    const COLORREF fixed = vcl::ParseColor(component.Name(L"FixedColor", L"clBtnFace")).value_or(GetSysColor(COLOR_BTNFACE));
    int y = 0;
    for (int row = 0; row < std::min(rows, 500) && rect.top + Scaled(y) < rect.bottom; ++row) {
        int x = 0;
        for (size_t i = 0; i < columns.size() && rect.left + Scaled(x) < rect.right; ++i) {
            const Column& column = columns[i];
            RECT cell{rect.left + Scaled(x), rect.top + Scaled(y), rect.left + Scaled(x + column.width),
                      rect.top + Scaled(y + rowHeight)};
            if (row < fixedRows || i < static_cast<size_t>(fixedColumns)) {
                if (data || component.Is(L"TValueListEditor")) {
                    Fill(dc, cell, RGB(0xFB, 0xFB, 0xFB));
                } else {
                    Fill(dc, cell, fixed);
                }
            }
            if (row < fixedRows && !column.title.empty()) {
                RECT text = cell;
                text.left += Scaled(2);
                Text(dc, component, column.title, text, column.format | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
            }
            if (lines) {
                Fill(dc, {cell.right, cell.top, cell.right + 1, cell.bottom}, line);
            }
            x += column.width + (lines ? 1 : 0);
        }
        const int bottom = rect.top + Scaled(y + rowHeight);
        Fill(dc, {rect.left, bottom, std::min<LONG>(rect.right, rect.left + Scaled(x)), bottom + 1}, line);
        y += rowHeight + 1;
    }
    RestoreDC(dc, state);
}

void Painter::PaintButton(HDC dc, const Component& component, const RECT& rect, bool flat)
{
    const bool enabled = component.Boolean(L"Enabled", true);
    if (!flat) {
        const int state = !enabled                               ? PBS_DISABLED
                          : component.Boolean(L"Default", false) ? PBS_DEFAULTED
                          : component.Boolean(L"Down", false)    ? PBS_PRESSED
                                                                 : PBS_NORMAL;
        Themed(dc, L"BUTTON", BP_PUSHBUTTON, state, rect);
    }
    const std::wstring caption = CaptionOf(component);
    RECT text = rect;
    // The picture of a bitmap button; several states lie next to each other in it.
    const dfm::Property* glyph = component.Find(L"Glyph.Data");
    Gdiplus::Bitmap* bitmap    = glyph ? Picture(glyph->value) : nullptr;
    const Component* images    = Reference(component, L"Images");
    long long index            = component.Integer(L"ImageIndex", -1);
    if (const Component* action = Reference(component, L"Action"); action && index < 0) {
        index  = action->Integer(L"ImageIndex", -1);
        images = images ? images : action->parent ? Reference(*action->parent, L"Images") : nullptr;
    }
    int width  = 0;
    int height = 0;
    int states = 1;
    if (bitmap) {
        states = std::clamp(static_cast<int>(component.Integer(L"NumGlyphs", bitmap->GetWidth() == 2 * bitmap->GetHeight() ? 2 : 1)), 1, 4);
        width  = static_cast<int>(bitmap->GetWidth()) / states;
        height = static_cast<int>(bitmap->GetHeight());
    } else if (images && index >= 0 && Images(*images)) {
        ImageList_GetIconSize(Images(*images), &width, &height);
    }
    if (width > 0) {
        const int w = Scaled(width);
        const int h = Scaled(height);
        const int gap = caption.empty() ? 0 : Scaled(4);
        const std::wstring layout = component.Name(L"Layout", L"blGlyphLeft");
        const SIZE size = caption.empty() ? SIZE{} : Measure(component, caption);
        RECT place{};
        if (Same(layout, L"blGlyphTop") || Same(layout, L"blGlyphBottom")) {
            const int all = h + gap + Scaled(size.cy);
            const int top = rect.top + (Height(rect) - all) / 2;
            const bool first = Same(layout, L"blGlyphTop");
            place.left = rect.left + (Width(rect) - w) / 2;
            place.top  = first ? top : top + all - h;
            text.top    = first ? top + h + gap : top;
            text.bottom = text.top + Scaled(size.cy);
        } else {
            const int all  = w + gap + Scaled(size.cx);
            const int margin = static_cast<int>(component.Integer(L"Margin", -1));
            const int left = margin >= 0 ? rect.left + Scaled(margin) : rect.left + (Width(rect) - all) / 2;
            const bool first = !Same(layout, L"blGlyphRight");
            place.left = first ? left : left + all - w;
            place.top  = rect.top + (Height(rect) - h) / 2;
            text.left  = first ? left + w + gap : left;
            text.right = text.left + Scaled(size.cx) + 1;
        }
        place.right  = place.left + w;
        place.bottom = place.top + h;
        if (bitmap) {
            Gdiplus::ImageAttributes attributes; // the lower left corner is transparent
            Gdiplus::Color corner;
            bitmap->GetPixel(0, height - 1, &corner);
            attributes.SetColorKey(corner, corner);
            Gdiplus::Graphics graphics(dc);
            graphics.SetInterpolationMode(scale_ == 1 ? Gdiplus::InterpolationModeNearestNeighbor
                                                      : Gdiplus::InterpolationModeHighQualityBicubic);
            graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
            graphics.DrawImage(bitmap, Gdiplus::Rect(place.left, place.top, w, h), 0, 0, width, height,
                               Gdiplus::UnitPixel, &attributes);
        } else {
            DrawImage(dc, images, index, place);
        }
    }
    Text(dc, component, caption, text,
         DT_CENTER | DT_VCENTER | (component.Boolean(L"WordWrap", false) ? DT_WORDBREAK : DT_SINGLELINE));
}

void Painter::PaintCheck(HDC dc, const Component& component, const RECT& rect, bool radio)
{
    const std::wstring state = component.Name(L"State");
    const bool checked = component.Boolean(L"Checked", false) || Same(state, L"cbChecked");
    const bool enabled = component.Boolean(L"Enabled", true);
    const int size = Scaled(13);
    const bool right = Same(component.Name(L"Alignment"), L"taLeftJustify");
    RECT box{rect.left, rect.top + (Height(rect) - size) / 2, rect.left + size, 0};
    if (right) {
        box.left  = rect.right - size;
        box.right = rect.right;
    }
    box.bottom = box.top + size;
    if (component.Find(L"Color") || !component.Boolean(L"ParentColor", true)) {
        Fill(dc, rect, ColorOf(component));
    }
    if (radio) {
        Themed(dc, L"BUTTON", BP_RADIOBUTTON, checked ? (enabled ? RBS_CHECKEDNORMAL : RBS_CHECKEDDISABLED)
                                                      : (enabled ? RBS_UNCHECKEDNORMAL : RBS_UNCHECKEDDISABLED), box);
    } else {
        const bool gray = Same(state, L"cbGrayed") || component.Is(L"TDBCheckBox");
        Themed(dc, L"BUTTON", BP_CHECKBOX, gray      ? (enabled ? CBS_MIXEDNORMAL : CBS_MIXEDDISABLED)
                                           : checked ? (enabled ? CBS_CHECKEDNORMAL : CBS_CHECKEDDISABLED)
                                                     : (enabled ? CBS_UNCHECKEDNORMAL : CBS_UNCHECKEDDISABLED), box);
    }
    RECT text = rect;
    (right ? text.right : text.left) += right ? -(size + Scaled(4)) : size + Scaled(4);
    Text(dc, component, CaptionOf(component), text,
         DT_VCENTER | (component.Boolean(L"WordWrap", false) ? DT_WORDBREAK : DT_SINGLELINE));
}

void Painter::PaintLabel(HDC dc, const Component& component, const RECT& rect)
{
    if (!component.Boolean(L"Transparent", component.Is(L"TCustomStaticText")) || component.Find(L"Color")) {
        if (component.Find(L"Color") && !component.Boolean(L"ParentColor", false) && !component.Boolean(L"Transparent", false)) {
            Fill(dc, rect, ColorOf(component));
        }
    }
    const std::wstring border = component.Name(L"BorderStyle");
    if (Same(border, L"sbsSingle") || Same(border, L"sbsSunken")) {
        Frame(dc, rect, GetSysColor(COLOR_BTNSHADOW));
    }
    const std::wstring layout = component.Name(L"Layout", L"tlTop");
    UINT format = HorizontalFormat(component.Name(L"Alignment")) | DT_EXPANDTABS;
    format |= component.Boolean(L"WordWrap", false) ? DT_WORDBREAK : 0;
    format |= component.Boolean(L"ShowAccelChar", true) ? 0 : DT_NOPREFIX;
    format |= Same(layout, L"tlCenter") ? DT_VCENTER : Same(layout, L"tlBottom") ? DT_BOTTOM : 0;
    format |= component.Boolean(L"AutoSize", true) ? DT_NOCLIP : 0; // rounding must not cut off a letter
    std::wstring text = CaptionOf(component);
    if (text.empty() && IsDataControl(component)) {
        text = component.name;
    }
    Text(dc, component, text, rect, format, component.Is(L"TLinkLabel") ? L"clHotLight" : nullptr);
}

void Painter::PaintPanel(HDC dc, const Component& component, RECT rect)
{
    Fill(dc, rect, ColorOf(component));
    if (Same(component.Name(L"BorderStyle"), L"bsSingle")) {
        if (component.Boolean(L"Ctl3D", true)) {
            Edge(dc, rect, 1, false);
            InflateRect(&rect, -Scaled(2), -Scaled(2));
        } else {
            Frame(dc, rect, GetSysColor(COLOR_WINDOWFRAME));
            InflateRect(&rect, -1, -1);
        }
    }
    const int width = std::max(1, Scaled(static_cast<int>(component.Integer(L"BevelWidth", 1))));
    if (const std::wstring outer = component.Name(L"BevelOuter", L"bvRaised"); !Same(outer, L"bvNone") && !Same(outer, L"bvSpace")) {
        Edge(dc, rect, width, Same(outer, L"bvRaised"));
        InflateRect(&rect, -width, -width);
    }
    const int border = Scaled(static_cast<int>(component.Integer(L"BorderWidth", 0)));
    InflateRect(&rect, -border, -border);
    if (const std::wstring inner = component.Name(L"BevelInner", L"bvNone"); !Same(inner, L"bvNone") && !Same(inner, L"bvSpace")) {
        Edge(dc, rect, width, Same(inner, L"bvRaised"));
        InflateRect(&rect, -width, -width);
    }
    if (component.Boolean(L"ShowCaption", true)) {
        const std::wstring vertical = component.Name(L"VerticalAlignment", L"taVerticalCenter");
        Text(dc, component, CaptionOf(component), rect,
             HorizontalFormat(component.Name(L"Alignment", L"taCenter")) | DT_SINGLELINE |
                 (Same(vertical, L"taAlignTop") ? DT_TOP : Same(vertical, L"taAlignBottom") ? DT_BOTTOM : DT_VCENTER));
    }
}

void Painter::PaintGroup(HDC dc, const Component& component, const RECT& rect)
{
    const std::wstring caption = CaptionOf(component);
    const int line = Scaled(static_cast<int>(Measure(component, L"X").cy));
    RECT frame = rect;
    frame.top += line / 2 - 1;
    if (component.Find(L"Color") && !component.Boolean(L"ParentColor", false)) {
        Fill(dc, rect, ColorOf(component));
    }
    const int state = SaveDC(dc);
    if (!caption.empty()) {
        const int left = rect.left + Scaled(8);
        ExcludeClipRect(dc, left, rect.top, left + Scaled(static_cast<int>(Measure(component, caption).cx)) + 2, rect.top + line);
    }
    Themed(dc, L"BUTTON", BP_GROUPBOX, component.Boolean(L"Enabled", true) ? GBS_NORMAL : GBS_DISABLED, frame);
    RestoreDC(dc, state);
    Text(dc, component, caption, {rect.left + Scaled(9), rect.top, rect.right, rect.top + line}, DT_SINGLELINE);

    if (component.Is(L"TCustomRadioGroup")) {
        const std::vector<std::wstring> items = component.Strings(L"Items");
        const int columns = std::max(1, static_cast<int>(component.Integer(L"Columns", 1)));
        const int rows    = std::max(1, (static_cast<int>(items.size()) + columns - 1) / columns);
        const int top     = rect.top + line;
        const int height  = (rect.bottom - top - Scaled(4)) / rows;
        const int width   = (Width(rect) - Scaled(10)) / columns;
        const int size    = Scaled(13);
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            const RECT cell{rect.left + Scaled(8) + i / rows * width, top + i % rows * height,
                            rect.left + Scaled(8) + (i / rows + 1) * width, top + (i % rows + 1) * height};
            const int y = cell.top + (height - size) / 2;
            Themed(dc, L"BUTTON", BP_RADIOBUTTON,
                   component.Integer(L"ItemIndex", -1) == i ? RBS_CHECKEDNORMAL : RBS_UNCHECKEDNORMAL,
                   {cell.left, y, cell.left + size, y + size});
            Text(dc, component, items[static_cast<size_t>(i)], {cell.left + size + Scaled(4), cell.top, cell.right, cell.bottom},
                 DT_SINGLELINE | DT_VCENTER);
        }
    }
}

void Painter::PaintTabs(HDC dc, const Component& component, const RECT& rect, const Layout& layout)
{
    const auto tabs = layout.Tabs(component);
    RECT pane = rect;
    if (!tabs.empty()) {
        const RECT first = Scaled(tabs.front().second);
        if (Same(component.Name(L"TabPosition"), L"tpBottom")) {
            pane.bottom = first.top;
        } else {
            pane.top = first.bottom;
        }
    }
    Themed(dc, L"TAB", TABP_PANE, 0, pane);
    const Component* active = layout.ActivePage(component);
    for (const bool front : {false, true}) {
        for (const auto& [page, bounds] : tabs) {
            if ((page == active) != front) {
                continue;
            }
            RECT tab = Scaled(bounds);
            if (front) {
                InflateRect(&tab, Scaled(2), 0);
                tab.top -= Scaled(2);
                tab.bottom += 1;
            }
            Themed(dc, L"TAB", TABP_TABITEM, front ? TIS_SELECTED : TIS_NORMAL, tab);
            Text(dc, component, CaptionOf(*page), tab, DT_CENTER | DT_VCENTER | DT_SINGLELINE,
                 page->Boolean(L"TabVisible", true) ? nullptr : L"clGrayText");
        }
    }
    if (tabs.empty()) { // a tab control has only texts
        int x = rect.left + Scaled(2);
        const int height = Scaled(static_cast<int>(Measure(component, L"X").cy) + 8);
        for (const std::wstring& text : component.Strings(L"Tabs")) {
            const int width = Scaled(static_cast<int>(Measure(component, text).cx) + 12);
            const RECT tab{x, rect.top + Scaled(2), x + width, rect.top + Scaled(2) + height};
            Themed(dc, L"TAB", TABP_TABITEM, TIS_NORMAL, tab);
            Text(dc, component, text, tab, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            x += width;
        }
    }
}

void Painter::PaintShape(HDC dc, const Component& component, const RECT& rect)
{
    const auto color = [](const std::wstring& name, COLORREF standard) {
        const COLORREF c = vcl::ParseColor(name).value_or(standard);
        return Gdiplus::Color(GetRValue(c), GetGValue(c), GetBValue(c));
    };
    const float pen = static_cast<float>(std::max(1.0, component.Integer(L"Pen.Width", 1) * scale_));
    Gdiplus::RectF area(static_cast<float>(rect.left) + pen / 2 - 0.5F, static_cast<float>(rect.top) + pen / 2 - 0.5F,
                        static_cast<float>(Width(rect)) - pen, static_cast<float>(Height(rect)) - pen);
    const std::wstring shape = component.Name(L"Shape", L"stRectangle");
    if (Same(shape, L"stSquare") || Same(shape, L"stRoundSquare") || Same(shape, L"stCircle")) {
        const float size = std::min(area.Width, area.Height);
        area = {area.X + (area.Width - size) / 2, area.Y + (area.Height - size) / 2, size, size};
    }
    Gdiplus::GraphicsPath path;
    if (Same(shape, L"stEllipse") || Same(shape, L"stCircle")) {
        path.AddEllipse(area);
    } else if (Same(shape, L"stRoundRect") || Same(shape, L"stRoundSquare")) {
        const float round = std::max(1.0F, std::min(area.Width, area.Height) / 4);
        path.AddArc(area.X, area.Y, round, round, 180, 90);
        path.AddArc(area.GetRight() - round, area.Y, round, round, 270, 90);
        path.AddArc(area.GetRight() - round, area.GetBottom() - round, round, round, 0, 90);
        path.AddArc(area.X, area.GetBottom() - round, round, round, 90, 90);
        path.CloseFigure();
    } else {
        path.AddRectangle(area);
    }
    Gdiplus::Graphics graphics(dc);
    const bool straight = Same(shape, L"stRectangle") || Same(shape, L"stSquare");
    graphics.SetSmoothingMode(straight ? Gdiplus::SmoothingModeNone : Gdiplus::SmoothingModeAntiAlias);
    if (!Same(component.Name(L"Brush.Style"), L"bsClear")) {
        const Gdiplus::SolidBrush brush(color(component.Name(L"Brush.Color", L"clWhite"), RGB(255, 255, 255)));
        graphics.FillPath(&brush, &path);
    }
    if (const std::wstring style = component.Name(L"Pen.Style"); !Same(style, L"psClear")) {
        Gdiplus::Pen line(color(component.Name(L"Pen.Color", L"clBlack"), RGB(0, 0, 0)), pen);
        line.SetDashStyle(Same(style, L"psDash")  ? Gdiplus::DashStyleDash
                          : Same(style, L"psDot") ? Gdiplus::DashStyleDot
                                                  : Gdiplus::DashStyleSolid);
        graphics.DrawPath(&line, &path);
    }
}

void Painter::PaintBevel(HDC dc, const Component& component, const RECT& rect)
{
    const std::wstring shape = component.Name(L"Shape", L"bsBox");
    const bool raised = Same(component.Name(L"Style"), L"bsRaised");
    const COLORREF first  = GetSysColor(raised ? COLOR_BTNHIGHLIGHT : COLOR_BTNSHADOW);
    const COLORREF second = GetSysColor(raised ? COLOR_BTNSHADOW : COLOR_BTNHIGHLIGHT);
    if (Same(shape, L"bsBox")) {
        Edge(dc, rect, 1, raised);
    } else if (Same(shape, L"bsFrame")) {
        Frame(dc, {rect.left + 1, rect.top + 1, rect.right, rect.bottom}, second);
        Frame(dc, {rect.left, rect.top, rect.right - 1, rect.bottom - 1}, first);
    } else if (Same(shape, L"bsTopLine") || Same(shape, L"bsBottomLine")) {
        const int y = Same(shape, L"bsTopLine") ? rect.top : rect.bottom - 2;
        Fill(dc, {rect.left, y, rect.right, y + 1}, first);
        Fill(dc, {rect.left, y + 1, rect.right, y + 2}, second);
    } else if (Same(shape, L"bsLeftLine") || Same(shape, L"bsRightLine")) {
        const int x = Same(shape, L"bsLeftLine") ? rect.left : rect.right - 2;
        Fill(dc, {x, rect.top, x + 1, rect.bottom}, first);
        Fill(dc, {x + 1, rect.top, x + 2, rect.bottom}, second);
    } else {
        DashedFrame(dc, rect);
    }
}

void Painter::PaintToolButton(HDC dc, const Component& component, const RECT& rect)
{
    const std::wstring style = component.Name(L"Style");
    if (Same(style, L"tbsSeparator") || Same(style, L"tbsDivider")) {
        const int x = rect.left + Width(rect) / 2;
        Fill(dc, {x, rect.top + Scaled(3), x + 1, rect.bottom - Scaled(3)}, RGB(0xC8, 0xC8, 0xC8));
        return;
    }
    const Component* bar = component.parent;
    RECT button = rect;
    if (Same(style, L"tbsDropDown")) {
        button.right -= Scaled(15);
        Text(dc, component, L"\u25BE", {button.right, rect.top, rect.right, rect.bottom}, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    const Component* action = Reference(component, L"Action");
    long long index = component.Integer(L"ImageIndex", action ? action->Integer(L"ImageIndex", -1) : -1);
    const Component* images = bar ? Reference(*bar, L"Images") : nullptr;
    if (component.Boolean(L"Down", false)) {
        Themed(dc, L"TOOLBAR", TP_BUTTON, TS_CHECKED, button);
    }
    const bool captions = bar && bar->Boolean(L"ShowCaptions", false);
    if (!captions) {
        DrawImage(dc, images, index, button);
        if (!images || !Images(*images)) { // from another module
            RECT dot = button;
            InflateRect(&dot, -Width(button) / 4, -Height(button) / 4);
            DashedFrame(dc, dot, RGB(0xB0, 0xB0, 0xB0));
        }
        return;
    }
    if (bar->Boolean(L"List", false)) {
        DrawImage(dc, images, index, {button.left, button.top, button.left + Scaled(23), button.bottom});
        button.left += index >= 0 ? Scaled(23) : 0;
        Text(dc, component, CaptionOf(component), button, DT_VCENTER | DT_SINGLELINE | DT_CENTER);
    } else {
        const int line = Scaled(static_cast<int>(Measure(component, L"X").cy)) + Scaled(3);
        DrawImage(dc, images, index, {button.left, button.top, button.right, button.bottom - line});
        Text(dc, component, CaptionOf(component), {button.left, button.bottom - line, button.right, button.bottom},
             DT_CENTER | DT_SINGLELINE);
    }
}

void Painter::PaintStatusBar(HDC dc, const Component& component, const RECT& rect)
{
    Themed(dc, L"STATUS", 0, 0, rect);
    const dfm::Property* panels = component.Find(L"Panels");
    if (component.Boolean(L"SimplePanel", false) || !panels || panels->value.items.empty()) {
        Text(dc, component, component.Text(L"SimpleText"), {rect.left + Scaled(4), rect.top, rect.right, rect.bottom},
             DT_VCENTER | DT_SINGLELINE);
    } else {
        int x = rect.left;
        for (size_t i = 0; i < panels->value.items.size(); ++i) {
            const dfm::Item& item = panels->value.items[i];
            const dfm::Property* width = item.Find(L"Width");
            const dfm::Property* text  = item.Find(L"Text");
            const bool last = i + 1 == panels->value.items.size();
            const int right = last ? rect.right : x + Scaled(width ? static_cast<int>(width->value.number) : 50);
            Themed(dc, L"STATUS", SP_PANE, 0, {x, rect.top, right, rect.bottom});
            if (text) {
                Text(dc, component, text->value.text, {x + Scaled(4), rect.top, right, rect.bottom}, DT_VCENTER | DT_SINGLELINE);
            }
            x = right;
        }
    }
    const int grip = Scaled(13);
    Themed(dc, L"STATUS", SP_GRIPPER, 0, {rect.right - grip, rect.bottom - grip, rect.right, rect.bottom});
}

/// A frame with the name and the class.
void Painter::PaintUnknown(HDC dc, const Component& component, const RECT& rect)
{
    Fill(dc, rect, ColorOf(component));
    DashedFrame(dc, rect);
    RECT text = rect;
    InflateRect(&text, -Scaled(3), -Scaled(1));
    std::wstring name = component.name + L": " + component.className;
    if (const std::wstring caption = CaptionOf(component); !caption.empty()) {
        name = caption;
    }
    const bool empty = component.children.empty();
    Text(dc, component, name, text, (empty ? DT_CENTER | DT_VCENTER : 0) | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS,
         L"clGrayText");
}

void Painter::PaintControl(HDC dc, const Component& component, const RECT& rect, const Layout& layout)
{
    const auto is = [&component](const wchar_t* type) { return component.Is(type); };
    const auto bars = [&component](bool vertical) {
        const std::wstring value = component.Name(L"ScrollBars");
        return Same(value, L"ssBoth") || Same(value, vertical ? L"ssVertical" : L"ssHorizontal");
    };
    const auto field = [&](const std::wstring& text) {
        RECT inner = rect;
        EditFrame(dc, component, inner);
        if (is(L"TCustomButtonedEdit")) {
            EditButtons(dc, component, inner);
        }
        inner.left += Scaled(3);
        inner.right -= Scaled(3);
        Text(dc, component, text, inner,
             HorizontalFormat(component.Name(L"Alignment")) | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    };

    if (!component.like) {
        PaintUnknown(dc, component, rect);
    } else if (is(L"TCustomRibbon")) {
        PaintRibbon(dc, component, rect, layout);
    } else if (is(L"TCustomRibbonPage")) {
        PaintRibbonPage(dc, component, rect);
    } else if (is(L"TCustomRibbonGroup")) {
        PaintRibbonGroup(dc, component, rect);
    } else if (is(L"TRibbonApplicationMenuBar")) {
        PaintApplicationButton(dc, rect);
    } else if (is(L"TCustomRibbonQuickAccessToolbar")) {
        PaintQuickAccess(dc, component, rect);
    } else if (is(L"TCustomActionBar")) {
        Fill(dc, rect, ColorOf(component));
        if (std::ranges::none_of(layout.Actions(), [&component](const ActionBox& action) { return action.bar == &component; })) {
            DashedFrame(dc, rect, RGB(0xC0, 0xC0, 0xC0));
        }
    } else if (is(L"TCustomLabel") || is(L"TCustomStaticText") || is(L"TCustomLinkLabel")) {
        PaintLabel(dc, component, rect);
    } else if (is(L"TCustomRadioGroup") || is(L"TCustomGroupBox")) {
        PaintGroup(dc, component, rect);
    } else if (is(L"TCustomMemo")) {
        RECT inner = rect;
        EditFrame(dc, component, inner);
        ScrollBars(dc, inner, bars(false), bars(true));
        InflateRect(&inner, -Scaled(2), -Scaled(1));
        std::vector<std::wstring> lines = component.Strings(L"Lines");
        if (lines.empty() && IsDataControl(component)) {
            lines.push_back(component.name);
        }
        std::wstring all;
        for (const std::wstring& line : lines) {
            all += line + L"\n";
        }
        Text(dc, component, all, inner, DT_NOPREFIX | DT_EXPANDTABS | (component.Boolean(L"WordWrap", true) ? DT_WORDBREAK : 0));
    } else if (is(L"TRibbonSpinEdit")) {
        PaintRibbonSpin(dc, component, rect);
    } else if (is(L"TSpinEdit") || component.like->name == L"TSpinEdit") {
        field(std::to_wstring(component.Integer(L"Value", 0)));
        const int width = Scaled(16);
        const int middle = (rect.top + rect.bottom) / 2;
        Themed(dc, L"SPIN", SPNP_UP, UPS_NORMAL, {rect.right - width - 1, rect.top + 1, rect.right - 1, middle});
        Themed(dc, L"SPIN", SPNP_DOWN, DNS_NORMAL, {rect.right - width - 1, middle, rect.right - 1, rect.bottom - 1});
    } else if (is(L"TCustomEdit")) {
        std::wstring text = component.Text(L"Text");
        if (text.empty() && IsDataControl(component)) {
            text = component.name;
        }
        if (component.Name(L"PasswordChar").size() > 0 || !component.Text(L"PasswordChar").empty()) {
            text.assign(text.size(), L'\u25CF');
        }
        if (text.empty() && !component.Text(L"TextHint").empty()) {
            field(L"");
            Text(dc, component, component.Text(L"TextHint"), {rect.left + Scaled(4), rect.top, rect.right, rect.bottom},
                 DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX, L"clGrayText");
        } else {
            field(text);
        }
    } else if (is(L"TCustomCombo") || is(L"TDBLookupComboBox") || is(L"TCommonCalendar") || is(L"TDateTimePicker")) {
        const std::vector<std::wstring> items = component.Strings(L"Items");
        const long long index = component.Integer(L"ItemIndex", -1);
        std::wstring text = component.Text(L"Text");
        if (text.empty() && index >= 0 && index < std::ssize(items)) {
            text = items[static_cast<size_t>(index)];
        }
        if (text.empty() && IsDataControl(component)) {
            text = component.name;
        }
        const std::wstring style = component.Name(L"Style");
        const bool list = Same(style, L"csDropDownList") || Same(style, L"csOwnerDrawFixed");
        const bool enabled = component.Boolean(L"Enabled", true);
        const int width = Scaled(17);
        if (list) {
            Themed(dc, L"COMBOBOX", CP_READONLY, enabled ? CBRO_NORMAL : CBRO_DISABLED, rect);
            Text(dc, component, text, {rect.left + Scaled(4), rect.top, rect.right - width, rect.bottom},
                 DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        } else {
            field(text);
        }
        if (!Same(style, L"csSimple")) {
            Themed(dc, L"COMBOBOX", CP_DROPDOWNBUTTONRIGHT, enabled ? CBXSR_NORMAL : CBXSR_DISABLED,
                   {rect.right - width, rect.top, rect.right, rect.bottom});
        }
    } else if (is(L"TSpeedButton") || is(L"TCustomSpeedButton")) {
        const bool flat = component.Boolean(L"Flat", false);
        PaintButton(dc, component, rect, flat);
    } else if (is(L"TCustomCheckBox")) {
        PaintCheck(dc, component, rect, false);
    } else if (is(L"TRadioButton")) {
        PaintCheck(dc, component, rect, true);
    } else if (is(L"TCustomButton") || is(L"TBitBtn")) {
        PaintButton(dc, component, rect, false);
    } else if (is(L"TButtonControl")) {
        PaintCheck(dc, component, rect, Same(component.like->name, L"TDBRadioButton"));
    } else if (is(L"TCustomGrid")) {
        PaintGrid(dc, component, rect);
    } else if (is(L"TCustomListView")) {
        RECT inner = rect;
        EditFrame(dc, component, inner);
        if (Same(component.Name(L"ViewStyle"), L"vsReport") && component.Boolean(L"ShowColumnHeaders", true)) {
            const int state = SaveDC(dc);
            IntersectClipRect(dc, inner.left, inner.top, inner.right, inner.bottom);
            const int height = Scaled(24);
            Themed(dc, L"HEADER", 0, 0, {inner.left, inner.top, inner.right, inner.top + height});
            int x = inner.left;
            const dfm::Property* columns = component.Find(L"Columns");
            for (const dfm::Item& item : columns ? columns->value.items : std::vector<dfm::Item>()) {
                const dfm::Property* width = item.Find(L"Width");
                const dfm::Property* text  = item.Find(L"Caption");
                const RECT cell{x, inner.top, x + Scaled(width ? static_cast<int>(width->value.number) : 50), inner.top + height};
                Themed(dc, L"HEADER", HP_HEADERITEM, HIS_NORMAL, cell);
                if (text) {
                    Text(dc, component, text->value.text, {cell.left + Scaled(6), cell.top, cell.right, cell.bottom},
                         DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
                }
                x = cell.right;
            }
            RestoreDC(dc, state);
        }
    } else if (is(L"TCustomListBox") || is(L"TCustomListControl")) {
        RECT inner = rect;
        EditFrame(dc, component, inner);
        Lines(dc, component, component.Strings(L"Items"), inner, is(L"TCustomCheckListBox") || is(L"TCheckListBox"));
    } else if (is(L"TCustomTreeView")) {
        RECT inner = rect;
        EditFrame(dc, component, inner);
    } else if (is(L"TTabSheet")) {
        if (const HTHEME theme = ThemeFor(L"TAB")) {
            DrawThemeBackground(theme, dc, TABP_BODY, 0, &rect, &rect);
        }
    } else if (is(L"TCustomTabControl")) {
        PaintTabs(dc, component, rect, layout);
    } else if (is(L"TToolButton")) {
        PaintToolButton(dc, component, rect);
    } else if (is(L"TToolBar") || is(L"TCoolBar") || is(L"TCustomControlBar") || is(L"TToolWindow")) {
        Fill(dc, rect, ColorOf(component));
        if (component.children.empty()) {
            DashedFrame(dc, rect, RGB(0xC0, 0xC0, 0xC0));
        }
    } else if (is(L"TCustomStatusBar")) {
        PaintStatusBar(dc, component, rect);
    } else if (is(L"TImage")) {
        if (!PaintPicture(dc, component, L"Picture.Data", rect)) {
            DashedFrame(dc, rect);
        }
    } else if (is(L"TShape")) {
        PaintShape(dc, component, rect);
    } else if (is(L"TBevel")) {
        PaintBevel(dc, component, rect);
    } else if (is(L"TSplitter")) {
        Fill(dc, rect, ColorOf(component));
        if (component.Boolean(L"Beveled", false)) {
            Edge(dc, rect, 1, true);
        } else {
            DashedFrame(dc, rect);
        }
    } else if (is(L"TProgressBar")) {
        const bool vertical = Same(component.Name(L"Orientation"), L"pbVertical");
        Themed(dc, L"PROGRESS", vertical ? PP_BARVERT : PP_BAR, 0, rect);
        const double low  = static_cast<double>(component.Integer(L"Min", 0));
        const double high = static_cast<double>(component.Integer(L"Max", 100));
        const double done = high > low ? std::clamp((static_cast<double>(component.Integer(L"Position", 0)) - low) / (high - low), 0.0, 1.0) : 0;
        RECT bar = rect;
        InflateRect(&bar, -1, -1);
        if (vertical) {
            bar.top = bar.bottom - static_cast<LONG>(Height(bar) * done);
        } else {
            bar.right = bar.left + static_cast<LONG>(Width(bar) * done);
        }
        if (done > 0) {
            Themed(dc, L"PROGRESS", vertical ? PP_FILLVERT : PP_FILL, PBFS_NORMAL, bar);
        }
    } else if (is(L"TTrackBar")) {
        const bool vertical = Same(component.Name(L"Orientation"), L"trVertical");
        const int middle = Scaled(12);
        if (vertical) {
            Themed(dc, L"TRACKBAR", TKP_TRACKVERT, TRVS_NORMAL, {rect.left + middle, rect.top + Scaled(8), rect.left + middle + Scaled(4), rect.bottom - Scaled(8)});
            Themed(dc, L"TRACKBAR", TKP_THUMBRIGHT, TUVRS_NORMAL, {rect.left + Scaled(4), rect.top + Scaled(8), rect.left + Scaled(24), rect.top + Scaled(19)});
        } else {
            Themed(dc, L"TRACKBAR", TKP_TRACK, TRS_NORMAL, {rect.left + Scaled(8), rect.top + middle, rect.right - Scaled(8), rect.top + middle + Scaled(4)});
            Themed(dc, L"TRACKBAR", TKP_THUMBBOTTOM, TUBS_NORMAL, {rect.left + Scaled(8), rect.top + Scaled(4), rect.left + Scaled(19), rect.top + Scaled(24)});
        }
    } else if (is(L"TScrollBar")) {
        RECT bar = rect;
        const bool vertical = Same(component.Name(L"Kind"), L"sbVertical");
        const int size = vertical ? Width(rect) : Height(rect);
        Themed(dc, L"SCROLLBAR", vertical ? SBP_UPPERTRACKVERT : SBP_UPPERTRACKHORZ, SCRBS_NORMAL, bar);
        Themed(dc, L"SCROLLBAR", SBP_ARROWBTN, vertical ? ABS_UPNORMAL : ABS_LEFTNORMAL,
               {rect.left, rect.top, rect.left + size, rect.top + size});
        Themed(dc, L"SCROLLBAR", SBP_ARROWBTN, vertical ? ABS_DOWNNORMAL : ABS_RIGHTNORMAL,
               {rect.right - size, rect.bottom - size, rect.right, rect.bottom});
    } else if (is(L"TCustomUpDown")) {
        const bool horizontal = Same(component.Name(L"Orientation"), L"udHorizontal");
        const LONG middle = horizontal ? (rect.left + rect.right) / 2 : (rect.top + rect.bottom) / 2;
        Themed(dc, L"SPIN", horizontal ? SPNP_DOWNHORZ : SPNP_UP, UPS_NORMAL,
               horizontal ? RECT{rect.left, rect.top, middle, rect.bottom} : RECT{rect.left, rect.top, rect.right, middle});
        Themed(dc, L"SPIN", horizontal ? SPNP_UPHORZ : SPNP_DOWN, UPS_NORMAL,
               horizontal ? RECT{middle, rect.top, rect.right, rect.bottom} : RECT{rect.left, middle, rect.right, rect.bottom});
    } else if (is(L"TCustomDBNavigator") || is(L"TDBNavigator")) {
        constexpr int kButtons = 10;
        const std::wstring signs[kButtons]{L"\u23EE", L"\u25C0", L"\u25B6", L"\u23ED", L"+", L"\u2212", L"\u25B2", L"\u2713", L"\u2715", L"\u21BB"};
        for (int i = 0; i < kButtons; ++i) {
            const RECT button{rect.left + MulDiv(Width(rect), i, kButtons), rect.top, rect.left + MulDiv(Width(rect), i + 1, kButtons), rect.bottom};
            Themed(dc, L"BUTTON", BP_PUSHBUTTON, PBS_NORMAL, button);
            Text(dc, component, signs[i], button, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    } else if (is(L"TScrollBox")) {
        RECT inner = rect;
        Fill(dc, inner, ColorOf(component));
        if (!Same(component.Name(L"BorderStyle"), L"bsNone")) {
            Edge(dc, inner, 1, false);
        }
    } else if (is(L"TPaintBox")) {
        DashedFrame(dc, rect);
    } else if (is(L"TCustomPanel")) {
        PaintPanel(dc, component, rect);
    } else if (is(L"TCustomFrame") || is(L"TCustomForm") || is(L"TDataModule")) {
        Fill(dc, rect, is(L"TDataModule") ? GetSysColor(COLOR_WINDOW) : ColorOf(component));
    } else {
        PaintUnknown(dc, component, rect);
    }
}

/// A box with a sign for the kind of component, and its name below.
void Painter::PaintIcon(HDC dc, const Component& component, const RECT& rect)
{
    Fill(dc, rect, RGB(0xFF, 0xFF, 0xFF));
    Frame(dc, rect, kFrameColor);
    const float s = static_cast<float>(Width(rect)) / 28;
    Gdiplus::Graphics graphics(dc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.TranslateTransform(static_cast<float>(rect.left), static_cast<float>(rect.top));
    graphics.ScaleTransform(s, s);
    DrawComponentIcon(graphics, component.like, false);
}

/// As in C++Builder only on the form itself, not on a panel or behind a control with a window of its own.
void Painter::PaintDots(HDC dc, const Component& component, const RECT& rect, const Layout& layout)
{
    constexpr int kNearest = 4; // closer dots would only be a gray area
    if (grid_ <= 0 || grid_ * scale_ < kNearest || IsRectEmpty(&rect)) {
        return;
    }
    const COLORREF back = ColorOf(component);
    const bool dark = GetRValue(back) * 299 + GetGValue(back) * 587 + GetBValue(back) * 114 < 128000;
    const int size  = std::max(1, static_cast<int>(scale_));
    // One row for all: many single pixels take too long while something is dragged.
    const HDC row = CreateCompatibleDC(dc);
    const HBITMAP picture = CreateCompatibleBitmap(dc, Width(rect), size);
    const HGDIOBJ previous = SelectObject(row, picture);
    Fill(row, {0, 0, Width(rect), size}, back);
    for (int i = 0; Scaled(i * grid_) < Width(rect); ++i) {
        const int x = Scaled(i * grid_);
        Fill(row, {x, 0, x + size, size}, dark ? RGB(0xB0, 0xB0, 0xB0) : RGB(0x40, 0x40, 0x40));
    }
    const int state = SaveDC(dc);
    for (const Box& box : layout.Boxes()) {
        if (box.component->parent == &component && !box.icon && box.component->Is(L"TWinControl")) {
            const RECT covered = Scaled(box.bounds);
            ExcludeClipRect(dc, covered.left, covered.top, covered.right, covered.bottom);
        }
    }
    for (int i = 0; Scaled(i * grid_) < Height(rect); ++i) {
        BitBlt(dc, rect.left, rect.top + Scaled(i * grid_), Width(rect), size, row, 0, 0, SRCCOPY);
    }
    RestoreDC(dc, state);
    SelectObject(row, previous);
    DeleteObject(picture);
    DeleteDC(row);
}

void Painter::PaintBox(HDC dc, const Box& box, const Layout& layout)
{
    if (IsRectEmpty(&box.visible)) {
        return;
    }
    const RECT clip = Scaled(box.visible);
    if (!RectVisible(dc, &clip)) {
        return;
    }
    const int state = SaveDC(dc);
    IntersectClipRect(dc, clip.left, clip.top, clip.right, clip.bottom);
    if (box.icon) {
        PaintIcon(dc, *box.component, Scaled(box.bounds));
    } else {
        PaintControl(dc, *box.component, Scaled(box.bounds), layout);
        if (!box.component->parent && (box.component->Is(L"TCustomForm") || box.component->Is(L"TCustomFrame"))) {
            PaintDots(dc, *box.component, Scaled(box.bounds), layout);
        }
        if (IsActionBar(*box.component)) {
            for (const ActionBox& action : layout.Actions()) {
                if (action.bar == box.component) {
                    PaintAction(dc, action);
                }
            }
        }
    }
    RestoreDC(dc, state);
}

void Painter::Paint(HDC dc, const Model&, const Layout& layout)
{
    const std::vector<Box>& boxes = layout.Boxes();
    for (const Box& box : boxes) {
        if (!box.icon) {
            PaintBox(dc, box, layout);
        }
        if (box.component->Is(L"TCustomLabeledEdit") && box.component->Find(L"EditLabel.Caption")) {
            const RECT rect = Scaled(box.bounds);
            const int line  = Scaled(static_cast<int>(Measure(*box.component, L"X").cy));
            if (Same(box.component->Name(L"LabelPosition"), L"lpLeft")) {
                Text(dc, *box.component, box.component->Text(L"EditLabel.Caption"), {rect.left - Scaled(500), rect.top, rect.left - Scaled(3), rect.bottom},
                     DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            } else {
                Text(dc, *box.component, box.component->Text(L"EditLabel.Caption"),
                     {rect.left, rect.top - line - Scaled(3), rect.right + Scaled(200), rect.top}, DT_SINGLELINE);
            }
        }
    }
    // The names first, so that no icon is hidden behind the name of another one.
    Font font;
    font.name   = L"Segoe UI";
    font.height = -11;
    for (const bool names : {true, false}) {
        for (const Box& box : boxes) {
            if (!box.icon) {
                continue;
            }
            if (!names) {
                PaintBox(dc, box, layout);
                continue;
            }
            const HGDIOBJ previous = SelectObject(dc, Handle(font));
            const RECT rect = Scaled(box.bounds);
            SIZE size{};
            const std::wstring& name = box.component->name;
            GetTextExtentPoint32W(dc, name.c_str(), static_cast<int>(name.size()), &size);
            const int left = (rect.left + rect.right - size.cx) / 2 - Scaled(3);
            RECT label{left, rect.bottom + Scaled(1), left + size.cx + 2 * Scaled(3), rect.bottom + Scaled(1) + size.cy + 2};
            Fill(dc, label, RGB(0xFF, 0xFF, 0xFF));
            Frame(dc, label, kFrameColor);
            SetTextColor(dc, RGB(0, 0, 0));
            SetBkMode(dc, TRANSPARENT);
            DrawTextW(dc, name.c_str(), static_cast<int>(name.size()), &label, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, previous);
        }
    }
}

RECT Painter::FrameSize(const Model& model, const Layout& layout) const
{
    const Component& root = *model.root;
    if (!root.Is(L"TCustomForm")) {
        return {1, 1, 1, 1};
    }
    const bool title = !Same(root.Name(L"BorderStyle"), L"bsNone");
    return {1, (title ? Scaled(kTitleHeight) : 1) + (layout.Menu() ? Scaled(kMenuHeight) : 0), 1, 1};
}

/// The picture of an icon file that suits the size best; the caller destroys it. nullptr if there is none.
HICON LoadIconOf(const dfm::Property* property, int size)
{
    if (!property) {
        return nullptr;
    }
    std::string bytes = property->value.binary; // CreateIconFromResourceEx takes no constant data
    const auto at = [&bytes](size_t offset, int count) {
        size_t value = 0;
        for (int i = count - 1; i >= 0; --i) {
            value = value << 8 | static_cast<unsigned char>(bytes[offset + i]);
        }
        return value;
    };
    constexpr size_t kHeader = 6;
    constexpr size_t kEntry  = 16;
    if (bytes.size() < kHeader || at(0, 2) != 0 || at(2, 2) != 1) {
        return nullptr;
    }
    size_t best  = 0; // its entry; 0 stands for none
    int bestSize = 0;
    size_t bestDepth = 0;
    for (size_t i = 0, entry = kHeader; i < at(4, 2) && entry + kEntry <= bytes.size(); ++i, entry += kEntry) {
        const int width      = bytes[entry] ? static_cast<unsigned char>(bytes[entry]) : 256;
        const size_t depth   = at(entry + 6, 2);
        const size_t length  = at(entry + 8, 4);
        const size_t offset  = at(entry + 12, 4);
        if (length == 0 || offset > bytes.size() || length > bytes.size() - offset) {
            continue;
        }
        // The smallest one that is large enough, else the largest; then the one with the most colors.
        const bool better = !best || (width == bestSize ? depth > bestDepth
                                      : bestSize < size ? width > bestSize
                                                        : width >= size && width < bestSize);
        if (better) {
            best      = entry;
            bestSize  = width;
            bestDepth = depth;
        }
    }
    return best ? CreateIconFromResourceEx(reinterpret_cast<BYTE*>(bytes.data() + at(best + 12, 4)),
                                           static_cast<DWORD>(at(best + 8, 4)), TRUE, 0x00030000, size, size, LR_DEFAULTCOLOR)
                : nullptr;
}

void Painter::PaintFrame(HDC dc, const Model& model, const Layout& layout)
{
    const Component& root = *model.root;
    const RECT size   = FrameSize(model, layout);
    const RECT client = Scaled(RECT{0, 0, layout.Client().cx, layout.Client().cy});
    const RECT whole{-size.left, -size.top, client.right + size.right, client.bottom + size.bottom};
    const int state = SaveDC(dc);
    ExcludeClipRect(dc, 0, 0, client.right, client.bottom);
    Fill(dc, whole, RGB(0xFF, 0xFF, 0xFF));
    Frame(dc, whole, kFrameColor);
    if (root.Is(L"TCustomForm")) {
        Font font;
        font.name   = L"Segoe UI";
        font.height = -12;
        const HGDIOBJ previous = SelectObject(dc, Handle(font));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(0, 0, 0));
        int top = whole.top;
        if (!Same(root.Name(L"BorderStyle"), L"bsNone")) {
            const std::wstring style = root.Name(L"BorderStyle", L"bsSizeable");
            const bool tool   = Same(style, L"bsToolWindow") || Same(style, L"bsSizeToolWin");
            const bool dialog = Same(style, L"bsDialog");
            const RECT title{whole.left + 1, top + 1, whole.right - 1, top + Scaled(kTitleHeight)};
            int left = title.left + Scaled(8);
            const int extent = Scaled(16);
            const HICON own  = tool || dialog ? nullptr : LoadIconOf(root.Find(L"Icon.Data"), extent);
            if (own) {
                DrawIconEx(dc, left, title.top + (Height(title) - extent) / 2, own, extent, extent, 0, nullptr, DI_NORMAL);
                DestroyIcon(own);
                left += extent + Scaled(5);
            } else if (!tool && !dialog) { // a neutral icon
                const int icon = Scaled(14);
                const RECT box{left, title.top + (Height(title) - icon) / 2, left + icon, title.top + (Height(title) + icon) / 2};
                Fill(dc, box, RGB(0x2B, 0x6C, 0xB0));
                RECT pane = box;
                pane.top += Scaled(4);
                InflateRect(&pane, -Scaled(1), -Scaled(1));
                Fill(dc, pane, RGB(0xFF, 0xFF, 0xFF));
                left += icon + Scaled(6);
            }
            int right = title.right;
            const int button = Scaled(45);
            const HPEN pen = CreatePen(PS_SOLID, std::max(1, Scaled(1)), RGB(0x30, 0x30, 0x30));
            const HGDIOBJ previousPen   = SelectObject(dc, pen);
            const HGDIOBJ previousBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
            const int half = Scaled(5);
            const int y    = (title.top + title.bottom) / 2;
            if (root.Has(L"BorderIcons", L"biSystemMenu", true)) {
                const int x = right - button / 2;
                MoveToEx(dc, x - half, y - half, nullptr);
                LineTo(dc, x + half + 1, y + half + 1);
                MoveToEx(dc, x + half, y - half, nullptr);
                LineTo(dc, x - half - 1, y + half + 1);
                right -= button;
                if (!tool && !dialog && root.Has(L"BorderIcons", L"biMaximize", true)) {
                    Rectangle(dc, right - button / 2 - half, y - half, right - button / 2 + half + 1, y + half + 1);
                    right -= button;
                }
                if (!tool && !dialog && root.Has(L"BorderIcons", L"biMinimize", true)) {
                    MoveToEx(dc, right - button / 2 - half, y, nullptr);
                    LineTo(dc, right - button / 2 + half + 1, y);
                    right -= button;
                }
            }
            SelectObject(dc, previousBrush);
            SelectObject(dc, previousPen);
            DeleteObject(pen);
            const std::wstring caption = root.Text(L"Caption");
            RECT text{left, title.top, right, title.bottom};
            DrawTextW(dc, caption.c_str(), static_cast<int>(caption.size()), &text,
                      DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
            top = title.bottom;
        }
        if (const Component* menu = layout.Menu()) {
            int x = whole.left + Scaled(6);
            for (const auto& item : menu->children) {
                const std::wstring caption = CaptionOf(*item);
                RECT text{x, top, x, top + Scaled(kMenuHeight)};
                DrawTextW(dc, caption.c_str(), static_cast<int>(caption.size()), &text, DT_SINGLELINE | DT_CALCRECT);
                text.bottom = top + Scaled(kMenuHeight);
                DrawTextW(dc, caption.c_str(), static_cast<int>(caption.size()), &text, DT_SINGLELINE | DT_VCENTER);
                x = text.right + Scaled(12);
            }
        }
        SelectObject(dc, previous);
    }
    RestoreDC(dc, state);
}

} // namespace form
