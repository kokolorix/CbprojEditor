#pragma once

#include <windows.h>

#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "ToolCommand.h"

/// Runs a script without a window of its own and collects what it writes. It has no input, so "pause" goes on by itself.
class ScriptRun {
public:
    ScriptRun() = default;
    ScriptRun(const ScriptRun&) = delete;
    ScriptRun& operator=(const ScriptRun&) = delete;
    ~ScriptRun() { Stop(); }

    /// Ends one that still runs. Returns the reason if that fails, otherwise an empty string.
    ///
    /// @param message  Is posted to the window whenever there is more to Take().
    std::wstring Start(const tools::Call& call, HWND window, UINT message);
    /// Ends the script and all that it has started.
    void Stop();

    struct News {
        std::string output;            ///< Since the last time, as the script has written it.
        std::optional<DWORD> exitCode; ///< Once, after the end.
    };
    News Take();

private:
    void Read(const std::stop_token& stop, HANDLE process, HANDLE job, HANDLE pipe);
    void Add(News news);

    HWND window_ = nullptr;
    UINT message_ = 0;
    std::mutex mutex_;
    News news_;
    std::jthread thread_; ///< The last one, as it uses the others.
};
