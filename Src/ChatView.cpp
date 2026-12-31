#include "ChatView.h"

#include <shellapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <format>
#include <string_view>
#include <utility>

#include <WebView2.h>

#include "ChatText.h"
#include "Theme.h"

#pragma comment(lib, "version.lib") // for the loader of WebView2

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kClassName[]   = L"CbprojEditorChat";
constexpr wchar_t kRuntimePage[] = L"https://developer.microsoft.com/microsoft-edge/webview2/#download";
constexpr UINT_PTR kInsertTimer  = 1;
constexpr UINT kInsertInterval   = 400; // ms
constexpr int kMostTries         = 75;  // see WM_TIMER; the page makes its input field some time after it is loaded
constexpr UINT kEndedMessage     = WM_APP + 1; // the browser has ended

/// For an event or an answer of WebView2. All of them are called in the thread of the window.
template <typename Interface, typename Function, typename... Args>
class Handler final : public Interface {
public:
    explicit Handler(Function function) : function_(std::move(function)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override
    {
        if (!object) {
            return E_POINTER;
        }
        if (id != __uuidof(IUnknown) && id != __uuidof(Interface)) {
            *object = nullptr;
            return E_NOINTERFACE;
        }
        *object = static_cast<Interface*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++count_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG count = --count_;
        if (count == 0) {
            delete this;
        }
        return count;
    }
    HRESULT STDMETHODCALLTYPE Invoke(Args... args) override
    {
        function_(args...);
        return S_OK;
    }

private:
    ~Handler() = default;

    std::atomic<ULONG> count_{0};
    Function function_;
};

/// @param method  Only tells the types of the arguments.
template <typename Interface, typename Function, typename... Args>
ComPtr<Interface> MakeHandler(Function function, HRESULT (STDMETHODCALLTYPE Interface::*)(Args...))
{
    return new Handler<Interface, Function, Args...>(std::move(function));
}

template <typename Interface, typename Function>
ComPtr<Interface> Respond(Function function)
{
    return MakeHandler<Interface>(std::move(function), &Interface::Invoke);
}

/// Of a string that WebView2 has allocated.
template <typename Getter>
std::wstring TextFrom(const Getter& get)
{
    PWSTR text = nullptr;
    std::wstring result;
    if (SUCCEEDED(get(&text)) && text) {
        result = text;
    }
    CoTaskMemFree(text);
    return result;
}

/// The scheme, the host and the port of an address, such as "https://claude.ai"; empty if it has none.
std::wstring OriginOf(std::wstring_view url)
{
    const size_t scheme = url.find(L"://");
    if (scheme == std::wstring_view::npos) {
        return {};
    }
    std::wstring origin(url.substr(0, url.find_first_of(L"/?#\\", scheme + 3)));
    CharLowerBuffW(origin.data(), static_cast<DWORD>(origin.size()));
    return origin;
}

/// Whether a window that the page opens is for signing in. Such a window has to stay connected with the page.
bool IsSignIn(const std::wstring& url)
{
    constexpr std::array<std::wstring_view, 4> kOrigins{L"https://accounts.google.com", L"https://appleid.apple.com",
                                                        L"https://login.microsoftonline.com", L"https://login.live.com"};
    return url.starts_with(L"about:blank") || std::ranges::any_of(kOrigins, [&url](std::wstring_view origin) {
               return url.starts_with(origin) && (url.size() == origin.size() || url[origin.size()] == L'/');
           });
}

} // namespace

// Not in the header, where the types of WebView2 are not known.
ChatView::ChatView()  = default;
ChatView::~ChatView() = default;

bool ChatView::Register(HINSTANCE instance)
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

bool ChatView::Create(HWND parent, int id, std::wstring url, std::filesystem::path folder, Owner& owner)
{
    owner_  = &owner;
    url_    = std::move(url);
    folder_ = std::move(folder);
    return CreateWindowExW(0, kClassName, L"Claude", WS_CHILD | WS_CLIPCHILDREN | WS_TABSTOP, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), this) != nullptr;
}

bool ChatView::HasFocus() const
{
    const HWND focus = GetFocus();
    return focus && (focus == hwnd_ || IsChild(hwnd_, focus));
}

void ChatView::Show(bool show)
{
    shown_ = show;
    ShowWindow(hwnd_, show ? SW_SHOWNA : SW_HIDE);
    if (controller_) {
        controller_->put_IsVisible(show);
    } else if (show && message_.empty()) {
        Start();
    }
}

void ChatView::Move(const RECT& area)
{
    MoveWindow(hwnd_, area.left, area.top, std::max(0L, area.right - area.left), std::max(0L, area.bottom - area.top), TRUE);
    OnParentMoved();
}

void ChatView::OnParentMoved()
{
    if (controller_) {
        controller_->NotifyParentWindowPositionChanged();
    }
}

void ChatView::SetFont(HFONT font, UINT dpi)
{
    font_ = font;
    dpi_  = dpi;
    InvalidateRect(hwnd_, nullptr, TRUE);
}

/// The page follows if its own setting is that of the system.
void ChatView::ApplyTheme()
{
    InvalidateRect(hwnd_, nullptr, TRUE);
    if (ComPtr<ICoreWebView2Controller2> controller; controller_ && SUCCEEDED(controller_.As(&controller))) {
        const COLORREF back = Theme::Colors().window; // until the page is there
        controller->put_DefaultBackgroundColor({255, GetRValue(back), GetGValue(back), GetBValue(back)});
    }
    ComPtr<ICoreWebView2_13> page;
    ComPtr<ICoreWebView2Profile> profile;
    if (page_ && SUCCEEDED(page_.As(&page)) && SUCCEEDED(page->get_Profile(&profile))) {
        profile->put_PreferredColorScheme(Theme::IsDark() ? COREWEBVIEW2_PREFERRED_COLOR_SCHEME_DARK
                                                          : COREWEBVIEW2_PREFERRED_COLOR_SCHEME_LIGHT);
    }
}

// --- The browser ---

void ChatView::Start()
{
    if (starting_ || controller_) {
        return;
    }
    starting_ = true;
    missing_  = false;
    message_  = L"Loading...";
    InvalidateRect(hwnd_, nullptr, TRUE);
    const HRESULT result = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, folder_.c_str(), nullptr,
        Respond<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [this, run = ++run_](HRESULT error, ICoreWebView2Environment* environment) {
                if (run == run_) {
                    OnEnvironment(error, environment);
                }
            })
            .Get());
    if (FAILED(result) && starting_) {
        Fail(result);
    }
}

void ChatView::OnEnvironment(HRESULT result, ICoreWebView2Environment* environment)
{
    if (SUCCEEDED(result) && environment) {
        result = environment->CreateCoreWebView2Controller(
            hwnd_, Respond<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                       [this, run = run_](HRESULT error, ICoreWebView2Controller* controller) {
                           if (run == run_) {
                               OnController(error, controller);
                           } else if (controller) {
                               controller->Close();
                           }
                       })
                       .Get());
    }
    if (FAILED(result)) {
        Fail(result);
    }
}

void ChatView::OnController(HRESULT result, ICoreWebView2Controller* controller)
{
    if (SUCCEEDED(result) && controller) {
        result = controller->get_CoreWebView2(&page_);
    }
    if (FAILED(result) || !page_) {
        Fail(FAILED(result) ? result : E_FAIL);
        return;
    }
    starting_   = false;
    controller_ = controller;
    message_.clear();
    if (ComPtr<ICoreWebView2Settings> settings; SUCCEEDED(page_->get_Settings(&settings))) {
        settings->put_AreDevToolsEnabled(FALSE);
        settings->put_AreHostObjectsAllowed(FALSE);
        settings->put_IsWebMessageEnabled(FALSE);
    }
    AddHandlers();
    ApplyTheme();
    RECT client{};
    GetClientRect(hwnd_, &client);
    controller_->put_Bounds(client);
    controller_->put_IsVisible(shown_);
    if (GetFocus() == hwnd_) {
        controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }
    page_->Navigate(url_.c_str());
}

void ChatView::AddHandlers()
{
    EventRegistrationToken token{};
    controller_->add_AcceleratorKeyPressed(
        Respond<ICoreWebView2AcceleratorKeyPressedEventHandler>(
            [this](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* args) {
                COREWEBVIEW2_KEY_EVENT_KIND kind{};
                UINT key = 0;
                args->get_KeyEventKind(&kind);
                args->get_VirtualKey(&key);
                if ((kind == COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN || kind == COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN) &&
                    owner_->OnChatKey(key)) {
                    args->put_Handled(TRUE);
                }
            })
            .Get(),
        &token);
    controller_->add_MoveFocusRequested(
        Respond<ICoreWebView2MoveFocusRequestedEventHandler>(
            [this](ICoreWebView2Controller*, ICoreWebView2MoveFocusRequestedEventArgs* args) {
                COREWEBVIEW2_MOVE_FOCUS_REASON reason{};
                args->get_Reason(&reason);
                args->put_Handled(TRUE);
                owner_->OnLeaveChat(reason != COREWEBVIEW2_MOVE_FOCUS_REASON_PREVIOUS);
            })
            .Get(),
        &token);
    page_->add_NavigationStarting(Respond<ICoreWebView2NavigationStartingEventHandler>(
                                      [this](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs*) { loaded_ = false; })
                                      .Get(),
                                  &token);
    page_->add_NavigationCompleted(Respond<ICoreWebView2NavigationCompletedEventHandler>(
                                       [this](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*) {
                                           loaded_ = true;
                                           Insert();
                                       })
                                       .Get(),
                                   &token);
    // Links open in the browser of the user.
    page_->add_NewWindowRequested(
        Respond<ICoreWebView2NewWindowRequestedEventHandler>(
            [this](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) {
                const std::wstring url = TextFrom([args](PWSTR* text) { return args->get_Uri(text); });
                const std::wstring origin = OriginOf(url);
                if (IsSignIn(url) || (!origin.starts_with(L"https://") && !origin.starts_with(L"http://"))) {
                    return;
                }
                args->put_Handled(TRUE);
                BOOL byUser = FALSE;
                if (SUCCEEDED(args->get_IsUserInitiated(&byUser)) && byUser) {
                    ShellExecuteW(GetAncestor(hwnd_, GA_ROOT), L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
            })
            .Get(),
        &token);
    page_->add_ProcessFailed(Respond<ICoreWebView2ProcessFailedEventHandler>(
                                 [this](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args) {
                                     COREWEBVIEW2_PROCESS_FAILED_KIND kind{};
                                     args->get_ProcessFailedKind(&kind);
                                     if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED) {
                                         PostMessageW(hwnd_, kEndedMessage, run_, 0);
                                     }
                                 })
                                 .Get(),
                             &token);
}

/// Shows why there is no page. A click tries again, or leads to what is missing.
void ChatView::Fail(HRESULT result)
{
    Close();
    missing_ = result == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    message_ = missing_ ? L"Claude needs the WebView2 Runtime of Microsoft Edge, which is not installed.\n\n"
                          L"Click here to go to its download page, and then again to load Claude."
                        : std::format(L"Claude cannot be shown (error 0x{:08X}).\n\nClick here to try again.",
                                      static_cast<unsigned>(result));
    InvalidateRect(hwnd_, nullptr, TRUE);
    if (!pending_.empty()) {
        FinishSending(false);
    }
}

void ChatView::Close()
{
    ++run_;
    starting_  = false;
    loaded_    = false;
    inserting_ = false;
    page_.Reset();
    if (const ComPtr<ICoreWebView2Controller> controller = std::exchange(controller_, nullptr)) {
        controller->Close();
    }
}

void ChatView::OnClick()
{
    if (controller_ || starting_) {
        return;
    }
    if (std::exchange(missing_, false)) {
        ShellExecuteW(GetAncestor(hwnd_, GA_ROOT), L"open", kRuntimePage, nullptr, nullptr, SW_SHOWNORMAL);
    } else {
        Start();
    }
}

// --- Sending ---

void ChatView::Send(const std::string& text)
{
    pending_ += (pending_.empty() ? "" : "\n") + text;
    tries_ = 0;
    if (!controller_ && !starting_) {
        Start();
    }
    if (!pending_.empty()) { // otherwise that has failed
        SetTimer(hwnd_, kInsertTimer, kInsertInterval, nullptr);
        Insert();
    }
}

/// Whether the page is the one that may get a text, and not one that it has led to.
bool ChatView::AtHome() const
{
    const std::wstring source = TextFrom([this](PWSTR* text) { return page_->get_Source(text); });
    return OriginOf(source) == OriginOf(url_);
}

void ChatView::Insert()
{
    if (pending_.empty() || inserting_ || !loaded_ || !page_ || !AtHome()) {
        return;
    }
    inserting_ = true;
    const HRESULT result = page_->ExecuteScript(
        chat::InsertScript(pending_).c_str(),
        Respond<ICoreWebView2ExecuteScriptCompletedHandler>(
            [this, run = run_, size = pending_.size()](HRESULT error, LPCWSTR json) {
                if (run == run_) {
                    OnInserted(SUCCEEDED(error) && json ? json : L"", size);
                }
            })
            .Get());
    if (FAILED(result)) {
        inserting_ = false; // the timer tries again
    }
}

/// @param result  As JSON, see chat::InsertScript().
/// @param size    How much of the pending text that was; more may have come since.
void ChatView::OnInserted(const std::wstring& result, size_t size)
{
    inserting_ = false;
    if (result == L"\"done\"") {
        std::string rest = pending_.substr(std::min(size, pending_.size()));
        pending_.resize(pending_.size() - rest.size());
        FinishSending(true);
        if (!rest.empty()) {
            Send(rest);
        }
    } else if (result == L"\"failed\"") {
        FinishSending(false);
    }
}

void ChatView::FinishSending(bool sent)
{
    KillTimer(hwnd_, kInsertTimer);
    owner_->OnChatSent(sent, std::exchange(pending_, {}));
}

// --- The window ---

LRESULT CALLBACK ChatView::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<ChatView*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<ChatView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT ChatView::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_SIZE:
        if (controller_) {
            controller_->put_Bounds({0, 0, LOWORD(lParam), HIWORD(lParam)});
        }
        return 0;
    case WM_SETFOCUS:
        if (controller_) {
            controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        }
        return 0;
    case WM_TIMER:
        if (wParam == kInsertTimer) {
            tries_ += loaded_ ? 3 : 1; // loading may take longer
            if (tries_ > kMostTries && !inserting_) {
                FinishSending(false);
            } else {
                Insert();
            }
            return 0;
        }
        break;
    case kEndedMessage:
        if (wParam == run_) {
            Close();
            message_ = L"The page with Claude has ended.\n\nClick here to load it again.";
            InvalidateRect(hwnd_, nullptr, TRUE);
            if (!pending_.empty()) {
                FinishSending(false);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        OnClick();
        return 0;
    case WM_ERASEBKGND:
        return TRUE; // see Paint()
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        Paint(BeginPaint(hwnd_, &ps));
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_DESTROY:
        Close();
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

void ChatView::Paint(HDC dc)
{
    RECT area{};
    GetClientRect(hwnd_, &area);
    FillRect(dc, &area, Theme::Brush(Theme::Colors().window));
    if (message_.empty()) {
        return;
    }
    const HGDIOBJ before = SelectObject(dc, font_);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, Theme::Colors().grayText);
    InflateRect(&area, -Scale(16), -Scale(16));
    DrawTextW(dc, message_.c_str(), -1, &area, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, before);
}
