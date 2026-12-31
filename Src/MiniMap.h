#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <map>
#include <vector>

#include "CodeStyles.h"

/// The text of a Scintilla control in tiny print, without the lines that are hidden there. Those on
/// its screen are shaded, and the matches of the search are marked. A strip on the right has the lines that differ from the
/// repository, always of the whole text; a click there goes to its place. The size of the print follows the
/// width.
///
/// It works as in Visual Studio Code: dragging the shaded part goes through the whole text, however
/// long it is, and the map moves along; a click elsewhere goes there first. The map moves by pixels.
/// For this it draws the text itself, a few lines at a time into bitmaps, which it only copies while
/// it scrolls.
class MiniMap {
public:
    static bool Register(HINSTANCE instance);

    /// @param editor  Must live as long as the window.
    bool Create(HWND parent, int id, HWND editor);
    HWND Handle() const { return hwnd_; }

    /// The mouse at the left edge, up to this many pixels, is left to the parent.
    void SetGrip(int width) { grip_ = width; }
    /// After a change of the text or its colors.
    void Reset();
    /// Shows at once what has changed in the editor: its position or the folded lines.
    void Update();

private:
    /// A bitmap with its device context.
    class Canvas {
    public:
        Canvas(int width, int height);
        ~Canvas();
        Canvas(const Canvas&) = delete;
        Canvas& operator=(const Canvas&) = delete;

        HDC Dc() const { return dc_; }
        /// From the top, without gaps; nullptr if there is no memory.
        uint32_t* Pixels() const { return pixels_; }

    private:
        HDC dc_ = nullptr;
        HBITMAP bitmap_ = nullptr;
        HGDIOBJ previous_ = nullptr;
        uint32_t* pixels_ = nullptr;
    };

    /// Some rows of the map.
    struct Tile {
        Tile(int width, int height) : canvas(width, height) {}

        Canvas canvas;
        std::vector<sptr_t> lines; ///< The lines of the text that are drawn there.
    };

    /// What is where, in pixels.
    struct View {
        double offset = 0;       ///< Of the window in the map of the whole text.
        double sliderTop = 0;    ///< The shaded part, in the window.
        double sliderHeight = 0;
        double travel = 0;       ///< How far the shaded part can move.
        sptr_t rows = 0;         ///< Of the map.
        sptr_t lastTop = 0;      ///< The highest first line that the editor can show.

        bool operator==(const View&) const = default;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void OnButtonDown(int x, int y);
    void OnDrag(int y);
    void OnPaint();

    bool PrepareFont();
    View CurrentView();
    void FindRows();
    sptr_t RowCount() const;
    sptr_t LineOfRow(sptr_t row) const;
    sptr_t RowOfLine(sptr_t line) const;
    const Canvas& TileAt(sptr_t index);
    void DrawTile(const Tile& tile);
    void DrawTextLine(sptr_t line, int y);
    void DrawMarks(HDC dc, const View& view) const;
    void DrawChanges(HDC dc, const View& view) const;
    int StripWidth() const;
    double StripScale(const View& view) const;
    void Shade(const Canvas& canvas, const View& view) const;

    HWND hwnd_ = nullptr;
    HWND editor_ = nullptr;
    Sci sci_;
    int grip_ = 0;
    int width_ = 0;
    int height_ = 0;

    Microsoft::WRL::ComPtr<ID2D1Factory> d2d_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite_;
    Microsoft::WRL::ComPtr<IDWriteFontFace> face_;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> target_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
    float em_ = 0;      ///< The size of the font, in pixels.
    float advance_ = 0; ///< The width of a character.
    int lineHeight_ = 1;
    int baseline_ = 0;
    int tabWidth_ = 4;
    std::array<COLORREF, 256> colors_{}; ///< By style.

    std::map<sptr_t, Tile> tiles_;
    enum class Rows { All, Unfolded, Listed } rows_ = Rows::All; ///< Which lines of the text have a row.
    std::vector<sptr_t> listed_; ///< These lines, if the editor both wraps and hides lines.
    View shown_;

    bool dragging_ = false;
    double dragTop_ = 0;    ///< The first line of the editor by the mouse, between two lines as well.
    double grabOffset_ = 0; ///< From the top of the shaded part to the mouse.

    // Kept to spare allocations.
    std::vector<char> styled_;
    std::vector<UINT32> characters_;
    std::vector<COLORREF> characterColors_;
    std::vector<UINT16> glyphs_;
    std::vector<float> advances_;
};
