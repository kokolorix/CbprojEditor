#include "MiniMap.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

#include "Theme.h"

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "msimg32.lib")

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorMiniMap";
constexpr float kFontPerWidth  = 2.0f / 45; // 2 points at a width of 60 pixels and 96 DPI
constexpr sptr_t kTileLines    = 32;
constexpr sptr_t kStyleAhead   = 1000; // lines; each call of the lexer makes the editor paint anew
constexpr BYTE kMarkAlpha      = 200;
constexpr int kStripWidth      = 5; // at 96 DPI
constexpr int kMinStripMark    = 3; // likewise, the least height

D2D1_COLOR_F ToColor(COLORREF color)
{
    return D2D1::ColorF(GetRValue(color) / 255.0f, GetGValue(color) / 255.0f, GetBValue(color) / 255.0f);
}

/// Decodes the character at the index and moves the index behind it; the text has a style after each
/// byte. Bytes that are no UTF-8 count as one character each.
UINT32 NextCharacter(const std::vector<char>& styled, size_t& index, size_t end)
{
    const auto byte = [&styled](size_t i) { return static_cast<unsigned char>(styled[2 * i]); };
    const unsigned char lead = byte(index++);
    const int more = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : lead >= 0xC0 ? 1 : 0;
    UINT32 character = more == 0 ? lead : lead & (0x3Fu >> more);
    for (int i = 0; i < more && index < end && (byte(index) & 0xC0) == 0x80; ++i) {
        character = character << 6 | (byte(index++) & 0x3Fu);
    }
    return character;
}

} // namespace

// --- Canvas ---

MiniMap::Canvas::Canvas(int width, int height)
{
    BITMAPINFO info{};
    info.bmiHeader.biSize     = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth    = width;
    info.bmiHeader.biHeight   = -height;
    info.bmiHeader.biPlanes   = 1;
    info.bmiHeader.biBitCount = 32;
    dc_ = CreateCompatibleDC(nullptr);
    void* pixels = nullptr;
    bitmap_ = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (bitmap_) {
        previous_ = SelectObject(dc_, bitmap_);
        pixels_   = static_cast<uint32_t*>(pixels);
    }
}

MiniMap::Canvas::~Canvas()
{
    if (bitmap_) {
        SelectObject(dc_, previous_);
        DeleteObject(bitmap_);
    }
    DeleteDC(dc_);
}

// --- Window ---

bool MiniMap::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

bool MiniMap::Create(HWND parent, int id, HWND editor)
{
    editor_ = editor;
    sci_    = Sci(editor);

    // Without a font the map stays empty, but the shaded part still works.
    ComPtr<IDWriteFontCollection> fonts;
    ComPtr<IDWriteFontFamily> family;
    ComPtr<IDWriteFont> font;
    UINT32 index = 0;
    BOOL exists  = FALSE;
    if (SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_.GetAddressOf())) &&
        SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), &dwrite_)) &&
        SUCCEEDED(dwrite_->GetSystemFontCollection(&fonts)) &&
        SUCCEEDED(fonts->FindFamilyName(L"Consolas", &index, &exists)) && exists &&
        SUCCEEDED(fonts->GetFontFamily(index, &family)) &&
        SUCCEEDED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                               DWRITE_FONT_STYLE_NORMAL, &font))) {
        font->CreateFontFace(&face_);
    }
    return CreateWindowExW(0, kClassName, L"Minimap", WS_CHILD, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           this) != nullptr;
}

LRESULT CALLBACK MiniMap::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<MiniMap*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<MiniMap*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT MiniMap::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_SIZE:
        height_ = GET_Y_LPARAM(lParam);
        if (const int width = GET_X_LPARAM(lParam); width != width_) {
            width_ = width;
            Reset();
        }
        return 0;
    case WM_NCHITTEST: {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd_, &point);
        return point.x < grip_ ? HTTRANSPARENT : HTCLIENT;
    }
    case WM_LBUTTONDOWN:
        OnButtonDown(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        return 0;
    case WM_MOUSEMOVE:
        if (dragging_) {
            OnDrag(GET_Y_LPARAM(lParam));
        }
        return 0;
    case WM_LBUTTONUP:
        if (dragging_) {
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        dragging_ = false;
        Update();
        return 0;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
        return SendMessageW(editor_, msg, wParam, lParam);
    case WM_CONTEXTMENU: // not the one of the parent
        return 0;
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT:
        OnPaint();
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

void MiniMap::Reset()
{
    tiles_.clear();
    em_ = 0; // for PrepareFont()
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MiniMap::Update()
{
    if (IsWindowVisible(hwnd_) && PrepareFont() && CurrentView() != shown_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
        UpdateWindow(hwnd_);
    }
}

// --- Mouse ---

void MiniMap::OnButtonDown(int x, int y)
{
    if (!PrepareFont()) {
        return;
    }
    View view = CurrentView();
    const bool strip = x >= width_ - StripWidth() && sci_(SCI_MARKERNEXT, 0, kChangeMarkers) >= 0;
    if (strip || y < view.sliderTop || y >= view.sliderTop + view.sliderHeight) {
        const auto row = std::clamp(static_cast<sptr_t>(strip ? y / StripScale(view) : (y + view.offset) / lineHeight_),
                                    sptr_t{0}, view.rows - 1);
        const sptr_t top =
            sci_(SCI_VISIBLEFROMDOCLINE, static_cast<uptr_t>(LineOfRow(row))) - sci_(SCI_LINESONSCREEN) / 2;
        sci_(SCI_SETFIRSTVISIBLELINE, static_cast<uptr_t>(std::max<sptr_t>(0, top)));
        view = CurrentView();
    }
    SetCapture(hwnd_);
    dragTop_    = static_cast<double>(sci_(SCI_GETFIRSTVISIBLELINE));
    dragging_   = true;
    grabOffset_ = y - view.sliderTop;
    UpdateWindow(editor_);
    Update();
}

void MiniMap::OnDrag(int y)
{
    const View view = CurrentView();
    if (view.travel <= 0) {
        return;
    }
    dragTop_ = std::clamp((y - grabOffset_) / view.travel, 0.0, 1.0) * static_cast<double>(view.lastTop);
    sci_(SCI_SETFIRSTVISIBLELINE, static_cast<uptr_t>(std::llround(dragTop_)));
    // Both at once, since painting would otherwise wait until the mouse rests.
    UpdateWindow(editor_);
    Update();
}

// --- Geometry ---

/// Returns false if there is nothing to show.
bool MiniMap::PrepareFont()
{
    if (width_ <= 0 || height_ <= 0) {
        return false;
    }
    if (em_ > 0) {
        return true;
    }
    em_ = std::max(1.0f, static_cast<float>(width_) * kFontPerWidth);
    DWRITE_FONT_METRICS metrics{2048, 1884, 514}; // those of Consolas
    DWRITE_GLYPH_METRICS glyph{};
    glyph.advanceWidth = 1126;
    if (face_) {
        constexpr UINT32 letter = L'x';
        UINT16 index = 0;
        face_->GetMetrics(&metrics);
        face_->GetGlyphIndices(&letter, 1, &index);
        face_->GetDesignGlyphMetrics(&index, 1, &glyph);
    }
    const float scale = em_ / static_cast<float>(metrics.designUnitsPerEm);
    advance_    = static_cast<float>(glyph.advanceWidth) * scale;
    const float height = static_cast<float>(metrics.ascent + metrics.descent) * scale;
    lineHeight_ = std::max(2, static_cast<int>(std::lround(height)));
    baseline_   = static_cast<int>(std::lround(static_cast<float>(metrics.ascent) * scale));
    tabWidth_   = std::max(1, static_cast<int>(sci_(SCI_GETTABWIDTH)));
    for (size_t style = 0; style < colors_.size(); ++style) {
        colors_[style] = static_cast<COLORREF>(sci_(SCI_STYLEGETFORE, style));
    }
    return true;
}

/// While the editor wraps lines, a line still has one row, so its own numbering of what is visible
/// serves only without that.
void MiniMap::FindRows()
{
    listed_.clear();
    if (sci_(SCI_GETALLLINESVISIBLE)) {
        rows_ = Rows::All;
    } else if (sci_(SCI_GETWRAPMODE) == SC_WRAP_NONE) {
        rows_ = Rows::Unfolded;
    } else {
        rows_ = Rows::Listed;
        const sptr_t lines = sci_(SCI_GETLINECOUNT);
        for (sptr_t line = 0; line < lines; ++line) {
            if (sci_(SCI_GETLINEVISIBLE, static_cast<uptr_t>(line))) {
                listed_.push_back(line);
            }
        }
    }
}

sptr_t MiniMap::RowCount() const
{
    const sptr_t lines = sci_(SCI_GETLINECOUNT);
    const sptr_t rows  = rows_ == Rows::All        ? lines
                         : rows_ == Rows::Unfolded ? sci_(SCI_VISIBLEFROMDOCLINE, static_cast<uptr_t>(lines))
                                                   : std::ssize(listed_);
    return std::max<sptr_t>(1, rows);
}

sptr_t MiniMap::LineOfRow(sptr_t row) const
{
    if (rows_ == Rows::Listed) {
        return listed_.empty() ? 0 : listed_[std::min(static_cast<size_t>(row), listed_.size() - 1)];
    }
    return rows_ == Rows::All ? row : sci_(SCI_DOCLINEFROMVISIBLE, static_cast<uptr_t>(row));
}

sptr_t MiniMap::RowOfLine(sptr_t line) const
{
    if (rows_ == Rows::Listed) {
        return std::ranges::lower_bound(listed_, line) - listed_.begin();
    }
    return rows_ == Rows::All ? line : sci_(SCI_VISIBLEFROMDOCLINE, static_cast<uptr_t>(line));
}

/// The shaded part moves in proportion, so that it reaches both ends together with the editor.
MiniMap::View MiniMap::CurrentView()
{
    FindRows();
    View view;
    view.rows = RowCount();
    // Folded and wrapped lines make these differ from the lines of the text.
    const sptr_t lines    = sci_(SCI_GETLINECOUNT);
    const sptr_t all      = std::max<sptr_t>(1, sci_(SCI_VISIBLEFROMDOCLINE, static_cast<uptr_t>(lines)));
    const sptr_t onScreen = std::max<sptr_t>(1, sci_(SCI_LINESONSCREEN));
    view.lastTop          = std::max<sptr_t>(0, all - onScreen);

    const double top     = dragging_ ? dragTop_ : static_cast<double>(sci_(SCI_GETFIRSTVISIBLELINE));
    const auto topLine   = std::min(static_cast<sptr_t>(top), all - 1);
    const sptr_t first   = RowOfLine(sci_(SCI_DOCLINEFROMVISIBLE, static_cast<uptr_t>(topLine)));
    const sptr_t last    =
        RowOfLine(sci_(SCI_DOCLINEFROMVISIBLE, static_cast<uptr_t>(std::min(topLine + onScreen, all) - 1)));
    const double start   = (static_cast<double>(first) + top - static_cast<double>(topLine)) * lineHeight_;
    const double total   = static_cast<double>(view.rows) * lineHeight_;
    const double room    = std::min<double>(total, height_);
    view.sliderHeight    = std::min(static_cast<double>(last - first + 1) * lineHeight_, room);
    view.travel          = room - view.sliderHeight;
    if (total <= height_) {
        view.sliderTop = std::min(start, view.travel);
    } else if (view.lastTop > 0) {
        view.sliderTop = std::min(top / static_cast<double>(view.lastTop), 1.0) * view.travel;
        view.offset    = std::clamp(start - view.sliderTop, 0.0, total - height_);
    }
    return view;
}

// --- Painting ---

void MiniMap::OnPaint()
{
    PAINTSTRUCT paint{};
    HDC dc = BeginPaint(hwnd_, &paint);
    if (PrepareFont()) {
        const View view = CurrentView();
        shown_ = view;
        const Canvas canvas(width_, height_);
        const RECT area{0, 0, width_, height_};
        FillRect(canvas.Dc(), &area, Theme::Brush(Theme::Colors().window));

        const auto offset      = static_cast<sptr_t>(std::llround(view.offset));
        const sptr_t tile      = kTileLines * lineHeight_;
        const sptr_t firstTile = offset / tile;
        const sptr_t lastTile  = std::min((offset + height_ - 1) / tile, (view.rows - 1) / kTileLines);
        for (sptr_t i = firstTile; i <= lastTile; ++i) {
            BitBlt(canvas.Dc(), 0, static_cast<int>(i * tile - offset), width_, static_cast<int>(tile),
                   TileAt(i).Dc(), 0, 0, SRCCOPY);
        }
        // Those near by stay, for scrolling back.
        const sptr_t spare = lastTile - firstTile + 1;
        std::erase_if(tiles_, [&](const auto& entry) {
            return entry.first < firstTile - spare || entry.first > lastTile + spare;
        });
        Shade(canvas, view);
        DrawMarks(canvas.Dc(), view);
        DrawChanges(canvas.Dc(), view);
        BitBlt(dc, 0, 0, width_, height_, canvas.Dc(), 0, 0, SRCCOPY);
    }
    EndPaint(hwnd_, &paint);
}

/// Changes the background to its color; the text on it changes by the same amount and stays readable.
void MiniMap::Shade(const Canvas& canvas, const View& view) const
{
    if (!canvas.Pixels()) {
        return;
    }
    const Palette& colors = Theme::Colors();
    const int red   = GetRValue(colors.viewBack) - GetRValue(colors.window);
    const int green = GetGValue(colors.viewBack) - GetGValue(colors.window);
    const int blue  = GetBValue(colors.viewBack) - GetBValue(colors.window);
    const auto shifted = [](uint32_t channel, int by) {
        return static_cast<uint32_t>(std::clamp(static_cast<int>(channel & 0xFF) + by, 0, 255));
    };
    GdiFlush();
    const int top    = std::clamp(static_cast<int>(std::lround(view.sliderTop)), 0, height_);
    const int bottom = std::clamp(static_cast<int>(std::lround(view.sliderTop + view.sliderHeight)), top, height_);
    uint32_t* const end = canvas.Pixels() + static_cast<ptrdiff_t>(bottom) * width_;
    for (uint32_t* pixel = canvas.Pixels() + static_cast<ptrdiff_t>(top) * width_; pixel < end; ++pixel) {
        *pixel = shifted(*pixel >> 16, red) << 16 | shifted(*pixel >> 8, green) << 8 | shifted(*pixel, blue);
    }
}

void MiniMap::DrawMarks(HDC dc, const View& view) const
{
    const Canvas color(1, 1);
    if (!color.Pixels()) {
        return;
    }
    const COLORREF mark = Theme::Colors().findMatch;
    *color.Pixels() = RGB(GetBValue(mark), GetGValue(mark), GetRValue(mark)); // the pixels are BGR
    const auto offset  = static_cast<sptr_t>(std::llround(view.offset));
    const sptr_t last  = std::min((offset + height_ - 1) / lineHeight_, view.rows - 1);
    const auto x = [this](sptr_t position) {
        return static_cast<float>(sci_(SCI_GETCOLUMN, static_cast<uptr_t>(position))) * advance_;
    };
    for (sptr_t row = offset / lineHeight_; row <= last; ++row) {
        const auto line = static_cast<uptr_t>(LineOfRow(row));
        sptr_t position = sci_(SCI_POSITIONFROMLINE, line);
        // Far to the right there is nothing to see, and the columns would take time.
        const sptr_t end = std::min(sci_(SCI_GETLINEENDPOSITION, line), position + 4 * static_cast<sptr_t>(width_));
        while (position < end) {
            const bool marked = sci_(SCI_INDICATORVALUEAT, static_cast<uptr_t>(kFindIndicator), position) != 0;
            const sptr_t next = sci_(SCI_INDICATOREND, static_cast<uptr_t>(kFindIndicator), position);
            if (next <= position) { // no more of them
                break;
            }
            if (marked) {
                const int left  = static_cast<int>(x(position));
                const int right = std::max(left + 2, static_cast<int>(std::ceil(x(std::min(next, end)))));
                AlphaBlend(dc, left, static_cast<int>(row * lineHeight_ - offset), right - left, lineHeight_,
                           color.Dc(), 0, 0, 1, 1, {AC_SRC_OVER, 0, kMarkAlpha, 0});
            }
            position = next;
        }
    }
}

int MiniMap::StripWidth() const
{
    return MulDiv(kStripWidth, static_cast<int>(GetDpiForWindow(hwnd_)), USER_DEFAULT_SCREEN_DPI);
}

/// The height of a row in the strip. While the map fits into the window, the marks are beside their lines.
double MiniMap::StripScale(const View& view) const
{
    return std::min<double>(lineHeight_, static_cast<double>(height_) / static_cast<double>(view.rows));
}

void MiniMap::DrawChanges(HDC dc, const View& view) const
{
    const Palette& colors = Theme::Colors();
    const double scale    = StripScale(view);
    const int least       = MulDiv(kMinStripMark, static_cast<int>(GetDpiForWindow(hwnd_)), USER_DEFAULT_SCREEN_DPI);
    const int left        = width_ - StripWidth();
    const auto next       = [this](sptr_t line) { return sci_(SCI_MARKERNEXT, static_cast<uptr_t>(line), kChangeMarkers); };
    for (sptr_t line = next(0); line >= 0;) {
        const sptr_t marks = sci_(SCI_MARKERGET, static_cast<uptr_t>(line)) & kChangeMarkers;
        sptr_t end = line + 1;
        while ((sci_(SCI_MARKERGET, static_cast<uptr_t>(end)) & kChangeMarkers) == marks) {
            ++end;
        }
        const int top    = static_cast<int>(static_cast<double>(RowOfLine(line)) * scale);
        const int bottom = static_cast<int>(static_cast<double>(RowOfLine(end)) * scale);
        const RECT area{left, std::min(top, height_ - least), width_, std::max(bottom, std::min(top, height_ - least) + least)};
        FillRect(dc, &area,
                 Theme::Brush(marks & 1 << kModifiedMarker  ? colors.lineModified
                              : marks & 1 << kAddedMarker ? colors.lineAdded
                                                          : colors.lineRemoved));
        line = next(end);
    }
}

/// Drawn anew if it has other lines than before, after folding.
const MiniMap::Canvas& MiniMap::TileAt(sptr_t index)
{
    std::vector<sptr_t> lines;
    const sptr_t end = std::min((index + 1) * kTileLines, RowCount());
    for (sptr_t row = index * kTileLines; row < end; ++row) {
        lines.push_back(LineOfRow(row));
    }
    const int height = static_cast<int>(kTileLines) * lineHeight_;
    Tile& tile = tiles_.try_emplace(index, width_, height).first->second;
    if (tile.lines != lines) {
        tile.lines = std::move(lines);
        DrawTile(tile);
    }
    return tile.canvas;
}

void MiniMap::DrawTile(const Tile& tile)
{
    const RECT area{0, 0, width_, static_cast<int>(kTileLines) * lineHeight_};
    FillRect(tile.canvas.Dc(), &area, Theme::Brush(Theme::Colors().window));
    if (!face_ || tile.lines.empty()) {
        return;
    }
    if (!target_) {
        // In software, as the result goes into a bitmap in memory anyway.
        const auto properties =
            D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                                         {DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE}, 96, 96);
        if (FAILED(d2d_->CreateDCRenderTarget(&properties, &target_)) ||
            FAILED(target_->CreateSolidColorBrush(D2D1::ColorF(0), brush_.ReleaseAndGetAddressOf()))) {
            target_.Reset();
            return;
        }
        target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    }

    const sptr_t last   = tile.lines.back();
    const sptr_t styled = sci_(SCI_GETENDSTYLED);
    if (styled < sci_(SCI_GETLINEENDPOSITION, static_cast<uptr_t>(last))) {
        const sptr_t from = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(styled));
        const sptr_t to   = std::min(last + kStyleAhead, sci_(SCI_GETLINECOUNT) - 1);
        sci_(SCI_COLOURISE, static_cast<uptr_t>(sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(from))),
             sci_(SCI_GETLINEENDPOSITION, static_cast<uptr_t>(to)));
    }
    if (FAILED(target_->BindDC(tile.canvas.Dc(), &area))) {
        return;
    }
    target_->BeginDraw();
    int y = 0;
    for (const sptr_t line : tile.lines) {
        DrawTextLine(line, y);
        y += lineHeight_;
    }
    if (target_->EndDraw() == D2DERR_RECREATE_TARGET) {
        target_.Reset();
    }
}

void MiniMap::DrawTextLine(sptr_t line, int y)
{
    const auto columns = static_cast<size_t>(static_cast<float>(width_) / advance_) + 1;
    const sptr_t start = sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line));
    const sptr_t end   = std::min(sci_(SCI_GETLINEENDPOSITION, static_cast<uptr_t>(line)),
                                  start + 4 * static_cast<sptr_t>(columns)); // of UTF-8
    const auto length  = static_cast<size_t>(end - start);
    if (length == 0) {
        return;
    }
    styled_.resize(2 * length + 2);
    Sci_TextRangeFull range{{start, end}, styled_.data()};
    sci_(SCI_GETSTYLEDTEXTFULL, 0, &range);

    characters_.clear();
    characterColors_.clear();
    for (size_t i = 0; i < length && characters_.size() < columns;) {
        const COLORREF color   = colors_[static_cast<unsigned char>(styled_[2 * i + 1])];
        const UINT32 character = NextCharacter(styled_, i, length);
        const size_t tab       = static_cast<size_t>(tabWidth_);
        const size_t count     = character == L'\t' ? tab - characters_.size() % tab : 1;
        characters_.insert(characters_.end(), count, character == L'\t' ? L' ' : character);
        characterColors_.insert(characterColors_.end(), count, color);
    }
    glyphs_.resize(characters_.size());
    advances_.assign(characters_.size(), advance_);
    if (FAILED(face_->GetGlyphIndices(characters_.data(), static_cast<UINT32>(characters_.size()), glyphs_.data()))) {
        return;
    }
    for (size_t i = 0; i < characters_.size();) {
        if (characters_[i] == L' ') {
            ++i;
            continue;
        }
        size_t next = i + 1; // spaces have no color of their own
        while (next < characters_.size() &&
               (characterColors_[next] == characterColors_[i] || characters_[next] == L' ')) {
            ++next;
        }
        DWRITE_GLYPH_RUN run{};
        run.fontFace      = face_.Get();
        run.fontEmSize    = em_;
        run.glyphCount    = static_cast<UINT32>(next - i);
        run.glyphIndices  = &glyphs_[i];
        run.glyphAdvances = &advances_[i];
        brush_->SetColor(ToColor(characterColors_[i]));
        target_->DrawGlyphRun({static_cast<float>(i) * advance_, static_cast<float>(y + baseline_)}, &run, brush_.Get());
        i = next;
    }
}
