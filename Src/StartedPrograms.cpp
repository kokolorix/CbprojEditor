#include "StartedPrograms.h"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace {

/// ms. Later it is a new attempt: the user may have gone on working with the program after its question about changes.
constexpr ULONGLONG kAskedFor = 30'000;
constexpr DWORD kConsolePause = 1000; // ms, until the console has passed on Ctrl+Break

/// Posts WM_CLOSE to the main windows of a process. As in Process.CloseMainWindow() of .NET these are the visible ones
/// without an owner. One that is disabled waits for a
/// dialog and cannot be closed. The window of a classic console counts as one of its program.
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

HANDLE breakSeen = nullptr;

/// The console sends Ctrl+Break to this process as well, which would end it.
BOOL WINAPI IgnoreBreak(DWORD)
{
    SetEvent(breakSeen);
    return TRUE;
}

/// For a console program without a window of its own, as in Windows Terminal. Does nothing for a program without a console.
bool SendBreak(DWORD process)
{
    if (!breakSeen) {
        breakSeen = CreateEventW(nullptr, FALSE, FALSE, nullptr); // kept, as the handler runs in another thread
    }
    constexpr std::array kStandard{STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};
    std::array<HANDLE, kStandard.size()> handles{};
    std::ranges::transform(kStandard, handles.begin(), GetStdHandle);
    if (!breakSeen || !AttachConsole(process)) {
        return false;
    }
    ResetEvent(breakSeen);
    const bool sent = SetConsoleCtrlHandler(IgnoreBreak, TRUE) && GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, 0);
    if (sent) {
        WaitForSingleObject(breakSeen, kConsolePause);
    }
    FreeConsole();
    for (size_t i = 0; i < kStandard.size(); ++i) {
        SetStdHandle(kStandard[i], handles[i]);
    }
    return sent;
}

std::wstring ErrorText(DWORD error)
{
    std::array<wchar_t, 512> text{};
    const DWORD length = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0,
                                        text.data(), static_cast<DWORD>(text.size()), nullptr);
    return length > 0 ? std::wstring(text.data(), length) : std::format(L"Error {}", error);
}

} // namespace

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
