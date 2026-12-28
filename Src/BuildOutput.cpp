#include "BuildOutput.h"

#include <commctrl.h>

#include <algorithm>
#include <cstdlib>

#include "TextFile.h"
#include "Theme.h"

#pragma comment(lib, "comctl32.lib")

namespace {

constexpr int kErrorIndicator = INDICATOR_CONTAINER + 2;

} // namespace

bool BuildOutput::Create(HWND parent, int id)
{
    hwnd_ = CreateWindowExW(0, L"Scintilla", nullptr, WS_CHILD | WS_TABSTOP | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                            reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(parent, GWLP_HINSTANCE)), nullptr);
    if (!hwnd_) {
        return false;
    }
    SetWindowSubclass(hwnd_, SubclassProc, 0, 0);
    sci_ = Sci(hwnd_);
    ConfigureEditor(sci_, pointSize_);
    sci_(SCI_USEPOPUP, SC_POPUP_ALL);
    sci_(SCI_SETUNDOCOLLECTION, 0);
    sci_(SCI_SETEOLMODE, SC_EOL_LF);
    sci_(SCI_SETMARGINWIDTHN, 0, 0);
    sci_(SCI_SETMARGINWIDTHN, 1, 0);
    sci_(SCI_INDICSETSTYLE, kErrorIndicator, INDIC_TEXTFORE);
    return true;
}

LRESULT CALLBACK BuildOutput::SubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR)
{
    if (msg == WM_GETDLGCODE) { // nothing can be typed, so Tab and Escape are for the window
        const auto* key = reinterpret_cast<const MSG*>(lParam);
        const bool enter = key && key->message == WM_KEYDOWN && key->wParam == VK_RETURN;
        return DLGC_WANTARROWS | DLGC_WANTCHARS | (enter ? DLGC_WANTMESSAGE : 0);
    }
    if (msg == WM_KEYDOWN && wParam == VK_RETURN) {
        PostMessageW(GetParent(hwnd), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(hwnd), kGo), reinterpret_cast<LPARAM>(hwnd));
        return 0;
    }
    if (msg == WM_CHAR) {
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, SubclassProc, id);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void BuildOutput::SetFont(HFONT font, UINT dpi)
{
    LOGFONTW info{};
    if (GetObjectW(font, sizeof(info), &info)) {
        pointSize_ = std::max(8, MulDiv(std::abs(info.lfHeight), 72, static_cast<int>(dpi)));
    }
    // With the first version of per-monitor DPI, Windows tells only the top-level window.
    SendMessageW(hwnd_, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), 0);
    ApplyStyles(sci_, Language::None, pointSize_);
}

void BuildOutput::ApplyTheme()
{
    ApplyStyles(sci_, Language::None, pointSize_);
    sci_(SCI_INDICSETFORE, kErrorIndicator, static_cast<sptr_t>(Theme::Colors().error));
    Theme::ApplyToControl(hwnd_); // the scroll bars
}

void BuildOutput::Move(const RECT& area)
{
    MoveWindow(hwnd_, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top),
               TRUE);
}

void BuildOutput::Clear()
{
    sci_(SCI_SETREADONLY, 0);
    sci_(SCI_CLEARALL);
    sci_(SCI_SETREADONLY, 1);
    sci_(SCI_SETSCROLLWIDTH, 1); // it grows with what is shown
}

void BuildOutput::Append(const std::wstring& text)
{
    const std::string bytes = ToUtf8(text);
    const sptr_t end   = sci_(SCI_GETLENGTH);
    const bool follow  = sci_(SCI_GETCURRENTPOS) == end;
    const sptr_t first = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(end));
    sci_(SCI_SETREADONLY, 0);
    sci_(SCI_APPENDTEXT, bytes.size(), bytes.data());
    sci_(SCI_SETREADONLY, 1);
    MarkErrors(first);
    if (follow) {
        sci_(SCI_DOCUMENTEND);
    }
}

std::wstring BuildOutput::Line(sptr_t line) const
{
    std::string text(static_cast<size_t>(sci_(SCI_LINELENGTH, static_cast<uptr_t>(line))), '\0');
    sci_(SCI_GETLINE, static_cast<uptr_t>(line), text.data());
    return FromUtf8(text);
}

void BuildOutput::MarkErrors(sptr_t first)
{
    sci_(SCI_SETINDICATORCURRENT, kErrorIndicator);
    const sptr_t count = sci_(SCI_GETLINECOUNT);
    for (sptr_t line = first; line < count; ++line) {
        if (IsBuildError(Line(line))) {
            sci_(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line))),
                 sci_(SCI_LINELENGTH, static_cast<uptr_t>(line)));
        }
    }
}

std::optional<BuildOutput::Place> BuildOutput::PlaceAtCaret() const
{
    const sptr_t at = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(sci_(SCI_GETCURRENTPOS)));
    const std::wstring text = Line(at);
    std::optional<BuildMessage> message = ParseBuildMessage(text);
    if (!message) {
        return std::nullopt;
    }
    Place place{std::move(*message), {}};
    const std::wstring_view number = BuildNumber(text); // the projects are built at the same time, so their lines mix
    for (sptr_t line = at - 1; line >= 0 && place.project.empty(); --line) {
        const std::wstring above = Line(line);
        if (BuildNumber(above) == number) {
            place.project = StartedProject(above);
        }
    }
    return place;
}
