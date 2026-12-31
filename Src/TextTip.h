#pragma once

#include <windows.h>

#include <string>
#include <utility>
#include <vector>

/// A small window with a declaration and what is said about it, beside a list or above the text. It never gets the focus,
/// and the mouse goes through it.
class TextTip {
public:
    struct Content {
        std::wstring before; ///< In gray, such as "2 of 3".
        std::wstring text;
        std::pair<size_t, size_t> bold; ///< Where a part of the text that stands out begins and ends.
        std::wstring note;   ///< Below it.
        bool operator==(const Content&) const = default;
    };
    /// Where it is shown, if there is room.
    enum class Side { Above, Below, Beside };

    TextTip() = default;
    ~TextTip();
    TextTip(const TextTip&) = delete;
    TextTip& operator=(const TextTip&) = delete;

    static bool Register(HINSTANCE instance);

    /// @param owner  The tip stays in front of its top-level window.
    bool Create(HWND owner);
    void Destroy();

    /// @param anchor  On the screen, which stays free.
    void Show(Content content, const RECT& anchor, Side side);
    void Close();
    bool Open() const { return IsWindowVisible(hwnd_) != FALSE; }

    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme() { InvalidateRect(hwnd_, nullptr, TRUE); }

private:
    struct Piece {
        std::wstring text;
        POINT at{};
        bool bold = false;
        bool gray = false;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    SIZE Arrange(int width);
    void Paint();
    HFONT FontOf(const Piece& piece) const { return piece.bold && bold_ ? bold_ : font_; }
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr; ///< Belongs to the main window.
    HFONT bold_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    Content content_;
    std::vector<Piece> pieces_; ///< The parts of the lines, as they are placed in the window.
};
