#include "SettingsPage.h"

#include <windowsx.h>
#include <objidl.h>
#include <uxtheme.h>

#include <algorithm>
#include <cwchar>
#include <utility>

// The GDI+ headers use min and max, which NOMINMAX removes.
namespace Gdiplus {
using std::max;
using std::min;
}
#include <gdiplus.h>

#include "Theme.h"
#include "resource.h"

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "uxtheme.lib")

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorSettingsPage";

// Sizes at 96 DPI
constexpr int kHeaderHeight = 64;
constexpr int kBackSize     = 40;
constexpr int kMargin       = 24;   // beside the cards
constexpr int kMaxWidth     = 1000; // of the cards, which a wider window centers
constexpr int kGroupHeight  = 44;   // of a heading with the space above it
constexpr int kCardHeight   = 68;
constexpr int kOptionHeight = 48;   // of a row in an unfolded card
constexpr int kCardGap      = 4;
constexpr int kIconColumn   = 56;
constexpr int kPadding      = 20;
constexpr int kSpacing      = 12;
constexpr int kRadius       = 6;
constexpr int kSwitchWidth  = 40;
constexpr int kSwitchHeight = 20; // also the size of a radio button

// Of the icon fonts of Windows
constexpr wchar_t kChevronDown  = L'\xE70D';
constexpr wchar_t kChevronUp    = L'\xE70E';
constexpr wchar_t kBack         = L'\xE72B';
constexpr wchar_t kChevronRight = L'\xE76C';

enum class Kind {
    Toggle,  ///< One checked item: a switch.
    Choice,  ///< Radio items: unfolds to radio buttons and shows the chosen one.
    Toggles, ///< Several checked items: unfolds to switches.
    Action,  ///< A command that does something.
};

struct Card {
    const wchar_t* group; ///< The heading above it; null if it belongs to the card before.
    Kind kind;
    wchar_t glyph;
    const wchar_t* title;
    const wchar_t* description;
    std::vector<UINT> commands;
};

const std::vector<Card>& Cards()
{
    static const std::vector<Card> cards{
        {L"Appearance", Kind::Choice, L'\xE790', L"Theme", L"Light, dark, or as the app mode of Windows",
         {IDM_THEME_SYSTEM, IDM_THEME_LIGHT, IDM_THEME_DARK}},
        {nullptr, Kind::Toggle, L'\xE946', L"Properties", L"Those of the selected node, on one of the sides (F4)",
         {IDM_VIEW_PROPERTIES}},
        {nullptr, Kind::Toggles, L'\xE700', L"Toolbars",
         L"For this computer and the resolution of this monitor. Drag them by the dots at their left end.",
         {IDM_TOOLBAR_FIRST, IDM_TOOLBAR_FIRST + 1, IDM_TOOLBAR_FIRST + 2, IDM_TOOLBAR_FIRST + 3, IDM_TOOLBAR_FIRST + 4,
          IDM_TOOLBAR_LAST}},
        {nullptr, Kind::Toggles, L'\xE90C', L"Panels around the file",
         L"The left side, the bottom and the right side (Ctrl+B, Ctrl+J, Ctrl+Alt+B)",
         {IDM_VIEW_LEFT, IDM_VIEW_BOTTOM, IDM_VIEW_RIGHT}},
        {nullptr, Kind::Toggles, L'\xE90D', L"Pages on the right",
         L"The others are on the left, together with the projects. The tabs can also be dragged there.",
         {IDM_RIGHT_WORKING_FILES, IDM_RIGHT_CHANGES, IDM_RIGHT_FILESYSTEM, IDM_RIGHT_SEARCHES, IDM_RIGHT_PROPERTIES,
          IDM_RIGHT_CHAT}},
        {nullptr, Kind::Choice, L'\xE8CB', L"Sort projects", L"Order in which the tree shows the projects of a group",
         {IDM_SORT_BUILD_ORDER, IDM_SORT_NAME}},
        {L"File view", Kind::Toggle, L'\xE8A9', L"Form designer",
         L"Form files are shown as in C++Builder and not as text (Alt+F12)", {IDM_VIEW_DESIGNER}},
        {nullptr, Kind::Toggle, L'\xE80A', L"Form grid", L"Dots on the form every 8 pixels, where controls snap",
         {IDM_VIEW_FORM_GRID}},
        {nullptr, Kind::Toggle, L'\xE14C', L"Form guidelines",
         L"Lines where a control lines up with others while the mouse moves it", {IDM_VIEW_FORM_GUIDES}},
        {nullptr, Kind::Toggle, L'\xE751', L"Word wrap", L"Long lines wrap at the width of the view (Alt+Z)",
         {IDM_VIEW_WORD_WRAP}},
        {nullptr, Kind::Toggle, L'\xE8A1', L"Minimap", L"Overview of the whole file in place of the scroll bar",
         {IDM_VIEW_MINIMAP}},
        {nullptr, Kind::Toggle, L'\xE82F', L"Suggestions while typing",
         L"In C++ files names and parameters appear by themselves; otherwise with Ctrl+Space and Ctrl+Shift+Space",
         {IDM_VIEW_SUGGESTIONS}},
        {nullptr, Kind::Toggle, L'\xE946', L"Quick info", L"A name under the mouse shows its declaration and the comment for it",
         {IDM_VIEW_QUICK_INFO}},
        {nullptr, Kind::Choice, L'\xE7FD', L"Tab size", L"Columns of a tab",
         {IDM_TAB_SIZE_1, IDM_TAB_SIZE_1 + 1, IDM_TAB_SIZE_1 + 2, IDM_TAB_SIZE_1 + 3, IDM_TAB_SIZE_1 + 4,
          IDM_TAB_SIZE_1 + 5, IDM_TAB_SIZE_1 + 6, IDM_TAB_SIZE_8}},
        {nullptr, Kind::Toggles, L'\xE8FD', L"Show symbols", L"Spaces, tabs, line ends and indent guides",
         {IDM_SHOW_SPACE_TAB, IDM_SHOW_LINE_ENDS, IDM_SHOW_INDENT_GUIDES}},
        {L"Files", Kind::Choice, L'\xE81C', L"History length", L"How many of the visited places View > History keeps",
         {IDM_HISTORY_LENGTH_FIRST, IDM_HISTORY_LENGTH_FIRST + 1, IDM_HISTORY_LENGTH_FIRST + 2,
          IDM_HISTORY_LENGTH_FIRST + 3, IDM_HISTORY_LENGTH_LAST}},
        {nullptr, Kind::Action, L'\xE81C', L"Clear the list of recent files", L"File > Recent Files is empty then",
         {IDM_RECENT_CLEAR}},
        {L"Tools", Kind::Action, L'\xE756', L"External tools", L"Programs, PowerShell and cmd commands in the menu Tools",
         {IDM_TOOLS_CONFIGURE}},
        {nullptr, Kind::Action, L'\xE771', L"Output colors",
         L"Rules and colors for the lines that a build writes, for light and dark", {IDM_OUTPUT_COLORS}},
        {L"Claude", Kind::Action, L'\xE8D7', L"API key", L"For the commands in Edit > Claude; Windows keeps it encrypted",
         {IDM_CLAUDE_KEY}},
        {nullptr, Kind::Choice, L'\xE99A', L"Model", L"The better one costs more, see the prices of Anthropic",
         {IDM_CLAUDE_MODEL_FIRST, IDM_CLAUDE_MODEL_FIRST + 1, IDM_CLAUDE_MODEL_LAST}},
        {nullptr, Kind::Toggle, L'\xE70F', L"Continue while typing",
         L"Claude Haiku suggests code when you pause, which sends the code around the caret; otherwise only with Ctrl+Enter",
         {IDM_CLAUDE_CONTINUE_AUTO}},
        {L"About", Kind::Action, L'\xE72C', L"Check for updates", L"Asks GitHub for the latest release",
         {IDM_HELP_UPDATES}},
        {nullptr, Kind::Toggle, L'\xE895', L"Check for updates automatically",
         L"20 seconds after the start and every six hours", {IDM_HELP_UPDATES_AUTO}},
        {nullptr, Kind::Action, L'\xE946', L"About CbprojEditor", L"Version and keyboard shortcuts",
         {IDM_HELP_ABOUT}},
    };
    return cards;
}

const Card& CardAt(int index)
{
    return Cards()[static_cast<size_t>(index)];
}

// --- Drawing ---

COLORREF Blend(COLORREF base, COLORREF over, int percent)
{
    const auto mix = [percent](int a, int b) { return (a * (100 - percent) + b * percent) / 100; };
    return RGB(mix(GetRValue(base), GetRValue(over)), mix(GetGValue(base), GetGValue(over)),
               mix(GetBValue(base), GetBValue(over)));
}

/// With GDI+, since the curves of GDI are jagged.
void FillRounded(HDC dc, const RECT& rect, int radius, COLORREF color)
{
    const int width    = rect.right - rect.left;
    const int height   = rect.bottom - rect.top;
    const int diameter = std::min({2 * radius, width, height});
    if (diameter <= 0) {
        return;
    }
    const int right  = rect.right - diameter;
    const int bottom = rect.bottom - diameter;
    Gdiplus::GraphicsPath path;
    path.AddArc(rect.left, rect.top, diameter, diameter, 180.0f, 90.0f);
    path.AddArc(right, rect.top, diameter, diameter, 270.0f, 90.0f);
    path.AddArc(right, bottom, diameter, diameter, 0.0f, 90.0f);
    path.AddArc(rect.left, bottom, diameter, diameter, 90.0f, 90.0f);
    path.CloseFigure();

    Gdiplus::Graphics graphics(dc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf); // keeps the straight edges sharp
    const Gdiplus::SolidBrush brush(Gdiplus::Color(GetRValue(color), GetGValue(color), GetBValue(color)));
    graphics.FillPath(&brush, &path);
}

/// A rounded area in the accent color while on, otherwise only its outline.
void DrawBase(HDC dc, const RECT& rect, int radius, bool on, COLORREF accent, COLORREF line, COLORREF back)
{
    FillRounded(dc, rect, radius, on ? accent : line);
    if (!on) {
        RECT inner = rect;
        InflateRect(&inner, -1, -1);
        FillRounded(dc, inner, radius - 1, back);
    }
}

void DrawSwitch(HDC dc, const RECT& rect, bool on, bool enabled, COLORREF back)
{
    const Palette& colors = Theme::Colors();
    const COLORREF line   = enabled ? colors.faceText : colors.grayText;
    const int height      = rect.bottom - rect.top;
    DrawBase(dc, rect, height / 2, on, enabled ? colors.accent : colors.grayText, line, back);
    const int margin = std::max(3, height / 4);
    const int knob   = height - 2 * margin;
    const int left   = on ? rect.right - margin - knob : rect.left + margin;
    FillRounded(dc, {left, rect.top + margin, left + knob, rect.top + margin + knob}, knob / 2, on ? back : line);
}

void DrawRadio(HDC dc, const RECT& rect, bool on, bool enabled, COLORREF back)
{
    const Palette& colors = Theme::Colors();
    const int size        = rect.bottom - rect.top;
    DrawBase(dc, rect, size / 2, on, enabled ? colors.accent : colors.grayText,
             enabled ? colors.faceText : colors.grayText, back);
    if (on) {
        RECT dot = rect;
        InflateRect(&dot, -size / 4, -size / 4);
        FillRounded(dc, dot, (dot.right - dot.left) / 2, back);
    }
}

COLORREF PageColor()
{
    return Theme::IsDark() ? Theme::Colors().window : Theme::Colors().face;
}

COLORREF CardColor()
{
    return Theme::IsDark() ? Theme::Colors().face : Theme::Colors().window;
}

/// Segoe Fluent Icons is part of Windows 11, Segoe MDL2 Assets of Windows 10.
HFONT CreateIconFont(int height)
{
    HFONT font = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    for (const wchar_t* face : {L"Segoe Fluent Icons", L"Segoe MDL2 Assets"}) {
        if (font) {
            DeleteObject(font);
        }
        font = CreateFontW(-height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, face);
        // Windows replaces a missing font without a word.
        const HGDIOBJ previous = SelectObject(dc, font);
        wchar_t actual[LF_FACESIZE]{};
        GetTextFaceW(dc, ARRAYSIZE(actual), actual);
        SelectObject(dc, previous);
        if (_wcsicmp(actual, face) == 0) {
            break;
        }
    }
    DeleteDC(dc);
    return font;
}

} // namespace

SettingsPage::~SettingsPage()
{
    DeleteFonts();
}

void SettingsPage::Close()
{
    if (hwnd_) {
        DestroyWindow(hwnd_);
    }
}

void SettingsPage::Show(HWND owner)
{
    if (!hwnd_) {
        owner_ = owner;
        expanded_.assign(Cards().size(), false);
        scroll_  = 0;
        hot_     = -1;
        pressed_ = -1;
        focus_   = -1;

        HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize        = sizeof(wc);
        wc.lpfnWndProc   = WndProc;
        wc.hInstance     = instance;
        wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kClassName;
        RegisterClassExW(&wc); // fails harmlessly from the second time on
        if (!CreateWindowExW(WS_EX_TOOLWINDOW, kClassName, L"Settings", WS_POPUP, 0, 0, 0, 0, owner, nullptr, instance,
                             this)) {
            return;
        }
        Place();
        ShowWindow(hwnd_, SW_SHOW);
    }
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
}

void SettingsPage::Place()
{
    if (!hwnd_) {
        return;
    }
    if (const UINT dpi = GetDpiForWindow(owner_); dpi != dpi_ || !font_) {
        dpi_ = dpi;
        CreateFonts();
    }
    RECT client{};
    GetClientRect(owner_, &client);
    MapWindowPoints(owner_, nullptr, reinterpret_cast<POINT*>(&client), 2);
    SetWindowPos(hwnd_, nullptr, client.left, client.top, client.right - client.left, client.bottom - client.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    Layout();
}

void SettingsPage::Refresh()
{
    if (hwnd_) {
        Invalidate();
    }
}

void SettingsPage::CreateFonts()
{
    DeleteFonts();
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi_);
    const auto create = [this, &metrics](int height, LONG weight) {
        LOGFONTW font = metrics.lfMessageFont;
        font.lfHeight = -Scale(height);
        font.lfWeight = weight;
        return CreateFontIndirectW(&font);
    };
    titleFont_     = create(26, FW_SEMIBOLD);
    groupFont_     = create(14, FW_SEMIBOLD);
    font_          = create(14, FW_NORMAL);
    smallFont_     = create(12, FW_NORMAL);
    iconFont_      = CreateIconFont(Scale(18));
    smallIconFont_ = CreateIconFont(Scale(12));
}

void SettingsPage::DeleteFonts()
{
    for (HFONT* font : {&titleFont_, &groupFont_, &font_, &smallFont_, &iconFont_, &smallIconFont_}) {
        if (*font) {
            DeleteObject(*font);
            *font = nullptr;
        }
    }
}

// --- State of the menu ---

bool SettingsPage::IsEnabled(UINT command) const
{
    const UINT state = GetMenuState(GetMenu(owner_), command, MF_BYCOMMAND);
    return state != static_cast<UINT>(-1) && !(state & (MF_GRAYED | MF_DISABLED));
}

bool SettingsPage::IsChecked(UINT command) const
{
    const UINT state = GetMenuState(GetMenu(owner_), command, MF_BYCOMMAND);
    return state != static_cast<UINT>(-1) && state & MF_CHECKED;
}

/// The text of the menu item without its access key and shortcut.
std::wstring SettingsPage::Label(UINT command) const
{
    wchar_t buffer[128]{};
    GetMenuStringW(GetMenu(owner_), command, buffer, ARRAYSIZE(buffer), MF_BYCOMMAND);
    std::wstring text = buffer;
    text.resize(std::min(text.size(), text.find(L'\t')));
    std::erase(text, L'&');
    return text;
}

// --- Layout ---

void SettingsPage::Layout()
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int width = std::clamp<int>(client.right - 2 * Scale(kMargin), 0, Scale(kMaxWidth));
    const int left  = std::max<int>(Scale(kMargin), (client.right - width) / 2);

    headings_.clear();
    hits_.clear();
    const int back = (Scale(kHeaderHeight) - Scale(kBackSize)) / 2;
    hits_.push_back({Part::Back, -1, -1, {back, back, back + Scale(kBackSize), back + Scale(kBackSize)}});

    int y = 0;
    for (int i = 0; i < static_cast<int>(Cards().size()); ++i) {
        const Card& card = CardAt(i);
        if (card.group) {
            headings_.push_back({card.group, {left, y, left + width, y + Scale(kGroupHeight)}});
            y += Scale(kGroupHeight);
        }
        hits_.push_back({Part::Card, i, -1, {left, y, left + width, y + Scale(kCardHeight)}});
        y += Scale(kCardHeight);
        if (expanded_[static_cast<size_t>(i)]) {
            for (int option = 0; option < static_cast<int>(card.commands.size()); ++option) {
                hits_.push_back({Part::Option, i, option, {left, y, left + width, y + Scale(kOptionHeight)}});
                y += Scale(kOptionHeight);
            }
        }
        y += Scale(kCardGap);
    }
    contentHeight_ = y + Scale(kMargin);
    hot_ = -1;
    SetScroll(scroll_);
}

RECT SettingsPage::ScrollArea() const
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    client.top = std::min<LONG>(client.bottom, Scale(kHeaderHeight));
    return client;
}

RECT SettingsPage::HitRect(int hit) const
{
    RECT rect = hits_[static_cast<size_t>(hit)].rect;
    if (hits_[static_cast<size_t>(hit)].part != Part::Back) {
        OffsetRect(&rect, 0, ScrollArea().top - scroll_);
    }
    return rect;
}

/// Returns -1 if there is nothing, or if it is disabled.
int SettingsPage::HitAt(POINT point) const
{
    const RECT area = ScrollArea();
    for (int i = 0; i < static_cast<int>(hits_.size()); ++i) {
        const Hit& hit  = hits_[static_cast<size_t>(i)];
        const RECT rect = HitRect(i);
        if (PtInRect(&rect, point) && (hit.part == Part::Back || PtInRect(&area, point))) {
            return Enabled(hit) ? i : -1;
        }
    }
    return -1;
}

int SettingsPage::Find(Part part, int card, int option) const
{
    const auto found = std::ranges::find_if(hits_, [=](const Hit& hit) {
        return hit.part == part && hit.card == card && hit.option == option;
    });
    return found == hits_.end() ? -1 : static_cast<int>(found - hits_.begin());
}

bool SettingsPage::Enabled(const Hit& hit) const
{
    if (hit.part == Part::Back) {
        return true;
    }
    const std::vector<UINT>& commands = CardAt(hit.card).commands;
    return hit.part == Part::Option ? IsEnabled(commands[static_cast<size_t>(hit.option)])
                                    : std::ranges::any_of(commands, [this](UINT id) { return IsEnabled(id); });
}

int SettingsPage::MaxScroll() const
{
    const RECT area = ScrollArea();
    return std::max<int>(0, contentHeight_ - (area.bottom - area.top));
}

void SettingsPage::SetScroll(int scroll)
{
    scroll_ = std::clamp(scroll, 0, MaxScroll());
    Invalidate();
}

void SettingsPage::ScrollIntoView(int hit)
{
    if (hit <= 0) { // nothing or the back button
        return;
    }
    const RECT area  = ScrollArea();
    const RECT& rect = hits_[static_cast<size_t>(hit)].rect;
    if (rect.top < scroll_) {
        SetScroll(rect.top - Scale(kGroupHeight)); // with the heading, if there is one
    } else if (rect.bottom > scroll_ + area.bottom - area.top) {
        SetScroll(rect.bottom - (area.bottom - area.top) + Scale(kCardGap));
    }
}

// --- Actions ---

void SettingsPage::MoveFocus(int step)
{
    const int count = static_cast<int>(hits_.size());
    int next = focus_ < 0 ? (step > 0 ? 0 : count - 1) : (focus_ + step + count) % count;
    while (!Enabled(hits_[static_cast<size_t>(next)])) { // the back button never is disabled
        next = (next + step + count) % count;
    }
    focus_ = next;
    ScrollIntoView(next);
    Invalidate();
}

void SettingsPage::Activate(int index)
{
    if (index < 0 || !Enabled(hits_[static_cast<size_t>(index)])) {
        return;
    }
    const Hit hit = hits_[static_cast<size_t>(index)];
    if (hit.part == Part::Back) {
        DestroyWindow(hwnd_);
        return;
    }
    const Card& card = CardAt(hit.card);
    if (hit.part == Part::Card && (card.kind == Kind::Choice || card.kind == Kind::Toggles)) {
        const auto position = static_cast<size_t>(hit.card);
        expanded_[position] = !expanded_[position];
        const bool focused = focus_ >= 0;
        Layout();
        focus_ = focused ? Find(Part::Card, hit.card) : -1;
        if (expanded_[position]) {
            ScrollIntoView(Find(Part::Option, hit.card, static_cast<int>(card.commands.size()) - 1));
            ScrollIntoView(Find(Part::Card, hit.card));
        }
        return;
    }
    // As if chosen in the menu; the owner then calls Refresh().
    SendMessageW(owner_, WM_COMMAND, card.commands[static_cast<size_t>(std::max(hit.option, 0))], 0);
}

// --- Painting ---

void SettingsPage::DrawLine(HDC dc, const std::wstring& text, RECT area, HFONT font, COLORREF color,
                            UINT format) const
{
    const HGDIOBJ previous = SelectObject(dc, font);
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), -1, &area, format | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, previous);
}

void SettingsPage::Paint(HDC dc)
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const Palette& colors = Theme::Colors();
    FillRect(dc, &client, Theme::Brush(PageColor()));
    SetBkMode(dc, TRANSPARENT);

    // The header stays in place, the cards scroll below it.
    if (hot_ == 0 || pressed_ == 0 || focus_ == 0) {
        FillRounded(dc, HitRect(0), Scale(4), pressed_ == 0 ? colors.facePressed : colors.faceHot);
    }
    const RECT back = HitRect(0);
    DrawLine(dc, {kBack}, back, iconFont_, colors.faceText, DT_CENTER | DT_VCENTER);
    const RECT area = ScrollArea();
    DrawLine(dc, L"Settings", {back.right + Scale(kSpacing), 0, client.right - Scale(kMargin), area.top}, titleFont_,
             colors.faceText, DT_VCENTER);

    const int state = SaveDC(dc);
    IntersectClipRect(dc, area.left, area.top, area.right, area.bottom);
    for (const Heading& heading : headings_) {
        RECT rect = heading.rect;
        OffsetRect(&rect, 0, area.top - scroll_);
        rect.left += Scale(2);
        rect.bottom -= Scale(8);
        DrawLine(dc, heading.text, rect, groupFont_, colors.faceText, DT_BOTTOM);
    }
    for (int i = 0; i < static_cast<int>(Cards().size()); ++i) {
        PaintCard(dc, i);
    }
    if (const int range = MaxScroll(); range > 0) { // a thin bar shows the position
        const int height = area.bottom - area.top;
        const int thumb  = std::max(Scale(32), MulDiv(height, height, contentHeight_));
        const int top    = area.top + MulDiv(height - thumb, scroll_, range);
        FillRounded(dc, {client.right - Scale(5), top, client.right - Scale(2), top + thumb}, Scale(1),
                    colors.grayText);
    }
    RestoreDC(dc, state);
}

void SettingsPage::PaintCard(HDC dc, int index)
{
    const Palette& colors = Theme::Colors();
    const Card& card      = CardAt(index);
    const bool expanded   = expanded_[static_cast<size_t>(index)];
    const int first       = Find(Part::Card, index);
    const int last        = expanded ? first + static_cast<int>(card.commands.size()) : first;

    const RECT top = HitRect(first);
    RECT whole     = top;
    whole.bottom   = HitRect(last).bottom;
    FillRounded(dc, whole, Scale(kRadius), CardColor());

    for (int i = first; i <= last; ++i) {
        const Hit& hit = hits_[static_cast<size_t>(i)];
        if ((i == hot_ || i == pressed_ || i == focus_) && Enabled(hit)) {
            const RECT rect = HitRect(i);
            if (i == focus_) {
                FillRounded(dc, rect, Scale(kRadius), colors.faceText);
            }
            RECT inner = rect;
            InflateRect(&inner, i == focus_ ? -1 : 0, i == focus_ ? -1 : 0);
            FillRounded(dc, inner, Scale(kRadius),
                        Blend(CardColor(), i == pressed_ ? colors.facePressed : colors.faceHot, 70));
        }
        if (hit.part == Part::Option) {
            PaintOption(dc, hit);
        }
    }

    const bool enabled  = Enabled(hits_[static_cast<size_t>(first)]);
    const COLORREF text = enabled ? colors.faceText : colors.grayText;
    DrawLine(dc, {card.glyph}, {top.left, top.top, top.left + Scale(kIconColumn), top.bottom}, iconFont_, text,
             DT_CENTER | DT_VCENTER);

    // On the right a switch with its state, or an arrow with the chosen value.
    int right = top.right - Scale(kPadding);
    std::wstring value;
    const int middle = (top.top + top.bottom) / 2;
    if (card.kind == Kind::Toggle) {
        const bool on = IsChecked(card.commands.front());
        const int y   = middle - Scale(kSwitchHeight) / 2;
        const RECT rect{right - Scale(kSwitchWidth), y, right, y + Scale(kSwitchHeight)};
        DrawSwitch(dc, rect, on, enabled, CardColor());
        value = on ? L"On" : L"Off";
        right = rect.left - Scale(kSpacing);
    } else {
        const wchar_t glyph = card.kind == Kind::Action ? kChevronRight : expanded ? kChevronUp : kChevronDown;
        DrawLine(dc, {glyph}, {right - Scale(kPadding), top.top, right, top.bottom}, smallIconFont_, text,
                 DT_CENTER | DT_VCENTER);
        right -= Scale(kPadding) + Scale(kSpacing);
        if (card.kind == Kind::Choice && !expanded) {
            const auto chosen = std::ranges::find_if(card.commands, [this](UINT id) { return IsChecked(id); });
            value = chosen == card.commands.end() ? L"" : Label(*chosen);
        }
    }
    const int left = top.left + Scale(kIconColumn);
    if (!value.empty()) {
        DrawLine(dc, value, {left, top.top, right, top.bottom}, font_, text, DT_RIGHT | DT_VCENTER);
        const HGDIOBJ previous = SelectObject(dc, font_);
        SIZE size{};
        GetTextExtentPoint32W(dc, value.c_str(), static_cast<int>(value.size()), &size);
        SelectObject(dc, previous);
        right -= size.cx + Scale(kSpacing);
    }
    const int split = middle + Scale(2);
    DrawLine(dc, card.title, {left, top.top, right, split}, font_, text, DT_BOTTOM);
    DrawLine(dc, card.description, {left, split, right, top.bottom}, smallFont_, colors.grayText, DT_TOP);
}

/// A radio button or a switch, below a line.
void SettingsPage::PaintOption(HDC dc, const Hit& hit)
{
    const Palette& colors = Theme::Colors();
    const Card& card      = CardAt(hit.card);
    const UINT command    = card.commands[static_cast<size_t>(hit.option)];
    const bool on         = IsChecked(command);
    const bool enabled    = IsEnabled(command);
    RECT row = hit.rect;
    OffsetRect(&row, 0, ScrollArea().top - scroll_);
    const RECT line{row.left, row.top, row.right, row.top + 1};
    FillRect(dc, &line, Theme::Brush(PageColor()));

    RECT label{row.left + Scale(kIconColumn), row.top, row.right - Scale(kPadding), row.bottom};
    const int size = Scale(kSwitchHeight);
    const int y    = (row.top + row.bottom - size) / 2;
    if (card.kind == Kind::Choice) {
        DrawRadio(dc, {label.left, y, label.left + size, y + size}, on, enabled, CardColor());
        label.left += size + Scale(kSpacing);
    } else {
        DrawSwitch(dc, {label.right - Scale(kSwitchWidth), y, label.right, y + size}, on, enabled, CardColor());
        label.right -= Scale(kSwitchWidth) + Scale(kSpacing);
    }
    DrawLine(dc, Label(command), label, font_, enabled ? colors.faceText : colors.grayText, DT_VCENTER);
}

// --- Messages ---

LRESULT CALLBACK SettingsPage::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<SettingsPage*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<SettingsPage*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCDESTROY && self) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        self->hwnd_ = nullptr;
        self = nullptr;
    }
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT SettingsPage::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; // of a mouse message
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd_, &ps);
        RECT client{};
        GetClientRect(hwnd_, &client);
        HDC memory = nullptr;
        const HPAINTBUFFER buffer = BeginBufferedPaint(dc, &client, BPBF_COMPATIBLEBITMAP, nullptr, &memory);
        Paint(buffer ? memory : dc);
        if (buffer) {
            EndBufferedPaint(buffer, TRUE);
        }
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_ACTIVATE:
        // The title bar of the owner stays active while the page is.
        if (LOWORD(wParam) != WA_INACTIVE) {
            SendMessageW(owner_, WM_NCACTIVATE, TRUE, 0);
            SetFocus(hwnd_);
        } else if (reinterpret_cast<HWND>(lParam) != owner_) {
            SendMessageW(owner_, WM_NCACTIVATE, FALSE, 0);
        }
        return 0;
    case WM_DPICHANGED: // follows the owner, see Place()
        return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&track);
        if (const int hit = HitAt(point); hit != hot_) {
            hot_ = hit;
            Invalidate();
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        hot_ = -1;
        Invalidate();
        return 0;
    case WM_LBUTTONDOWN:
        pressed_ = HitAt(point);
        focus_   = -1;
        SetCapture(hwnd_);
        Invalidate();
        return 0;
    case WM_LBUTTONUP: {
        const int pressed = std::exchange(pressed_, -1);
        ReleaseCapture();
        Invalidate();
        if (pressed >= 0 && pressed == HitAt(point)) {
            Activate(pressed);
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        pressed_ = -1;
        Invalidate();
        return 0;
    case WM_XBUTTONUP:
        if (GET_XBUTTON_WPARAM(wParam) == XBUTTON1) {
            DestroyWindow(hwnd_);
            return TRUE;
        }
        break;
    case WM_MOUSEWHEEL:
        SetScroll(scroll_ - MulDiv(GET_WHEEL_DELTA_WPARAM(wParam), 2 * Scale(kOptionHeight), WHEEL_DELTA));
        return 0;
    case WM_KEYDOWN:
        if (OnKey(wParam)) {
            return 0;
        }
        break;
    case WM_SYSKEYDOWN:
        if (wParam == VK_LEFT) { // as in a browser
            DestroyWindow(hwnd_);
            return 0;
        }
        break;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

bool SettingsPage::OnKey(WPARAM key)
{
    const RECT area = ScrollArea();
    const int page  = (area.bottom - area.top) * 9 / 10;
    switch (key) {
    case VK_ESCAPE:
    case VK_BACK:
    case VK_BROWSER_BACK:
        DestroyWindow(hwnd_);
        return true;
    case VK_TAB:
        MoveFocus(GetKeyState(VK_SHIFT) < 0 ? -1 : 1);
        return true;
    case VK_DOWN:
        MoveFocus(1);
        return true;
    case VK_UP:
        MoveFocus(-1);
        return true;
    case VK_RETURN:
    case VK_SPACE:
        Activate(focus_);
        return true;
    case VK_PRIOR:
        SetScroll(scroll_ - page);
        return true;
    case VK_NEXT:
        SetScroll(scroll_ + page);
        return true;
    case VK_HOME:
        SetScroll(0);
        return true;
    case VK_END:
        SetScroll(MaxScroll());
        return true;
    default:
        return false;
    }
}
