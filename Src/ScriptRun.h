#pragma once

#include <windows.h>

#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "ToolCommand.h"

/// Turns the output of a console into text. It does so by lines, as each program may have its own encoding.
class OutputText {
public:
    /// The lines that are complete now, with "\n" at their ends.
    ///
    /// @param end  Nothing comes after it, so the last line is complete as well.
    std::wstring Add(const std::string& bytes, bool end);
    void Clear() { rest_.clear(); }

private:
    std::string rest_; ///< A line that is not complete yet.
};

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
