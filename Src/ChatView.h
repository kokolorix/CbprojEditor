#pragma once

#include <windows.h>
#include <wrl/client.h>

#include <filesystem>
#include <string>

struct ICoreWebView2;
struct ICoreWebView2Controller;
struct ICoreWebView2Environment;

/// The page with Claude: the web page claude.ai in the WebView2 of Microsoft Edge, where the user signs in with their own
/// account. It has its own cookies, apart from those of Edge. The page is loaded when it is shown for the first time.
///
/// It gets nothing from the open files but what Send() puts into its input field, and never sends that by itself.
class ChatView {
public:
    class Owner {
    public:
        /// A key was pressed in the page. Returns true if it is one of the main window, which runs its command later.
        virtual bool OnChatKey(UINT key) = 0;
        /// Tab has left the page.
        virtual void OnLeaveChat(bool forward) = 0;
        /// The text could be put into the input field, or not, such as before the user has signed in.
        virtual void OnChatSent(bool sent, const std::string& text) = 0;

    protected:
        ~Owner() = default;
    };

    ChatView();
    ~ChatView();
    ChatView(const ChatView&) = delete;
    ChatView& operator=(const ChatView&) = delete;

    static bool Register(HINSTANCE instance);
    /// Hidden at first.
    ///
    /// @param url     The page, of which only the origin gets a text.
    /// @param folder  For the cookies and the cache.
    bool Create(HWND parent, int id, std::wstring url, std::filesystem::path folder, Owner& owner);
    HWND Handle() const { return hwnd_; }
    /// The focus is in a window of another process then.
    bool HasFocus() const;

    void Show(bool show);
    void Move(const RECT& area);
    /// The menus and lists of the page would stay behind otherwise.
    void OnParentMoved();
    void SetFont(HFONT font, UINT dpi);
    void ApplyTheme();

    /// Adds a text in UTF-8 to the input field, as soon as the page is there. OnChatSent() tells the result.
    void Send(const std::string& text);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void Start();
    void OnEnvironment(HRESULT result, ICoreWebView2Environment* environment);
    void OnController(HRESULT result, ICoreWebView2Controller* controller);
    void AddHandlers();
    void Fail(HRESULT result);
    void Close();
    void Insert();
    void OnInserted(const std::wstring& result, size_t size);
    void FinishSending(bool sent);
    bool AtHome() const;
    void Paint(HDC dc);
    void OnClick();
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    Owner* owner_ = nullptr;
    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr; ///< Belongs to the window that the page is in.
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    std::wstring url_;
    std::filesystem::path folder_;

    Microsoft::WRL::ComPtr<ICoreWebView2Controller> controller_;
    Microsoft::WRL::ComPtr<ICoreWebView2> page_;
    unsigned run_ = 0;       ///< Counts the starts; an answer to an earlier one is ignored.
    bool shown_ = false;
    bool starting_ = false;
    bool missing_ = false;   ///< There is no WebView2 Runtime.
    std::wstring message_;   ///< In place of the page.

    std::string pending_;    ///< Still to be inserted.
    bool loaded_ = false;
    bool inserting_ = false; ///< The script runs.
    int tries_ = 0;
};
