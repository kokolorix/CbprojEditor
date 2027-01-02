#include "SettingsPage.h"

#include <commctrl.h>
#include <windowsx.h>
#include <objidl.h>
#include <uxtheme.h>

#include <algorithm>
#include <cwchar>
#include <sstream>
#include <utility>

// The GDI+ headers use min and max, which NOMINMAX removes.
namespace Gdiplus {
using std::max;
using std::min;
}
#include <gdiplus.h>

#include "ClearButton.h"
#include "NamePattern.h"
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
constexpr int kTitleWidth   = 120;
constexpr int kFilterWidth  = 280;
constexpr int kFilterHeight = 28;
constexpr int kListWidth    = 200;  // of the sections on the left
constexpr int kListItem     = 40;   // height of one of them
constexpr int kListMinWidth = 760;  // of the window; a narrower one has no list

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

/// A heading, which the list on the left has as well.
struct Section {
    const wchar_t* title;
    wchar_t glyph;
};

constexpr Section kAppearance{L"Appearance", L'\xE790'};
constexpr Section kFileView{L"File view", L'\xE890'};
constexpr Section kFiles{L"Files", L'\xE8A5'};
constexpr Section kBackupSection{L"Backup", L'\xE74E'};
constexpr Section kTools{L"Tools", L'\xE90F'};
constexpr Section kClaude{L"Claude", L'\xE99A'};
constexpr Section kAbout{L"About", L'\xE946'};

struct Card {
    const Section* section; ///< The heading above it; null if it belongs to the card before.
    Kind kind;
    wchar_t glyph;
    const wchar_t* title;
    const wchar_t* description;
    std::vector<UINT> commands;
};

const std::vector<Card>& Cards()
{
    static const std::vector<Card> cards{
        {&kAppearance, Kind::Choice, L'\xE790', L"Theme", L"Light, dark, or as the app mode of Windows",
         {IDM_THEME_SYSTEM, IDM_THEME_LIGHT, IDM_THEME_DARK}},
        {nullptr, Kind::Toggle, L'\xE946', L"Properties", L"Those of the selected node, on one of the sides (F4)",
         {IDM_VIEW_PROPERTIES}},
        {nullptr, Kind::Toggles, L'\xE700', L"Toolbars",
         L"For this computer and the resolution of this monitor. Drag them by the dots at their left end.",
         {IDM_TOOLBAR_FIRST, IDM_TOOLBAR_FIRST + 1, IDM_TOOLBAR_FIRST + 2, IDM_TOOLBAR_FIRST + 3, IDM_TOOLBAR_FIRST + 4,
          IDM_TOOLBAR_FIRST + 5, IDM_TOOLBAR_LAST}},
        {nullptr, Kind::Toggles, L'\xE90C', L"Panels around the file",
         L"The left side, the bottom and the right side (Ctrl+B, Ctrl+J, Ctrl+Alt+B)",
         {IDM_VIEW_LEFT, IDM_VIEW_BOTTOM, IDM_VIEW_RIGHT}},
        {nullptr, Kind::Toggles, L'\xE90D', L"Pages on the right",
         L"The others are on the left, together with the projects. The tabs can also be dragged there.",
         {IDM_RIGHT_WORKING_FILES, IDM_RIGHT_CHANGES, IDM_RIGHT_FILESYSTEM, IDM_RIGHT_SEARCHES, IDM_RIGHT_PROPERTIES,
          IDM_RIGHT_CHAT, IDM_RIGHT_OUTLINE}},
        {nullptr, Kind::Choice, L'\xE8CB', L"Sort projects", L"Order in which the tree shows the projects of a group",
         {IDM_SORT_BUILD_ORDER, IDM_SORT_NAME}},
        {&kFileView, Kind::Toggle, L'\xE8A9', L"Form designer",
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
        {nullptr, Kind::Toggle, L'\xE943', L"Close brackets and quotes",
         L"Typing an opening one in C++, Pascal or PowerShell adds the closing one behind the caret", {IDM_VIEW_CLOSE_BRACKETS}},
        {nullptr, Kind::Choice, L'\xE7FD', L"Tab size", L"Columns of a tab",
         {IDM_TAB_SIZE_1, IDM_TAB_SIZE_1 + 1, IDM_TAB_SIZE_1 + 2, IDM_TAB_SIZE_1 + 3, IDM_TAB_SIZE_1 + 4,
          IDM_TAB_SIZE_1 + 5, IDM_TAB_SIZE_1 + 6, IDM_TAB_SIZE_8}},
        {nullptr, Kind::Toggles, L'\xE8FD', L"Show symbols", L"Spaces, tabs, line ends and indent guides",
         {IDM_SHOW_SPACE_TAB, IDM_SHOW_LINE_ENDS, IDM_SHOW_INDENT_GUIDES}},
        {&kFiles, Kind::Choice, L'\xE81C', L"History length", L"How many of the visited places View > History keeps",
         {IDM_HISTORY_LENGTH_FIRST, IDM_HISTORY_LENGTH_FIRST + 1, IDM_HISTORY_LENGTH_FIRST + 2,
          IDM_HISTORY_LENGTH_FIRST + 3, IDM_HISTORY_LENGTH_LAST}},
        {nullptr, Kind::Action, L'\xE81C', L"Clear the list of recent files", L"File > Recent Files is empty then",
         {IDM_RECENT_CLEAR}},
        {&kBackupSection, Kind::Action, L'\xE74E', L"Back up the settings", L"Copies them to the folder of this computer",
         {IDM_SETTINGS_BACKUP}},
        {nullptr, Kind::Action, L'\xE8AB', L"Compare with the backup", L"In Beyond Compare", {IDM_SETTINGS_COMPARE}},
        {nullptr, Kind::Action, L'\xE8B7', L"Backup folder", L"With a folder for each computer", {IDM_SETTINGS_BACKUP_FOLDER}},
        {&kTools, Kind::Action, L'\xE756', L"External tools", L"Programs, PowerShell and cmd commands in the menu Tools",
         {IDM_TOOLS_CONFIGURE}},
        {nullptr, Kind::Action, L'\xE771', L"Output colors",
         L"Rules and colors for the lines that a build writes, for light and dark", {IDM_OUTPUT_COLORS}},
        {nullptr, Kind::Toggle, L'\xEBE8', L"Stop at exceptions",
         L"The debugger stops where C++ and Delphi exceptions are thrown, also if the program handles them", {IDM_DEBUG_EXCEPTIONS}},
        {&kClaude, Kind::Action, L'\xE8D7', L"API key", L"For the commands in Edit > Claude; Windows keeps it encrypted",
         {IDM_CLAUDE_KEY}},
        {nullptr, Kind::Choice, L'\xE99A', L"Model", L"The better one costs more, see the prices of Anthropic",
         {IDM_CLAUDE_MODEL_FIRST, IDM_CLAUDE_MODEL_FIRST + 1, IDM_CLAUDE_MODEL_LAST}},
        {nullptr, Kind::Toggle, L'\xE70F', L"Continue while typing",
         L"Claude Haiku suggests code when you pause, which sends the code around the caret; otherwise only with Ctrl+Enter",
         {IDM_CLAUDE_CONTINUE_AUTO}},
        {nullptr, Kind::Toggle, L'\xE70F', L"Suggest changes while typing",
         L"Claude Haiku suggests the next change after each of yours, which sends the code around it; otherwise only with Ctrl+Shift+Enter",
         {IDM_CLAUDE_EDIT_AUTO}},
        {&kAbout, Kind::Action, L'\xE72C', L"Check for updates", L"Asks GitHub for the latest release",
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

/// In lower case.
std::vector<std::wstring> SplitWords(const std::wstring& text)
{
    std::vector<std::wstring> words;
    std::wistringstream stream(ToLower(text));
    for (std::wstring word; stream >> word;) {
        words.push_back(word);
    }
    return words;
}

bool ContainsAll(const std::wstring& text, const std::vector<std::wstring>& words)
{
    const std::wstring lower = ToLower(text);
    return std::ranges::all_of(words, [&lower](const std::wstring& word) { return lower.find(word) != std::wstring::npos; });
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

void SettingsPage::Show(HWND owner, Describe describe)
{
    if (!hwnd_) {
        owner_    = owner;
        describe_ = std::move(describe);
        expanded_.assign(Cards().size(), false);
        visible_.assign(Cards().size(), true);
        words_.clear();
        filterHadFocus_ = false;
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
        if (!CreateWindowExW(WS_EX_TOOLWINDOW, kClassName, L"Settings", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 0, 0, owner, nullptr, instance,
                             this)) {
            return;
        }
        if (!CreateFilter()) {
            DestroyWindow(hwnd_);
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
        Theme::ApplyToControl(filter_);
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
    SetWindowFont(filter_, font_, TRUE);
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

std::wstring SettingsPage::Description(int card) const
{
    std::wstring text = describe_(CardAt(card).commands.front());
    return text.empty() ? CardAt(card).description : text;
}

// --- Filter ---

bool SettingsPage::CreateFilter()
{
    filter_ = CreateWindowExW(WS_EX_CLIENTEDGE, WC_EDITW, L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0, hwnd_,
                              nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!filter_) {
        return false;
    }
    Edit_SetCueBannerTextFocused(filter_, L"Search settings (Ctrl+F)", TRUE);
    SetWindowSubclass(filter_, FilterProc, 0, reinterpret_cast<DWORD_PTR>(this));
    AddClearButton(filter_);
    Theme::ApplyToControl(filter_);
    if (font_) { // of the last time; Place() creates them only for another DPI
        SetWindowFont(filter_, font_, FALSE);
    }
    return true;
}

LRESULT CALLBACK SettingsPage::FilterProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<SettingsPage*>(data);
    switch (msg) {
    case WM_KEYDOWN:
        if (self.OnFilterKey(wParam)) {
            return 0;
        }
        break;
    case WM_CHAR:
        if (wParam == VK_RETURN || wParam == VK_TAB || wParam == VK_ESCAPE) { // done above; the control would beep
            return 0;
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, FilterProc, id);
        self.filter_ = nullptr;
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

bool SettingsPage::OnFilterKey(WPARAM key)
{
    switch (key) {
    case VK_ESCAPE:
        if (GetWindowTextLengthW(filter_) > 0) {
            SetWindowTextW(filter_, L"");
        } else {
            PostMessageW(hwnd_, WM_CLOSE, 0, 0); // not while the field handles the key
        }
        return true;
    case VK_TAB:
        SetFocus(hwnd_);
        if (GetKeyState(VK_SHIFT) < 0) {
            focus_ = 0;
            Invalidate();
        } else {
            FocusNext(0, 1);
        }
        return true;
    case VK_RETURN:
    case VK_DOWN:
        if (!headings_.empty()) { // otherwise there is only the back button
            SetFocus(hwnd_);
            FocusNext(Find(Part::Card, FirstCard()) - 1, 1); // not to the list on the left
        }
        return true;
    case VK_PRIOR:
    case VK_NEXT:
        return OnKey(key);
    default:
        return false;
    }
}

void SettingsPage::FocusFilter()
{
    focus_ = -1;
    SetFocus(filter_);
    Edit_SetSel(filter_, 0, -1);
    Invalidate();
}

bool SettingsPage::HandleFindKey(const MSG& message)
{
    if (!hwnd_ || message.message != WM_KEYDOWN || message.wParam != L'F' ||
        (message.hwnd != hwnd_ && message.hwnd != filter_) || GetKeyState(VK_CONTROL) >= 0 ||
        GetKeyState(VK_SHIFT) < 0 || GetKeyState(VK_MENU) < 0) {
        return false;
    }
    FocusFilter();
    return true;
}

/// Shows the cards with all words. One that has a word only in its options is unfolded.
void SettingsPage::ApplyFilter()
{
    if (words_.empty()) {
        unfiltered_ = expanded_;
    }
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(filter_)) + 1, L'\0');
    text.resize(static_cast<size_t>(GetWindowTextW(filter_, text.data(), static_cast<int>(text.size()))));
    words_    = SplitWords(text);
    expanded_ = unfiltered_;

    std::wstring section;
    for (size_t i = 0; i < Cards().size(); ++i) {
        const Card& card = Cards()[i];
        if (card.section) {
            section = card.section->title;
        }
        // A line end is in no word, so that none matches across two texts.
        std::wstring texts = section + L'\n' + card.title + L'\n' + Description(static_cast<int>(i));
        visible_[i] = ContainsAll(texts, words_);
        if (!visible_[i] && (card.kind == Kind::Choice || card.kind == Kind::Toggles)) {
            for (const UINT command : card.commands) {
                texts += L'\n' + Label(command);
            }
            if (ContainsAll(texts, words_)) {
                visible_[i]  = true;
                expanded_[i] = true;
            }
        }
    }
    focus_   = -1;
    pressed_ = -1;
    scroll_  = 0;
    Layout();
}

// --- Layout ---

void SettingsPage::Layout()
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int back  = (Scale(kHeaderHeight) - Scale(kBackSize)) / 2;
    const bool list = client.right >= Scale(kListMinWidth);
    const int start = list ? back + Scale(kListWidth) : 0; // of the part with the cards
    const int width = std::clamp<int>(client.right - start - 2 * Scale(kMargin), 0, Scale(kMaxWidth));
    const int left  = start + std::max<int>(Scale(kMargin), (client.right - start - width) / 2);

    headings_.clear();
    hits_.clear();
    hits_.push_back({Part::Back, -1, -1, {back, back, back + Scale(kBackSize), back + Scale(kBackSize)}});

    const int filterLeft = std::max(back + Scale(kBackSize) + Scale(kSpacing) + Scale(kTitleWidth),
                                    left + width - Scale(kFilterWidth));
    MoveWindow(filter_, filterLeft, (Scale(kHeaderHeight) - Scale(kFilterHeight)) / 2,
               std::max(0, left + width - filterLeft), Scale(kFilterHeight), TRUE);

    const Section* section = nullptr; // whose heading is still to come
    if (list) { // before the cards, in the order of the keyboard
        int top = Scale(kHeaderHeight);
        int count = 0;
        for (size_t i = 0; i < Cards().size(); ++i) {
            section = Cards()[i].section ? Cards()[i].section : section;
            if (visible_[i] && section) {
                hits_.push_back({Part::Section, -1, count++, {back, top, back + Scale(kListWidth), top + Scale(kListItem)}});
                top += Scale(kListItem);
                section = nullptr;
            }
        }
        section = nullptr;
    }

    int y = 0;
    for (int i = 0; i < static_cast<int>(Cards().size()); ++i) {
        const Card& card = CardAt(i);
        if (card.section) {
            section = card.section;
        }
        if (!visible_[static_cast<size_t>(i)]) {
            continue;
        }
        if (section) {
            headings_.push_back({section->title, section->glyph, {left, y, left + width, y + Scale(kGroupHeight)}});
            y += Scale(kGroupHeight);
            section = nullptr;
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
    if (Scrolls(hits_[static_cast<size_t>(hit)])) {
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
        if (PtInRect(&rect, point) && (!Scrolls(hit) || PtInRect(&area, point))) {
            return Enabled(hit) ? i : -1;
        }
    }
    return -1;
}

/// Of those that the filter leaves, or -1.
int SettingsPage::FirstCard() const
{
    const auto first = std::ranges::find(visible_, true);
    return first == visible_.end() ? -1 : static_cast<int>(first - visible_.begin());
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
    if (!Scrolls(hit)) {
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
    // The section at the top. Near the end, where the last ones do not reach the top, the line that counts moves down to
    // the bottom, so that each of them gets its turn.
    const RECT area  = ScrollArea();
    const int height = area.bottom - area.top;
    const int range  = MaxScroll();
    const int span   = std::min(height, range);
    const int down   = span > 0 ? MulDiv(height, std::max(0, scroll_ - (range - span)), span) : 0;
    section_ = 0;
    for (int i = 1; i < static_cast<int>(headings_.size()); ++i) {
        if (headings_[static_cast<size_t>(i)].rect.top <= scroll_ + down + Scale(kGroupHeight)) {
            section_ = i;
        }
    }
    Invalidate();
}

void SettingsPage::ScrollIntoView(int hit)
{
    if (hit < 0 || !Scrolls(hits_[static_cast<size_t>(hit)])) {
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

/// The filter is between the back button and the cards.
void SettingsPage::MoveFocus(int step)
{
    if (step > 0 && focus_ == 0) {
        FocusFilter();
        return;
    }
    const int previous = focus_;
    FocusNext(focus_, step);
    if (step < 0 && previous > 0 && focus_ == 0) {
        FocusFilter();
    }
}

/// @param from  Index into hits_; -1 to start at one of the ends.
void SettingsPage::FocusNext(int from, int step)
{
    const int count = static_cast<int>(hits_.size());
    int next = from < 0 ? (step > 0 ? 0 : count - 1) : (from + step + count) % count;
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
    if (hit.part == Part::Section) {
        SetScroll(headings_[static_cast<size_t>(hit.option)].rect.top);
        section_ = hit.option; // also if the page ends before it reaches the top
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

void SettingsPage::DrawMarked(HDC dc, const std::wstring& text, const RECT& area, HFONT font, COLORREF color,
                              UINT format) const
{
    std::vector<bool> marked(text.size() + 1, false); // the last one ends the last mark
    const std::wstring lower = ToLower(text);
    for (const std::wstring& word : words_) {
        for (size_t at = lower.find(word); at != std::wstring::npos; at = lower.find(word, at + 1)) {
            std::fill_n(marked.begin() + static_cast<std::ptrdiff_t>(at), word.size(), true);
        }
    }
    const int state = SaveDC(dc);
    SelectObject(dc, font);
    const auto extent = [dc](const std::wstring& part) {
        SIZE size{};
        GetTextExtentPoint32W(dc, part.c_str(), static_cast<int>(part.size()), &size);
        return size;
    };
    const SIZE whole = extent(text);
    // A text that is too long ends with an ellipsis, which is not marked.
    const LONG end = area.left + whole.cx <= area.right ? area.right : area.right - extent(L"...").cx;
    const LONG top = format & DT_BOTTOM    ? area.bottom - whole.cy
                     : format & DT_VCENTER ? (area.top + area.bottom - whole.cy) / 2
                                           : area.top;
    for (size_t i = 0; i < text.size(); ++i) {
        if (!marked[i]) {
            continue;
        }
        const size_t first = i;
        while (marked[i]) {
            ++i;
        }
        const RECT mark{area.left + extent(text.substr(0, first)).cx, top,
                        std::min(end, area.left + extent(text.substr(0, i)).cx), top + whole.cy};
        if (mark.left >= mark.right) {
            break;
        }
        const int outside = SaveDC(dc);
        IntersectClipRect(dc, mark.left, mark.top, mark.right, mark.bottom);
        FillRect(dc, &mark, Theme::Brush(Theme::Colors().findMatch));
        DrawLine(dc, text, area, font, RGB(0, 0, 0), format);
        RestoreDC(dc, outside);
        ExcludeClipRect(dc, mark.left, mark.top, mark.right, mark.bottom);
    }
    DrawLine(dc, text, area, font, color, format);
    RestoreDC(dc, state);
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

    for (int i = 0; i < static_cast<int>(hits_.size()); ++i) {
        if (hits_[static_cast<size_t>(i)].part == Part::Section) {
            PaintSection(dc, i);
        }
    }

    const int state = SaveDC(dc);
    IntersectClipRect(dc, area.left, area.top, area.right, area.bottom);
    for (const Heading& heading : headings_) {
        RECT rect = heading.rect;
        OffsetRect(&rect, 0, area.top - scroll_);
        rect.left += Scale(2);
        rect.bottom -= Scale(8);
        DrawMarked(dc, heading.text, rect, groupFont_, colors.faceText, DT_BOTTOM);
    }
    for (int i = 0; i < static_cast<int>(Cards().size()); ++i) {
        if (visible_[static_cast<size_t>(i)]) {
            PaintCard(dc, i);
        }
    }
    if (headings_.empty()) {
        DrawLine(dc, L"No settings found", {area.left, area.top, area.right, area.top + Scale(kCardHeight)}, font_,
                 colors.grayText, DT_CENTER | DT_VCENTER);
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

/// An entry of the list on the left. The one that the page shows has a bar, as in the settings of Windows.
void SettingsPage::PaintSection(HDC dc, int index)
{
    const Palette& colors  = Theme::Colors();
    const int section      = hits_[static_cast<size_t>(index)].option;
    const Heading& heading = headings_[static_cast<size_t>(section)];
    RECT rect = HitRect(index);
    InflateRect(&rect, 0, -Scale(2));
    if (index == focus_) {
        FillRounded(dc, rect, Scale(kRadius), colors.faceText);
        InflateRect(&rect, -1, -1);
    }
    if (const bool shown = section == section_; shown || index == hot_ || index == pressed_ || index == focus_) {
        FillRounded(dc, rect, Scale(kRadius), index == pressed_ ? colors.facePressed : colors.faceHot);
        if (shown) {
            const int middle = (rect.top + rect.bottom) / 2;
            FillRounded(dc, {rect.left, middle - Scale(8), rect.left + Scale(3), middle + Scale(8)}, Scale(2), colors.accent);
        }
    }
    DrawLine(dc, {heading.glyph}, {rect.left, rect.top, rect.left + Scale(kListItem), rect.bottom}, iconFont_, colors.faceText,
             DT_CENTER | DT_VCENTER);
    DrawMarked(dc, heading.text, {rect.left + Scale(kListItem) + Scale(4), rect.top, rect.right - Scale(4), rect.bottom}, font_,
               colors.faceText, DT_VCENTER);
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
    DrawMarked(dc, card.title, {left, top.top, right, split}, font_, text, DT_BOTTOM);
    DrawMarked(dc, Description(index), {left, split, right, top.bottom}, smallFont_, colors.grayText, DT_TOP);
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
    DrawMarked(dc, Label(command), label, font_, enabled ? colors.faceText : colors.grayText, DT_VCENTER);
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
            SetFocus(filterHadFocus_ ? filter_ : hwnd_);
        } else {
            filterHadFocus_ = GetFocus() == filter_;
            if (reinterpret_cast<HWND>(lParam) != owner_) {
                SendMessageW(owner_, WM_NCACTIVATE, FALSE, 0);
            }
        }
        return 0;
    case WM_COMMAND:
        if (lParam && reinterpret_cast<HWND>(lParam) == filter_) {
            if (HIWORD(wParam) == EN_CHANGE) {
                ApplyFilter();
            } else if (HIWORD(wParam) == EN_SETFOCUS) {
                focus_ = -1;
                Invalidate();
            }
        }
        return 0;
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case WM_CHAR: // typing on the page starts a search or changes it
        if ((wParam > VK_SPACE && wParam != 0x7F) || wParam == VK_BACK) { // 0x7F is Ctrl+Backspace
            SetFocus(filter_);
            const int end = GetWindowTextLengthW(filter_);
            Edit_SetSel(filter_, end, end);
            SendMessageW(filter_, WM_CHAR, wParam, lParam);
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
        SetFocus(hwnd_);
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
        if (GetWindowTextLengthW(filter_) > 0) {
            if (key == VK_ESCAPE) { // Backspace goes on as WM_CHAR and deletes in the field
                SetWindowTextW(filter_, L"");
            }
            return true;
        }
        [[fallthrough]];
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
