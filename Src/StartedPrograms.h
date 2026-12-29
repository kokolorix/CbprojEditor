#pragma once

#include <windows.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

/// The programs that the user has started with Run and that are still running, and how to end them.
///
/// It keeps their handles, so another process never counts as one of them, neither one of the same file nor one that gets
/// the ID later. What they have started themselves does not belong to them.
class StartedPrograms {
public:
    /// To be called first of all: End() starts this program once more to reach a console. Then it returns the exit code
    /// for that process, which has nothing else to do.
    static std::optional<int> RunHelper();

    /// Takes over the handle; nullptr if Windows gave none.
    void Add(std::wstring name, HANDLE process);

    /// Forgets those that have ended and returns their names.
    std::vector<std::wstring> TakeEnded();

    std::vector<std::wstring> Running() const { return Names(false); }
    /// Those that End() would end by force now.
    std::vector<std::wstring> Asked() const { return Names(true); }

    struct Result {
        std::vector<std::wstring> asked;  ///< To close themselves.
        std::vector<std::wstring> silent; ///< Likewise, but there was nothing to ask, such as a window.
        std::vector<std::wstring> forced;
        std::wstring error;               ///< Of the last one that cannot be ended by force.
    };
    /// Asks each program to close, as the cross of its window does. One that was asked a short time ago and still runs is
    /// ended by force. It does not wait for the end.
    Result End();

private:
    struct Closer {
        void operator()(HANDLE handle) const { CloseHandle(handle); }
    };
    struct Program {
        std::wstring name;
        std::unique_ptr<void, Closer> process;
        ULONGLONG asked = 0; ///< When; 0 if it was not.
    };
    static bool WasAsked(const Program& program);
    std::vector<std::wstring> Names(bool asked) const;

    std::vector<Program> programs_;
};
