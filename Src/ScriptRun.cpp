#include "ScriptRun.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

#include "TextFile.h"

namespace {

std::wstring DecodeConsole(std::string_view bytes)
{
    const UINT codePage = GetOEMCP();
    const auto size = static_cast<int>(bytes.size());
    std::wstring text(static_cast<size_t>(MultiByteToWideChar(codePage, 0, bytes.data(), size, nullptr, 0)), L'\0');
    MultiByteToWideChar(codePage, 0, bytes.data(), size, text.data(), static_cast<int>(text.size()));
    return text;
}

/// The length of the character in UTF-8 at that place; 0 if there is none.
size_t Utf8Length(std::string_view bytes, size_t at)
{
    const auto first = static_cast<unsigned char>(bytes[at]);
    const size_t length = first < 0x80 ? 1 : first < 0xC2 ? 0 : first < 0xE0 ? 2 : first < 0xF0 ? 3 : first < 0xF5 ? 4 : 0;
    return length > 0 && at + length <= bytes.size() && IsUtf8(bytes.substr(at, length)) ? length : 0;
}

/// UTF-8 if it is that, otherwise the code page of consoles. A line can have both, such as a path from MSBuild before the
/// message of a compiler.
std::wstring Decode(std::string_view bytes)
{
    if (IsUtf8(bytes)) {
        return FromUtf8(bytes);
    }
    CPINFO info{};
    if (!GetCPInfo(GetOEMCP(), &info) || info.MaxCharSize != 1) { // bytes of one character must stay together
        return DecodeConsole(bytes);
    }
    std::wstring text;
    for (size_t at = 0; at < bytes.size();) {
        const size_t length = Utf8Length(bytes, at);
        const std::string_view part = bytes.substr(at, std::max<size_t>(length, 1));
        text += length > 0 ? FromUtf8(part) : DecodeConsole(part);
        at += part.size();
    }
    return text;
}

} // namespace

std::wstring OutputText::Add(const std::string& bytes, bool end)
{
    rest_ += bytes;
    std::wstring text;
    size_t start = 0;
    for (size_t next = 0; (next = rest_.find('\n', start)) != std::string::npos; start = next + 1) {
        text += Decode(rest_.substr(start, next + 1 - start));
    }
    rest_.erase(0, start);
    if (end) {
        text += Decode(rest_);
        rest_.clear();
    }
    std::erase(text, L'\r');
    return text;
}

std::wstring ScriptRun::Start(const tools::Call& call, HWND window, UINT message)
{
    Stop();
    window_  = window;
    message_ = message;
    news_    = {};

    SECURITY_ATTRIBUTES inherited{sizeof(inherited), nullptr, TRUE};
    HANDLE pipe = nullptr;
    STARTUPINFOW startup{};
    startup.cb      = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    if (!CreatePipe(&pipe, &startup.hStdOutput, &inherited, 0)) {
        return L"There is no pipe for the output.";
    }
    SetHandleInformation(pipe, HANDLE_FLAG_INHERIT, 0);
    startup.hStdError = startup.hStdOutput;
    startup.hStdInput = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherited, OPEN_EXISTING, 0, nullptr);

    PROCESS_INFORMATION process{};
    std::wstring error = tools::StartConsole(call, CREATE_NO_WINDOW | CREATE_SUSPENDED, startup, process);
    CloseHandle(startup.hStdOutput);
    CloseHandle(startup.hStdInput);
    if (!error.empty()) {
        CloseHandle(pipe);
        return error;
    }
    const HANDLE job = CreateJobObjectW(nullptr, nullptr); // so that Stop() reaches what the script starts
    AssignProcessToJobObject(job, process.hProcess);
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);
    thread_ = std::jthread([this, job, pipe, handle = process.hProcess](const std::stop_token& stop) {
        Read(stop, handle, job, pipe);
        CloseHandle(pipe);
        CloseHandle(handle);
        CloseHandle(job);
    });
    return {};
}

void ScriptRun::Stop()
{
    if (thread_.joinable()) {
        thread_.request_stop();
        thread_.join();
    }
}

ScriptRun::News ScriptRun::Take()
{
    const std::lock_guard lock(mutex_);
    return std::exchange(news_, {});
}

/// The end of the script counts, not that of the pipe: a program that it has started may keep that open.
void ScriptRun::Read(const std::stop_token& stop, HANDLE process, HANDLE job, HANDLE pipe)
{
    constexpr DWORD kPause = 30; // ms
    bool ended = false;
    for (;;) {
        std::array<char, 8192> buffer{};
        DWORD available = 0;
        DWORD read = 0;
        if (PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr) && available > 0 &&
            ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr) && read > 0) {
            Add({std::string(buffer.data(), read), std::nullopt});
        } else if (ended) {
            break;
        } else {
            ended = WaitForSingleObject(process, kPause) == WAIT_OBJECT_0; // then once more for the rest
        }
        if (stop.stop_requested()) {
            TerminateJobObject(job, 1);
            WaitForSingleObject(process, 1000);
            break;
        }
    }
    DWORD exitCode = 0;
    GetExitCodeProcess(process, &exitCode);
    Add({{}, exitCode});
}

void ScriptRun::Add(News news)
{
    {
        const std::lock_guard lock(mutex_);
        news_.output += news.output;
        news_.exitCode = news.exitCode;
    }
    PostMessageW(window_, message_, 0, 0);
}
