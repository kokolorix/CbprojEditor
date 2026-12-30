#include "FindBar.h"

#include <commctrl.h>

#include <algorithm>

#include "ClearButton.h"
#include "Theme.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorFindBar";

// Sizes at 96 DPI
constexpr int kPadding        = 4; // around the row
constexpr int kGap            = 2; // between the buttons
constexpr int kMinEditWidth   = 80; // with all buttons
constexpr int kMinStatusWidth = 40;

} // namespace

bool FindBar::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

bool FindBar::Create(HWND parent, int id, Owner& owner, const wchar_t* filterTip)
{
    owner_     = &owner;
    filterTip_ = filterTip;
    return CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, nullptr, WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           this) != nullptr;
}

LRESULT CALLBACK FindBar::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<FindBar*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<FindBar*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT FindBar::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_CREATE:
        return CreateControls() ? 0 : -1;
    case WM_SIZE:
        Layout();
        return 0;
    case WM_SETFOCUS:
        SetFocus(edit_);
        return 0;
    case WM_COMMAND:
        OnCommand(LOWORD(wParam), HIWORD(wParam));
        return 0;
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        const Palette& colors = Theme::Colors();
        const bool problem = problem_ && reinterpret_cast<HWND>(lParam) == status_;
        SetTextColor(reinterpret_cast<HDC>(wParam), problem ? colors.error : colors.faceText);
        SetBkColor(reinterpret_cast<HDC>(wParam), colors.face);
        return reinterpret_cast<LRESULT>(Theme::Brush(colors.face));
    }
    case WM_ERASEBKGND: {
        RECT client{};
        GetClientRect(hwnd_, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client, Theme::Brush(Theme::Colors().face));
        return TRUE;
    }
    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

bool FindBar::CreateControls()
{
    const auto control = [this](const wchar_t* className, const wchar_t* text, DWORD style, int id, DWORD exStyle = 0) {
        return CreateWindowExW(exStyle, className, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, hwnd_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    };
    edit_ = control(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, kEdit, WS_EX_CLIENTEDGE);
    tips_ = CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT,
                            CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hwnd_, nullptr, GetModuleHandleW(nullptr),
                            nullptr);
    if (!edit_ || !tips_) {
        return false;
    }
    SendMessageW(edit_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Find"));
    SetWindowSubclass(edit_, EditProc, 0, reinterpret_cast<DWORD_PTR>(this));
    AddClearButton(edit_);
    SendMessageW(tips_, TTM_SETMAXTIPWIDTH, 0, 400);

    constexpr DWORD option = WS_TABSTOP | BS_AUTOCHECKBOX | BS_PUSHLIKE;
    constexpr DWORD button = WS_TABSTOP | BS_PUSHBUTTON;
    const struct {
        int id;
        DWORD style;
        const wchar_t* text;
        const wchar_t* tip;
    } buttons[]{
        {kMatchCase, option, L"Aa", L"Match case (Alt+C)"},
        {kWholeWord, option, L"W", L"Whole word (Alt+W)"},
        {kRegex, option, L".*", L"Regular expression, ECMAScript syntax (Alt+R)"},
        {kFilterLines, option, L"\u2261",
         filterTip_ ? filterTip_
                    : L"Show only the lines with matches (Alt+L); a double click in the text switches between these and "
                      L"all lines"},
        {kPrevious, button, L"\u25B2", L"Previous match (Shift+Enter, Shift+F3)"},
        {kNext, button, L"\u25BC", L"Next match (Enter, F3)"},
        {kClose, button, L"\u00D7", L"Close (Escape)"},
    };
    for (const auto& [id, style, text, tip] : buttons) {
        if (id == kClose) { // between the others in the Tab order as well
            status_ = control(WC_STATICW, L"", SS_LEFTNOWORDWRAP | SS_CENTERIMAGE | SS_NOPREFIX | SS_ENDELLIPSIS, kStatus);
        }
        const HWND created = control(WC_BUTTONW, text, style, id);
        if (!created) {
            return false;
        }
        TTTOOLINFOW info{};
        info.cbSize   = sizeof(info);
        info.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
        info.hwnd     = hwnd_;
        info.uId      = reinterpret_cast<UINT_PTR>(created);
        info.lpszText = const_cast<LPWSTR>(tip);
        SendMessageW(tips_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
    }
    return status_ != nullptr;
}

LRESULT CALLBACK FindBar::EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<FindBar*>(data);
    switch (msg) {
    case WM_GETDLGCODE:
        // Otherwise IsDialogMessageW takes Enter for a default button. Escape stays with the main window.
        if (const auto* message = reinterpret_cast<const MSG*>(lParam); message && message->wParam == VK_RETURN) {
            return DLGC_WANTMESSAGE;
        }
        break;
    case WM_KEYDOWN:
        if (wParam == VK_RETURN) {
            self.owner_->OnFindNext(GetKeyState(VK_SHIFT) >= 0);
            return 0;
        }
        break;
    case WM_CHAR:
        if (wParam == L'\r') { // done above; the control would beep
            return 0;
        }
        break;
    case WM_SYSKEYDOWN:
        if (self.ToggleOption(wParam)) {
            // Its character would look for a menu and beep.
            MSG character{};
            PeekMessageW(&character, hwnd, WM_SYSCHAR, WM_SYSCHAR, PM_REMOVE);
            return 0;
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, EditProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

bool FindBar::ToggleOption(WPARAM key)
{
    const int id = key == 'C' ? kMatchCase : key == 'W' ? kWholeWord : key == 'R' ? kRegex : key == 'L' ? kFilterLines : 0;
    if (!id) {
        return false;
    }
    CheckDlgButton(hwnd_, id, Checked(id) ? BST_UNCHECKED : BST_CHECKED);
    owner_->OnQueryChanged();
    return true;
}

void FindBar::OnCommand(int id, int code)
{
    switch (id) {
    case kEdit:
        if (code == EN_CHANGE) {
            owner_->OnQueryChanged();
        }
        break;
    case kMatchCase:
    case kWholeWord:
    case kRegex:
    case kFilterLines:
        owner_->OnQueryChanged();
        SetFocus(edit_);
        break;
    case kPrevious:
    case kNext:
        owner_->OnFindNext(id == kNext);
        SetFocus(edit_);
        break;
    case kClose:
        owner_->OnCloseFind();
        break;
    default:
        break;
    }
}

std::wstring FindBar::Text() const
{
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(edit_)) + 1, L'\0');
    text.resize(static_cast<size_t>(GetWindowTextW(edit_, text.data(), static_cast<int>(text.size()))));
    return text;
}

void FindBar::SetStatus(const std::wstring& text, bool problem)
{
    problem_ = problem;
    SetWindowTextW(status_, text.c_str());
    Layout();
}

void FindBar::Focus() const
{
    SetFocus(edit_);
    SendMessageW(edit_, EM_SETSEL, 0, -1);
}

void FindBar::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    for (int id = kEdit; id <= kClose; ++id) {
        SendDlgItemMessageW(hwnd_, id, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    Layout();
}

void FindBar::ApplyTheme()
{
    for (int id = kEdit; id <= kClose; ++id) {
        Theme::ApplyToControl(GetDlgItem(hwnd_, id));
    }
    Theme::ApplyToControl(tips_);
    InvalidateRect(hwnd_, nullptr, TRUE);
}

int FindBar::RowHeight() const
{
    TEXTMETRICW metrics{};
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    return metrics.tmHeight + Scale(8);
}

int FindBar::Height() const
{
    return RowHeight() + 2 * Scale(kPadding);
}

/// One row: field, options, previous and next, status, close.
int FindBar::StatusWidth() const
{
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(status_)) + 1, L'\0');
    text.resize(static_cast<size_t>(GetWindowTextW(status_, text.data(), static_cast<int>(text.size()))));
    HDC dc = GetDC(status_);
    const auto font        = reinterpret_cast<HGDIOBJ>(SendMessageW(status_, WM_GETFONT, 0, 0));
    const HGDIOBJ previous = SelectObject(dc, font ? font : GetStockObject(SYSTEM_FONT));
    SIZE size{};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
    SelectObject(dc, previous);
    ReleaseDC(status_, dc);
    return size.cx;
}

void FindBar::Layout()
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int width  = client.right;
    const int pad    = Scale(kPadding);
    const int gap    = Scale(kGap);
    const int height = RowHeight(); // the buttons are square

    const auto move = [this, pad, height](int id, int x, int w) {
        MoveWindow(GetDlgItem(hwnd_, id), x, pad, std::max(0, w), height, TRUE);
    };

    // The buttons stay at the right. The status takes what its text needs, but no more than half of
    // the rest, and the field everything else. In a narrow bar previous and next are left out, which
    // have keys, and the status if hardly anything of it would be there.
    const auto rest = [&](int buttons) {
        return width - 2 * pad - buttons * (height + gap) - 5 * gap - height - 2 * gap;
    };
    constexpr int kOptions = kFilterLines - kMatchCase + 1;
    constexpr int kButtons = kNext - kMatchCase + 1;
    const bool steps    = rest(kButtons) >= Scale(kMinEditWidth);
    const int free      = std::max(rest(steps ? kButtons : kOptions), 0);
    const int text      = StatusWidth();
    const int most      = free / 2 >= Scale(kMinStatusWidth) ? free / 2 : 0;
    const int status    = text > 0 ? std::min(text + 4 * gap, most) : 0;
    for (const int id : {kPrevious, kNext}) {
        ShowWindow(GetDlgItem(hwnd_, id), steps ? SW_SHOWNA : SW_HIDE);
    }
    const int editWidth = free - status;

    int x = pad;
    move(kEdit, x, editWidth);
    x += editWidth;
    move(kStatus, x + 2 * gap, status - 2 * gap);
    x += status + 2 * gap;
    for (int id = kMatchCase; id <= (steps ? kNext : kFilterLines); ++id) {
        move(id, x, height);
        x += height + gap + (id == kFilterLines ? 3 * gap : 0);
    }
    move(kClose, std::max(x, width - pad - height), height);
}
