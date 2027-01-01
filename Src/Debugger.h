#pragma once

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "ToolCommand.h"
#include "Visualizers.h"

namespace debug {

struct Breakpoint {
    std::wstring file;
    size_t line = 0; ///< From 1.
    bool operator==(const Breakpoint&) const = default;
};

struct Frame {
    std::wstring function;
    std::wstring module;
    std::wstring file; ///< As the compiler has named it; empty without debug information.
    size_t line = 0;   ///< From 1.
    bool external = false; ///< Without source, or that of C++Builder.
};

struct Thread {
    unsigned long id = 0; ///< Of Windows.
    std::wstring name;    ///< Empty if it has none.
};

struct Variable {
    size_t id = 0;       ///< For Debugger::Expand(), as long as the program does not go on.
    std::wstring name;
    std::wstring value;
    std::wstring type;
    bool expandable = false;
    bool watch = false;  ///< An expression of the user.
    bool calls = false;  ///< Its content is only known after a call in the program, which the user has to want.
};

// What Debugger tells

/// The program is stopped, or another frame was selected.
struct Paused {
    std::wstring reason;      ///< Empty after a step or for another frame.
    bool exception = false;
    bool moved = true;        ///< The program has run since the last time.
    std::vector<Thread> threads;
    size_t thread = 0;
    std::vector<Frame> frames; ///< Of that thread, the innermost first.
    size_t frame = 0;
    std::vector<Variable> variables;
    unsigned generation = 0;  ///< For Expand().
};
struct Running {};
struct Children {
    unsigned generation = 0;
    size_t parent = 0;
    std::vector<Variable> variables;
};
/// The calls of all threads, for Debugger::ReadStacks().
struct Stacks {
    std::vector<std::vector<Frame>> frames; ///< In the order of Paused::threads.
};
/// What the program or the debugger has to say.
struct Output {
    std::wstring text;
};
/// Which breakpoints are at some code now.
struct Bound {
    std::vector<Breakpoint> breakpoints;
};
struct Ended {
    std::wstring error; ///< Why it could not be started or debugged; otherwise empty.
    DWORD exitCode = 0;
    bool stopped = false; ///< By Stop().
};
using Event = std::variant<Paused, Running, Children, Stacks, Output, Bound, Ended>;

enum class Step { Over, Into, Out };

/// Runs one program under the debug engine of Windows (dbgeng.dll), which reads the .pdb files that the compiler for Win64x
/// writes. That works in a thread of its own; all functions here return at once, unless they say something else.
class Debugger {
public:
    Debugger();
    ~Debugger();
    Debugger(const Debugger&) = delete;
    Debugger& operator=(const Debugger&) = delete;

    /// @param message  Is posted to the window when Take() has something.
    /// @param stopAtExceptions  Also at those of C++ and Delphi that the program may handle.
    void Start(HWND window, UINT message, const tools::Call& call, std::vector<Breakpoint> breakpoints, bool stopAtExceptions);
    std::vector<Event> Take();

    /// From Start() until Ended was taken.
    bool Active() const { return active_; }
    /// As the last event said.
    bool Stopped() const { return stopped_; }

    void Continue();
    void Pause();
    void Go(Step step);
    void RunTo(const Breakpoint& place);
    /// Ends the program by force.
    void Stop();
    /// Likewise, and waits until that is done.
    void Close();

    void SetBreakpoints(std::vector<Breakpoint> breakpoints);
    void StopAtExceptions(bool stop);
    void SetWatches(std::vector<std::wstring> expressions);
    /// For the next Start(). The first one that fits counts; those that are built in come after them.
    void SetVisualizers(std::vector<Visualizer> visualizers) { visualizers_ = std::move(visualizers); }
    /// @param thread  Index into Paused::threads.
    /// @param frame   Without one, the first that has source.
    void Select(size_t thread, std::optional<size_t> frame);
    /// Stacks is the answer, if the program is stopped.
    void ReadStacks();
    void Expand(unsigned generation, size_t variable);
    /// Waits for the answer, but only for a short time. Nothing if the expression has no value.
    std::optional<Variable> Evaluate(const std::wstring& expression);

private:
    class Session;
    using Command = std::function<void(Session&)>;
    void Send(Command command);

    std::shared_ptr<Session> session_;
    std::thread thread_;
    bool active_  = false;
    bool stopped_ = false;
    std::vector<std::wstring> watches_;
    std::vector<Visualizer> visualizers_;
};

} // namespace debug
