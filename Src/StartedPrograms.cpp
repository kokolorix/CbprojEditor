#include "StartedPrograms.h"

#include <shellapi.h>

#include <array>
#include <cwchar>
#include <format>
#include <string_view>
#include <utility>

#pragma comment(lib, "shell32.lib")

namespace {

/// ms. Later it is a new attempt: the user may have gone on working with the program after its question about changes.
constexpr ULONGLONG kAskedFor = 30'000;
constexpr const wchar_t* kBreakOption = L"--send-break";
constexpr DWORD kNoConsole  = 2; // what the helper returns if nothing was sent; Ctrl+Break itself gives another code
constexpr DWORD kHelperTime = 2000; // ms

/// Posts WM_CLOSE to the main windows of a process. As in Process.CloseMainWindow() of .NET these are the visible ones
/// without an owner. One that is disabled waits for a dialog and cannot be closed. The window of a classic console counts
/// as one of its program.
bool CloseWindows(DWORD process)
{
    struct Search {
        DWORD process;
        bool found = false;
    } search{process};
    EnumWindows(
        [](HWND window, LPARAM parameter) -> BOOL {
            auto& wanted = *reinterpret_cast<Search*>(parameter);
            DWORD owner  = 0;
            GetWindowThreadProcessId(window, &owner);
            if (owner == wanted.process && IsWindowVisible(window) && IsWindowEnabled(window) && !GetWindow(window, GW_OWNER) &&
                PostMessageW(window, WM_CLOSE, 0, 0)) {
                wanted.found = true;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&search));
    return search.found;
}

/// For a console program without a window of its own, as in Windows Terminal. The console sends Ctrl+Break to all of its
/// processes, also to the one that asks for it, and that ends them. So another process does it, see RunHelper().
bool SendBreak(DWORD process)
{
    std::array<wchar_t, 32768> path{};
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0 || length == path.size()) {
        return false;
    }
    std::wstring line = std::format(L"\"{}\" {} {}", path.data(), kBreakOption, process);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION helper{};
    if (!CreateProcessW(path.data(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &helper)) {
        return false;
    }
    DWORD result = kNoConsole;
    if (WaitForSingleObject(helper.hProcess, kHelperTime) == WAIT_OBJECT_0) {
        GetExitCodeProcess(helper.hProcess, &result);
    } else {
        TerminateProcess(helper.hProcess, kNoConsole);
    }
    CloseHandle(helper.hThread);
    CloseHandle(helper.hProcess);
    return result != kNoConsole;
}

std::wstring ErrorText(DWORD error)
{
    std::array<wchar_t, 512> text{};
    const DWORD length = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0,
                                        text.data(), static_cast<DWORD>(text.size()), nullptr);
    return length > 0 ? std::wstring(text.data(), length) : std::format(L"Error {}", error);
}

} // namespace

std::optional<int> StartedPrograms::RunHelper()
{
    int count = 0;
    wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!arguments) {
        return std::nullopt;
    }
    std::optional<DWORD> process;
    if (count == 3 && std::wstring_view(arguments[1]) == kBreakOption) {
        process = static_cast<DWORD>(wcstoul(arguments[2], nullptr, 10));
    }
    LocalFree(arguments);
    if (!process) {
        return std::nullopt;
    }
    return AttachConsole(*process) && GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, 0) ? 0 : static_cast<int>(kNoConsole);
}

void StartedPrograms::Add(std::wstring name, HANDLE process)
{
    if (process) {
        programs_.push_back({std::move(name), std::unique_ptr<void, Closer>(process)});
    }
}

std::vector<std::wstring> StartedPrograms::TakeEnded()
{
    std::vector<std::wstring> names;
    std::erase_if(programs_, [&names](const Program& program) {
        if (WaitForSingleObject(program.process.get(), 0) != WAIT_OBJECT_0) {
            return false;
        }
        names.push_back(program.name);
        return true;
    });
    return names;
}

StartedPrograms::Result StartedPrograms::End()
{
    TakeEnded();
    Result result;
    for (Program& program : programs_) {
        const HANDLE process = program.process.get();
        if (WasAsked(program)) {
            if (GetTickCount64() - program.asked < GetDoubleClickTime()) {
                continue; // a double click is not a second attempt
            }
            if (TerminateProcess(process, 1)) {
                result.forced.push_back(program.name);
            } else if (const DWORD error = GetLastError(); WaitForSingleObject(process, 0) != WAIT_OBJECT_0) {
                result.error = program.name + L"\n\n" + ErrorText(error);
            }
            continue;
        }
        const DWORD id   = GetProcessId(process);
        const bool asked = id != 0 && (CloseWindows(id) || SendBreak(id));
        program.asked    = GetTickCount64();
        (asked ? result.asked : result.silent).push_back(program.name);
    }
    return result;
}

bool StartedPrograms::WasAsked(const Program& program)
{
    return program.asked != 0 && GetTickCount64() - program.asked < kAskedFor;
}

std::vector<std::wstring> StartedPrograms::Names(bool asked) const
{
    std::vector<std::wstring> names;
    for (const Program& program : programs_) {
        if (!asked || WasAsked(program)) {
            names.push_back(program.name);
        }
    }
    return names;
}
