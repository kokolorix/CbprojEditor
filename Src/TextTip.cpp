#include "TextTip.h"

#include <algorithm>

#include "Theme.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorTextTip";

// Sizes at 96 DPI
constexpr int kPadding  = 6;
constexpr int kGap      = 2; // to what it belongs to
constexpr int kMaxWidth = 560;

} // namespace

TextTip::~TextTip()
{
    if (bold_) {
        DeleteObject(bold_);
    }
}

bool TextTip::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_DROPSHADOW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

bool TextTip::Create(HWND owner)
{
    hwnd_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kClassName, L"", WS_POPUP, 0, 0, 0, 0,
                            GetAncestor(owner, GA_ROOT), nullptr, GetModuleHandleW(nullptr), this);
    return hwnd_ != nullptr;
}

void TextTip::Destroy()
{
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

LRESULT CALLBACK TextTip::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams));
    }
    auto* self = reinterpret_cast<TextTip*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT:
        if (self && self->hwnd_) {
            self->Paint();
            return 0;
        }
        break;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/// Places the words in lines of at most this width. Returns the size of all of them.
SIZE TextTip::Arrange(int width)
{
    pieces_.clear();
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    POINT at{};
    LONG widest = 0;
    const auto add = [&](const std::wstring& text, size_t begin, size_t end, bool bold, bool gray) {
        while (begin < end) {
            if (text[begin] == L'\n') {
                at = {0, at.y + metrics.tmHeight};
                ++begin;
                continue;
            }
            size_t next = std::min(text.find_first_of(L" \n", begin), end); // a word with the space behind it
            next += next < end && text[next] == L' ' ? 1 : 0;
            Piece piece{text.substr(begin, next - begin), {}, bold, gray};
            SelectObject(dc, FontOf(piece));
            const auto measure = [dc](const std::wstring& word, size_t length) {
                SIZE size{};
                GetTextExtentPoint32W(dc, word.c_str(), static_cast<int>(length), &size);
                return size.cx;
            };
            const size_t visible = piece.text.ends_with(L' ') ? piece.text.size() - 1 : piece.text.size();
            if (at.x > 0 && at.x + measure(piece.text, visible) > width) {
                at = {0, at.y + metrics.tmHeight};
            }
            if (Piece* last = pieces_.empty() ? nullptr : &pieces_.back();
                last && at.x > 0 && last->at.y == at.y && last->bold == bold && last->gray == gray) { // drawn as one text
                last->text += piece.text;
                piece = std::move(*last);
                pieces_.pop_back();
            } else {
                piece.at = at;
            }
            widest = std::max(widest, piece.at.x + measure(piece.text, piece.text.ends_with(L' ') ? piece.text.size() - 1 : piece.text.size()));
            at.x   = piece.at.x + measure(piece.text, piece.text.size());
            pieces_.push_back(std::move(piece));
            begin = next;
        }
    };
    if (!content_.before.empty()) {
        add(content_.before + L"  ", 0, content_.before.size() + 2, false, true);
    }
    const std::wstring& text = content_.text;
    const size_t first = std::min(content_.bold.first, text.size());
    const size_t last  = std::clamp(content_.bold.second, first, text.size());
    add(text, 0, first, false, false);
    add(text, first, last, true, false);
    add(text, last, text.size(), false, false);
    if (!content_.note.empty()) {
        at = {0, at.y + (pieces_.empty() ? 0 : metrics.tmHeight + Scale(4))};
        add(content_.note, 0, content_.note.size(), false, true);
    }
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    return {widest, at.y + metrics.tmHeight};
}

void TextTip::Show(Content content, const RECT& anchor, Side side)
{
    if (!hwnd_ || (content.text.empty() && content.note.empty())) {
        Close();
        return;
    }
    content_ = std::move(content);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &monitor);
    const RECT& work = monitor.rcWork;
    const int border = Scale(kPadding) + 1;
    const int gap    = Scale(kGap);
    int width        = std::min<int>(Scale(kMaxWidth), work.right - work.left);
    if (side == Side::Beside) { // where there is more room
        const int room = std::max(work.right - anchor.right, anchor.left - work.left) - gap;
        width = std::clamp(width, std::min(Scale(200), width), std::max(Scale(200), room));
    }
    const SIZE text = Arrange(width - 2 * border);
    const SIZE size{text.cx + 2 * border, text.cy + 2 * border};
    POINT at{};
    if (side == Side::Beside) {
        at.x = anchor.right + gap + size.cx <= work.right || work.right - anchor.right >= anchor.left - work.left
                   ? anchor.right + gap
                   : anchor.left - gap - size.cx;
        at.y = anchor.top;
    } else {
        const int above = anchor.top - gap - size.cy;
        const int below = anchor.bottom + gap;
        const bool up   = side == Side::Above ? above >= work.top : below + size.cy > work.bottom && above >= work.top;
        at = {anchor.left, up ? above : below};
    }
    at.x = std::max(work.left, std::min(at.x, work.right - size.cx));
    at.y = std::max(work.top, std::min(at.y, work.bottom - size.cy));
    SetWindowPos(hwnd_, HWND_TOP, at.x, at.y, size.cx, size.cy, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void TextTip::Close()
{
    if (hwnd_ && Open()) {
        ShowWindow(hwnd_, SW_HIDE);
    }
}

void TextTip::Paint()
{
    PAINTSTRUCT paint{};
    HDC target = BeginPaint(hwnd_, &paint);
    RECT client{};
    GetClientRect(hwnd_, &client);
    HDC dc = CreateCompatibleDC(target); // it changes with every letter, so it must not flicker
    HBITMAP bitmap = CreateCompatibleBitmap(target, client.right, client.bottom);
    const HGDIOBJ before = SelectObject(dc, bitmap);

    const Palette& colors = Theme::Colors();
    FillRect(dc, &client, Theme::Brush(colors.shadow));
    RECT inner = client;
    InflateRect(&inner, -1, -1);
    FillRect(dc, &inner, Theme::Brush(colors.window));
    SetBkMode(dc, TRANSPARENT);
    const int border = Scale(kPadding) + 1;
    const HGDIOBJ font = SelectObject(dc, font_);
    for (const Piece& piece : pieces_) {
        SelectObject(dc, FontOf(piece));
        SetTextColor(dc, piece.gray ? colors.grayText : colors.text);
        TextOutW(dc, border + piece.at.x, border + piece.at.y, piece.text.c_str(), static_cast<int>(piece.text.size()));
    }
    SelectObject(dc, font);

    BitBlt(target, 0, 0, client.right, client.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, before);
    DeleteObject(bitmap);
    DeleteDC(dc);
    EndPaint(hwnd_, &paint);
}

void TextTip::SetFont(HFONT font, UINT dpi)
{
    Close();
    font_ = font;
    dpi_  = dpi;
    if (bold_) {
        DeleteObject(bold_);
        bold_ = nullptr;
    }
    if (LOGFONTW info{}; GetObjectW(font, sizeof(info), &info)) {
        info.lfWeight = FW_BOLD;
        bold_ = CreateFontIndirectW(&info);
    }
}
