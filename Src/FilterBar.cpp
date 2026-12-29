#include "FilterBar.h"

#include <commctrl.h>

#include <algorithm>

#include "Theme.h"

namespace {

constexpr wchar_t kClassName[] = L"CbprojEditorFilterBar";
constexpr UINT_PTR kApplyTimer = 1;
constexpr UINT kApplyDelay     = 250; // ms after the last key

// Sizes at 96 DPI
constexpr int kPadding = 4; // around the row
constexpr int kGap     = 2; // between the controls

} // namespace

bool FilterBar::Register(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
}

bool FilterBar::Create(HWND parent, int id, Owner& owner)
{
    owner_ = &owner;
    return CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, nullptr, WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 0,
                           0, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           this) != nullptr;
}

LRESULT CALLBACK FilterBar::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<FilterBar*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<FilterBar*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT FilterBar::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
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
    case WM_TIMER:
        Apply();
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

bool FilterBar::CreateControls()
{
    const auto control = [this](const wchar_t* className, const wchar_t* text, DWORD style, int id, DWORD exStyle = 0) {
        return CreateWindowExW(exStyle, className, text, WS_CHILD | style, 0, 0, 0, 0, hwnd_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    };
    edit_ = control(WC_EDITW, L"", WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, kEdit, WS_EX_CLIENTEDGE);
    const HWND clear   = control(WC_BUTTONW, L"\u00D7", WS_TABSTOP | BS_PUSHBUTTON, kClear);
    const HWND options = control(WC_BUTTONW, L"\u25BE", WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, kOptions);
    status_ = control(WC_STATICW, L"", SS_LEFTNOWORDWRAP | SS_CENTERIMAGE | SS_NOPREFIX | SS_ENDELLIPSIS, kStatus);
    tips_ = CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT,
                            CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hwnd_, nullptr, GetModuleHandleW(nullptr),
                            nullptr);
    if (!edit_ || !clear || !options || !status_ || !tips_) {
        return false;
    }
    SendMessageW(edit_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Search projects (Ctrl+Shift+P)"));
    SetWindowSubclass(edit_, EditProc, 0, reinterpret_cast<DWORD_PTR>(this));
    SendMessageW(tips_, TTM_SETMAXTIPWIDTH, 0, 400);
    const struct {
        HWND control;
        const wchar_t* text;
    } tips[]{
        {edit_, L"Shows only the projects and files whose name contains this. * stands for any characters, ? for one, "
                L"and ; separates several patterns (*.dfm; Main*)."},
        {clear, L"Clear (Escape)"},
        {options, L"Search options"},
    };
    for (const auto& [target, text] : tips) {
        TTTOOLINFOW info{};
        info.cbSize   = sizeof(info);
        info.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
        info.hwnd     = hwnd_;
        info.uId      = reinterpret_cast<UINT_PTR>(target);
        info.lpszText = const_cast<LPWSTR>(text);
        SendMessageW(tips_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
    }
    return true;
}

LRESULT CALLBACK FilterBar::EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<FilterBar*>(data);
    switch (msg) {
    case WM_GETDLGCODE:
        // Otherwise IsDialogMessageW takes Enter for a default button. Escape stays with the main window.
        if (const auto* message = reinterpret_cast<const MSG*>(lParam); message && message->wParam == VK_RETURN) {
            return DLGC_WANTMESSAGE;
        }
        break;
    case WM_KEYDOWN:
        if (wParam == VK_RETURN || wParam == VK_DOWN) {
            self.Apply();
            if (wParam == VK_DOWN) {
                self.owner_->OnLeaveFilter();
            }
            return 0;
        }
        break;
    case WM_CHAR:
        if (wParam == L'\r') { // done above; the control would beep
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

void FilterBar::OnCommand(int id, int code)
{
    switch (id) {
    case kEdit:
        if (code == EN_CHANGE) {
            ShowWindow(GetDlgItem(hwnd_, kClear), GetWindowTextLengthW(edit_) > 0 ? SW_SHOWNA : SW_HIDE);
            Layout();
            SetTimer(hwnd_, kApplyTimer, kApplyDelay, nullptr);
        }
        break;
    case kClear:
        SetFocus(edit_); // before the button disappears
        Clear();
        break;
    case kOptions:
        ShowOptions();
        break;
    default:
        break;
    }
}

/// Does nothing if the last change is applied already.
void FilterBar::Apply()
{
    if (KillTimer(hwnd_, kApplyTimer)) {
        owner_->OnFilterChanged();
    }
}

bool FilterBar::Clear()
{
    if (GetWindowTextLengthW(edit_) == 0) {
        return false;
    }
    SetWindowTextW(edit_, L"");
    Apply();
    return true;
}

void FilterBar::SetOptions(bool contents, bool references)
{
    contents_   = contents;
    references_ = references;
}

void FilterBar::Set(const std::wstring& text, bool contents, bool references)
{
    SetOptions(contents, references);
    SetWindowTextW(edit_, text.c_str());
    KillTimer(hwnd_, kApplyTimer);
    owner_->OnFilterChanged();
}

void FilterBar::ShowOptions()
{
    enum : UINT { kContents = 1, kReferences, kSave };
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (contents_ ? MF_CHECKED : 0u), kContents, L"Search within file &contents");
    AppendMenuW(menu, MF_STRING | (references_ ? MF_CHECKED : 0u), kReferences, L"Search within &Requires");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (Text().empty() ? MF_GRAYED : MF_ENABLED), kSave, L"&Save This Search...");
    RECT button{};
    GetWindowRect(GetDlgItem(hwnd_, kOptions), &button);
    const auto command = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_NONOTIFY,
                                                          button.right, button.bottom, 0, hwnd_, nullptr));
    DestroyMenu(menu);
    if (command == kSave) {
        owner_->OnSaveSearch();
        return;
    }
    if (command == kContents) {
        contents_ = !contents_;
    } else if (command == kReferences) {
        references_ = !references_;
    }
    if (command) {
        KillTimer(hwnd_, kApplyTimer);
        owner_->OnFilterChanged();
        SetFocus(edit_);
    }
}

std::wstring FilterBar::Text() const
{
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(edit_)) + 1, L'\0');
    text.resize(static_cast<size_t>(GetWindowTextW(edit_, text.data(), static_cast<int>(text.size()))));
    const size_t first = text.find_first_not_of(L' ');
    return first == std::wstring::npos ? std::wstring() : text.substr(first, text.find_last_not_of(L' ') - first + 1);
}

void FilterBar::SetStatus(const std::wstring& text, bool problem)
{
    problem_   = problem;
    hasStatus_ = !text.empty();
    SetWindowTextW(status_, text.c_str());
    ShowWindow(status_, hasStatus_ ? SW_SHOWNA : SW_HIDE);
}

void FilterBar::Focus() const
{
    SetFocus(edit_);
    SendMessageW(edit_, EM_SETSEL, 0, -1);
}

void FilterBar::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    for (int id = kEdit; id <= kStatus; ++id) {
        SendDlgItemMessageW(hwnd_, id, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    Layout();
}

void FilterBar::ApplyTheme()
{
    for (int id = kEdit; id <= kStatus; ++id) {
        Theme::ApplyToControl(GetDlgItem(hwnd_, id));
    }
    Theme::ApplyToControl(tips_);
    InvalidateRect(hwnd_, nullptr, TRUE);
}

int FilterBar::TextHeight() const
{
    TEXTMETRICW metrics{};
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ previous = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    ReleaseDC(hwnd_, dc);
    return metrics.tmHeight;
}

int FilterBar::Height() const
{
    return RowHeight() + 2 * Scale(kPadding) + (hasStatus_ ? TextHeight() + Scale(kPadding) : 0);
}

/// Field, clear and options in one row, the status below.
void FilterBar::Layout()
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int pad    = Scale(kPadding);
    const int gap    = Scale(kGap);
    const int height = RowHeight(); // the buttons are square
    const auto move = [this](int id, int x, int y, int w, int h) {
        MoveWindow(GetDlgItem(hwnd_, id), x, y, std::max(0, w), h, TRUE);
    };
    int right = client.right - pad - height;
    move(kOptions, right, pad, height, height);
    if (GetWindowTextLengthW(edit_) > 0) {
        right -= gap + height;
        move(kClear, right, pad, height, height);
    }
    move(kEdit, pad, pad, right - gap - pad, height);
    move(kStatus, pad, 2 * pad + height, client.right - 2 * pad, TextHeight());
}
