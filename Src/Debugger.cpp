#include "Debugger.h"

#include <dbgeng.h>
#include <dbghelp.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cwctype>
#include <filesystem>
#include <format>
#include <future>
#include <iterator>
#include <map>
#include <string_view>
#include <tuple>
#include <utility>

#include "DebugValues.h"
#include "Project.h"
#include "StudioVariables.h"

using Microsoft::WRL::ComPtr;

namespace {

constexpr ULONG kWaitTime = 40; // ms, so that a command for a running program waits no longer
constexpr auto kEndTime   = std::chrono::seconds(5);
constexpr auto kAnswerTime = std::chrono::milliseconds(400);
constexpr ULONG kMaxFrames = 200;
constexpr int kMaxRounds  = 200; // of a step that leads through code without source
constexpr int kMaxJumps   = 8;   // from an import to the function
constexpr ULONG kMaxShift = 30;  // lines from a breakpoint to the next one with code

constexpr auto kCallTime     = std::chrono::seconds(2);     // for the getter of a property
constexpr size_t kMaxItems   = 200; // of a visualizer
constexpr int kMaxVisualDepth = 3;  // of texts in each other

constexpr DWORD kCppException    = 0xE36C6701; // of the runtime of bcc64x; its header is that of the Itanium ABI
constexpr DWORD kGccException    = 0x20474343; // of other runtimes with that ABI
constexpr DWORD kDelphiException = 0x0EEDFADE;

struct ExceptionInfo {
    DWORD code = 0;
    ULONG64 address = 0;
    std::vector<ULONG64> parameters;
    bool first = false; ///< The program may still handle it.
    bool ofStep = false; ///< The user does not see it, but a step has to follow it.
};

bool ContainsNoCase(std::wstring_view text, std::wstring_view part)
{
    return std::ranges::search(text, part, [](wchar_t a, wchar_t b) { return std::towlower(a) == std::towlower(b); }).begin() != text.end();
}

std::wstring ErrorText(HRESULT result)
{
    const DWORD code = HRESULT_FACILITY(result) == FACILITY_WIN32 ? HRESULT_CODE(result) : static_cast<DWORD>(result);
    if (code == ERROR_ELEVATION_REQUIRED) {
        return L"The program needs administrator rights. Start CbprojEditor as administrator to debug it.";
    }
    wchar_t text[512]{};
    DWORD length = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0, text,
                                  ARRAYSIZE(text), nullptr);
    while (length > 0 && std::iswspace(text[length - 1])) {
        text[--length] = L'\0';
    }
    return length > 0 ? std::wstring(text) : std::format(L"Error 0x{:08X}", code);
}

/// Those of this process and the given ones, as CreateProcess wants them.
std::wstring EnvironmentBlock(const std::vector<std::pair<std::wstring, std::wstring>>& own)
{
    studio::Variables variables;
    if (wchar_t* block = GetEnvironmentStringsW()) {
        for (const wchar_t* entry = block; *entry; entry += wcslen(entry) + 1) {
            const std::wstring_view text(entry);
            if (const size_t equal = text.find(L'=', 1); equal != text.npos) { // "=C:=C:\..." begins with one
                variables[std::wstring(text.substr(0, equal))] = text.substr(equal + 1);
            }
        }
        FreeEnvironmentStringsW(block);
    }
    variables[L"_NO_DEBUG_HEAP"] = L"1"; // the heap that Windows uses under a debugger is very slow
    for (const auto& [name, value] : own) {
        if (value.empty()) {
            variables.erase(name);
        } else {
            variables[name] = value;
        }
    }
    std::wstring block;
    for (const auto& [name, value] : variables) {
        block += name + L'=' + value + L'\0';
    }
    return block + L'\0';
}

const wchar_t* ExceptionName(DWORD code)
{
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: return L"Access violation";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return L"Illegal instruction";
    case EXCEPTION_PRIV_INSTRUCTION: return L"Privileged instruction";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return L"Integer division by zero";
    case EXCEPTION_INT_OVERFLOW: return L"Integer overflow";
    case EXCEPTION_STACK_OVERFLOW: return L"Stack overflow";
    case EXCEPTION_FLT_DIVIDE_BY_ZERO: return L"Floating point division by zero";
    case EXCEPTION_FLT_INVALID_OPERATION: return L"Invalid floating point operation";
    case EXCEPTION_FLT_OVERFLOW: return L"Floating point overflow";
    case EXCEPTION_DATATYPE_MISALIGNMENT: return L"Datatype misalignment";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return L"Array bounds exceeded";
    case EXCEPTION_IN_PAGE_ERROR: return L"Page cannot be read";
    case static_cast<DWORD>(0xC0000374): return L"The heap is damaged";
    case static_cast<DWORD>(0xC0000409): return L"The program has ended itself after a fatal error";
    case static_cast<DWORD>(0xE06D7363): return L"C++ exception";
    default: return nullptr;
    }
}

} // namespace

namespace debug {

/// What happens in the thread of the debugger. Everything but the queues is only used there.
class Debugger::Session : public DebugBaseEventCallbacks, public IDebugOutputCallbacksWide {
public:
    Session(HWND window, UINT message, tools::Call call, std::vector<debug::Breakpoint> breakpoints, bool stopAtExceptions,
            std::vector<std::wstring> watches, std::vector<Visualizer> visualizers)
        : window_(window), message_(message), call_(std::move(call)), breakpoints_(std::move(breakpoints)),
          stopAtExceptions_(stopAtExceptions), watches_(std::move(watches)), visualizers_(std::move(visualizers))
    {
        visualizers_.insert(visualizers_.end(), BuiltInVisualizers().begin(), BuiltInVisualizers().end());
    }

    void Run();

    // From the other thread
    void Push(Command command)
    {
        {
            const std::scoped_lock lock(mutex_);
            commands_.push_back(std::move(command));
        }
        wake_.notify_one();
    }
    std::vector<Event> TakeEvents()
    {
        const std::scoped_lock lock(mutex_);
        return std::exchange(events_, {});
    }

    // The commands
    void Continue()
    {
        if (paused_) {
            step_.reset();
            Resume(DEBUG_STATUS_GO, true);
        }
    }
    void RequestPause()
    {
        if (!paused_) {
            pauseWanted_ = true;
        }
    }
    void Go(Step step);
    void RunTo(const debug::Breakpoint& place);
    void Stop();
    void SetBreakpoints(std::vector<debug::Breakpoint> breakpoints)
    {
        breakpoints_ = std::move(breakpoints);
        bindWanted_  = true;
    }
    void StopAtExceptions(bool stop) { stopAtExceptions_ = stop; }
    void SetWatches(std::vector<std::wstring> watches)
    {
        watches_ = std::move(watches);
        if (paused_) {
            ShowFrame({}, false);
        }
    }
    void Select(size_t thread, std::optional<size_t> frame);
    void TellStacks();
    void Expand(unsigned generation, size_t variable);
    std::optional<Variable> Evaluate(const std::wstring& expression);

private:
    // --- IUnknown; the engine does not outlive this object ---
    STDMETHOD_(ULONG, AddRef)(THIS) override { return 1; }
    STDMETHOD_(ULONG, Release)(THIS) override { return 1; }
    STDMETHOD(QueryInterface)(THIS_ REFIID id, PVOID* result) override
    {
        if (IsEqualIID(id, __uuidof(IDebugOutputCallbacksWide))) {
            *result = static_cast<IDebugOutputCallbacksWide*>(this);
            return S_OK;
        }
        return DebugBaseEventCallbacks::QueryInterface(id, result);
    }

    // --- Of the engine, in the middle of WaitForEvent() ---
    STDMETHOD(GetInterestMask)(THIS_ PULONG mask) override
    {
        *mask = DEBUG_EVENT_BREAKPOINT | DEBUG_EVENT_EXCEPTION | DEBUG_EVENT_CREATE_PROCESS | DEBUG_EVENT_EXIT_PROCESS |
                DEBUG_EVENT_LOAD_MODULE | DEBUG_EVENT_UNLOAD_MODULE | DEBUG_EVENT_CREATE_THREAD | DEBUG_EVENT_EXIT_THREAD;
        return S_OK;
    }
    STDMETHOD(Breakpoint)(THIS_ PDEBUG_BREAKPOINT breakpoint) override
    {
        ULONG id = DEBUG_ANY_ID;
        breakpoint->GetId(&id);
        hits_.push_back(id);
        return DEBUG_STATUS_BREAK;
    }
    STDMETHOD(Exception)(THIS_ PEXCEPTION_RECORD64 record, ULONG firstChance) override;
    STDMETHOD(CreateThread)(THIS_ ULONG64, ULONG64, ULONG64) override { return Disturb(); }
    STDMETHOD(ExitThread)(THIS_ ULONG) override { return Disturb(); }
    STDMETHOD(CreateProcess)(THIS_ ULONG64, ULONG64 handle, ULONG64 base, ULONG, PCSTR, PCSTR, ULONG, ULONG, ULONG64, ULONG64,
                             ULONG64) override
    {
        const HANDLE self = GetCurrentProcess();
        DuplicateHandle(self, reinterpret_cast<HANDLE>(handle), self, &process_, 0, FALSE, DUPLICATE_SAME_ACCESS);
        program_ = base;
        Attach();
        AddModule(base);
        return DEBUG_STATUS_NO_CHANGE;
    }
    STDMETHOD(ExitProcess)(THIS_ ULONG code) override
    {
        exited_   = true;
        exitCode_ = code;
        return DEBUG_STATUS_BREAK;
    }
    STDMETHOD(LoadModule)(THIS_ ULONG64, ULONG64 base, ULONG, PCSTR, PCSTR, ULONG, ULONG) override
    {
        AddModule(base);
        return DEBUG_STATUS_NO_CHANGE;
    }
    STDMETHOD(UnloadModule)(THIS_ PCSTR, ULONG64 base) override
    {
        std::erase(modules_, base);
        std::erase_if(set_, [this, base](const auto& entry) {
            if (entry.second.module != base) {
                return false;
            }
            Remove(entry.second.id);
            return true;
        });
        TellBound();
        return DEBUG_STATUS_NO_CHANGE;
    }
    STDMETHOD(Output)(THIS_ ULONG mask, PCWSTR text) override
    {
        if ((mask & DEBUG_OUTPUT_DEBUGGEE) && text && *text) {
            Emit(debug::Output{text});
        }
        return S_OK;
    }

    // --- The course ---
    HRESULT Open();
    bool Launch();
    void Finish(const std::wstring& error);
    void RunCommands(bool wait);
    void OnStopped();
    void Resume(ULONG status, bool tell);
    void Emit(Event event);
    void Attach();

    // --- Steps ---
    struct Stepping {
        Step step = Step::Over;
        ULONG thread = 0;
        ULONG64 stack = 0; ///< Of the frame where it began.
        size_t line = 0;   ///< Likewise.
        ULONG64 place = 0; ///< Likewise.
        bool disturbed = false; ///< An event of another thread has come since the engine began with it.
        int rounds = 0;
        int jumps = 0;
        bool entered = false; ///< It has passed the beginning of the function that it leads into.
    };
    /// A breakpoint for once.
    struct Target {
        std::vector<ULONG> ids;
        std::vector<ULONG> catches; ///< Where the runtime begins to handle an exception.
        ULONG thread = DEBUG_ANY_ID;
        ULONG64 stack = 0;  ///< The least stack pointer, as the function may call itself.
        bool goOn = false;  ///< With the step.
    };
    void StepNow();
    HRESULT Disturb();
    void Land();
    bool ReturnTo(const DEBUG_STACK_FRAME& frame, bool goOn);
    void ClearTarget();
    void GoOnAfterInterrupt();
    void GoOnInThread();
    bool ReturnToBegin();
    void AddCatches();
    void OnCatch();
    std::optional<ULONG64> AfterEntry(ULONG64 place) const;
    static std::pair<std::wstring_view, std::wstring_view> Instruction(std::wstring_view text);
    static bool StoresParameters(std::wstring_view name, std::wstring_view operands);

    // --- Breakpoints ---
    struct Set {
        ULONG id = 0;
        ULONG64 module = 0;
    };
    bool OfWindows(ULONG64 base) const;
    void AddModule(ULONG64 base);
    void Bind();
    void BindIn(ULONG64 module, const debug::Breakpoint& breakpoint);
    std::vector<ULONG64> AddressesOf(ULONG64 module, const debug::Breakpoint& breakpoint) const;
    std::optional<ULONG> AddAt(ULONG64 address);
    void Remove(ULONG id);
    void TellBound();

    // --- What there is to see ---
    std::vector<DEBUG_STACK_FRAME> Stack();
    Frame Describe(const DEBUG_STACK_FRAME& frame, bool innermost) const;
    std::pair<std::wstring, size_t> LineOf(ULONG64 address) const;
    std::wstring ModuleName(ULONG64 address) const;
    void Pause(const std::wstring& reason, bool exception, bool ownCode);
    void ShowFrame(const std::wstring& reason, bool moved, bool exception = false);
    void ReadLocals();
    Variable Add(std::wstring name, Object object);
    std::wstring TextOf(const ExceptionInfo& exception) const;
    std::vector<Variable> ChildrenOf(const Object& object);

    // --- Expressions; with an object, the names are those of its members ---
    std::optional<Object> Find(const std::wstring& name) const;
    std::optional<Object> Parse(std::wstring_view& rest, const Object* context) const;
    std::optional<Object> ParsePrimary(std::wstring_view& rest, const Object* context) const;
    std::optional<Object> ValueOf(const std::wstring& expression, const Object* context) const;

    // --- Visualizers ---
    struct Visual {
        const Visualizer* visualizer = nullptr;
        Object object; ///< As one of the class that it is for.
    };
    std::optional<Visual> VisualOf(const Object& object) const;
    Description DescribeObject(const Object& object, int depth) const;
    std::optional<std::wstring> FillText(const std::wstring& text, const Object& context, int depth) const;
    bool IsMet(const std::wstring& condition, const Object& context) const;
    std::optional<long long> NumberOf(std::wstring text, const Object& context) const;
    std::vector<Member> ItemsOf(const Visual& visual, int depth) const;

    // --- Getters of properties ---
    std::optional<Object> CallGetter(const Object& getter, std::wstring& problem);
    bool WaitForCall(ULONG id);

    const HWND window_;
    const UINT message_;
    const tools::Call call_;

    std::mutex mutex_; ///< For the next two.
    std::vector<Command> commands_;
    std::vector<Event> events_;
    std::condition_variable wake_;

    ComPtr<IDebugClient5> client_;
    ComPtr<IDebugControl4> control_;
    ComPtr<IDebugSymbols3> symbols_;
    ComPtr<IDebugSystemObjects> system_;
    ComPtr<IDebugDataSpaces> memory_;
    ComPtr<IDebugRegisters2> registers_;
    HANDLE process_ = nullptr;
    ULONG64 program_ = 0; ///< Where it lies.
    HANDLE symbolProcess_ = nullptr; ///< For dbghelp.dll.

    std::vector<debug::Breakpoint> breakpoints_;
    std::map<ULONG64, Set> set_;     ///< By address.
    std::vector<std::pair<debug::Breakpoint, ULONG64>> places_; ///< The addresses of each breakpoint.
    std::vector<ULONG64> modules_;   ///< With debug information.
    std::vector<debug::Breakpoint> told_;
    bool stopAtExceptions_ = true;
    std::vector<std::wstring> watches_;
    std::vector<Visualizer> visualizers_;

    // Of the present event
    std::vector<ULONG> hits_;
    std::optional<ExceptionInfo> exception_;
    bool passOn_ = false; ///< The program has to handle the exception that it is stopped at.

    bool paused_       = false;
    bool pauseWanted_  = false;
    bool bindWanted_   = false;
    bool interrupting_ = false;
    bool stopping_     = false;
    bool killed_       = false;
    bool exited_       = false;
    std::optional<ULONG> calling_; ///< The thread that runs a getter for the debugger.
    std::optional<ULONG> canCall_; ///< The thread that has stopped by itself in its code.
    bool started_      = false; ///< The breakpoint of the loader was passed.
    DWORD exitCode_    = 0;
    std::chrono::steady_clock::time_point end_;
    std::optional<Stepping> step_;
    std::optional<Target> target_;

    Values values_;
    std::vector<ULONG> threads_;     ///< Their numbers in the engine.
    std::vector<Thread> threadInfo_;
    size_t thread_ = 0;
    std::vector<DEBUG_STACK_FRAME> frames_;
    size_t frame_ = 0;
    unsigned generation_ = 0;
    std::vector<Object> objects_;    ///< Of the variables that were told, by their ID.
    std::vector<Member> locals_;
};

// --- The course ---

HRESULT Debugger::Session::Open()
{
    // Only when it is needed, and the one of Windows.
    const HMODULE engine = LoadLibraryExW(L"dbgeng.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!engine) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    const auto create = reinterpret_cast<decltype(&DebugCreate)>(reinterpret_cast<void*>(GetProcAddress(engine, "DebugCreate")));
    if (!create) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    HRESULT result = create(__uuidof(IDebugClient5), reinterpret_cast<void**>(client_.GetAddressOf()));
    const auto next = [&result, this](auto& part) {
        if (SUCCEEDED(result)) {
            result = client_.As(&part);
        }
    };
    next(control_);
    next(symbols_);
    next(system_);
    next(memory_);
    next(registers_);
    if (FAILED(result)) {
        return result;
    }
    client_->SetOutputMask(DEBUG_OUTPUT_DEBUGGEE);
    client_->SetOutputCallbacksWide(this);
    client_->SetEventCallbacks(this);
    control_->SetCodeLevel(DEBUG_LEVEL_SOURCE);
    control_->AddEngineOptions(DEBUG_ENGOPT_INITIAL_BREAK); // tells when the program can be interrupted, see started_
    symbols_->AddSymbolOptions(SYMOPT_LOAD_LINES | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
    // Not the servers that an environment variable names; what matters is beside the files.
    symbols_->SetSymbolPathWide(std::filesystem::path(call_.program).parent_path().c_str());
    return S_OK;
}

bool Debugger::Session::Launch()
{
    if (const HRESULT result = Open(); FAILED(result)) {
        Finish(L"The debug engine of Windows cannot be used: " + ErrorText(result));
        return false;
    }
    std::wstring line = L'"' + call_.program + L'"' + (call_.parameters.empty() ? L"" : L" " + call_.parameters);
    const std::wstring environment = EnvironmentBlock(call_.variables);
    DEBUG_CREATE_PROCESS_OPTIONS options{};
    // Not DEBUG_CREATE_PROCESS_NO_DEBUG_HEAP: the engine refuses it together with an environment (E_NOTIMPL).
    options.CreateFlags = DEBUG_ONLY_THIS_PROCESS;
    const HRESULT result = client_->CreateProcessAndAttach2Wide(0, line.data(), &options, sizeof(options),
                                                                call_.folder.empty() ? nullptr : call_.folder.c_str(),
                                                                environment.c_str(), 0, DEBUG_ATTACH_DEFAULT);
    if (FAILED(result)) {
        Finish(ErrorText(result));
        return false;
    }
    return true;
}

void Debugger::Session::Run()
{
    if (!Launch()) {
        return;
    }
    Emit(Running{});
    std::wstring error;
    while (!exited_) {
        RunCommands(paused_);
        if (paused_) {
            continue;
        }
        if (stopping_ && !killed_ && process_) { // it was not there yet when the user wanted to end it
            killed_ = TerminateProcess(process_, 1) != FALSE;
        }
        if (stopping_ && std::chrono::steady_clock::now() > end_) {
            break;
        }
        if ((pauseWanted_ || bindWanted_) && !interrupting_ && !stopping_ && started_) {
            // Not SetInterrupt(): between two calls of WaitForEvent() for a running program it has no effect.
            interrupting_ = DebugBreakProcess(process_) != FALSE;
        }
        const HRESULT result = control_->WaitForEvent(DEBUG_WAIT_DEFAULT, kWaitTime);
        if (result == S_FALSE) { // nothing has happened
            continue;
        }
        if (FAILED(result)) {
            if (!exited_ && !stopping_) {
                error = L"The debugger has lost the program: " + ErrorText(result);
            }
            break;
        }
        if (!exited_) {
            OnStopped();
        }
    }
    Finish(error);
}

void Debugger::Session::Finish(const std::wstring& error)
{
    if (client_) {
        client_->EndSession(exited_ ? DEBUG_END_PASSIVE : DEBUG_END_ACTIVE_TERMINATE);
        client_->SetEventCallbacks(nullptr);
        client_->SetOutputCallbacksWide(nullptr);
    }
    registers_.Reset();
    memory_.Reset();
    system_.Reset();
    symbols_.Reset();
    control_.Reset();
    client_.Reset();
    if (process_) {
        CloseHandle(std::exchange(process_, nullptr));
    }
    Emit(Ended{error, exitCode_, stopping_});
}

void Debugger::Session::RunCommands(bool wait)
{
    std::vector<Command> commands;
    {
        std::unique_lock lock(mutex_);
        if (wait) {
            wake_.wait(lock, [this] { return !commands_.empty(); });
        }
        commands.swap(commands_);
    }
    for (const Command& command : commands) {
        command(*this);
    }
    if (paused_ && bindWanted_) {
        Bind();
    }
}

void Debugger::Session::Emit(Event event)
{
    {
        const std::scoped_lock lock(mutex_);
        events_.push_back(std::move(event));
    }
    PostMessageW(window_, message_, 0, 0);
}

void Debugger::Session::Resume(ULONG status, bool tell)
{
    // An exception that the debugger has seen first still belongs to the program.
    if (status == DEBUG_STATUS_GO && std::exchange(passOn_, false)) {
        status = DEBUG_STATUS_GO_NOT_HANDLED;
    }
    control_->SetExecutionStatus(status);
    if (tell && paused_) {
        Emit(Running{});
    }
    paused_ = false;
}

void Debugger::Session::Stop()
{
    if (stopping_) {
        return;
    }
    stopping_ = true;
    end_      = std::chrono::steady_clock::now() + kEndTime;
    if (process_) {
        killed_ = TerminateProcess(process_, 1) != FALSE;
    }
    if (paused_) {
        step_.reset();
        Resume(DEBUG_STATUS_GO, true);
    }
}

HRESULT Debugger::Session::Exception(PEXCEPTION_RECORD64 record, ULONG firstChance)
{
    ExceptionInfo exception;
    exception.code    = static_cast<DWORD>(record->ExceptionCode);
    exception.address = record->ExceptionAddress;
    exception.first   = firstChance != 0;
    for (DWORD i = 0; i < std::min<DWORD>(record->NumberParameters, EXCEPTION_MAXIMUM_PARAMETERS); ++i) {
        exception.parameters.push_back(record->ExceptionInformation[i]);
    }
    if (calling_) { // the getter or the program may handle it
        if (exception.code != EXCEPTION_BREAKPOINT && exception.first) {
            return DEBUG_STATUS_GO_NOT_HANDLED;
        }
        exception_ = std::move(exception);
        return DEBUG_STATUS_BREAK;
    }
    // The engine passes these on by itself. With a status, it would give up what it is doing for another thread, such as a step.
    const bool ofLanguage = exception.code == kCppException || exception.code == kGccException || exception.code == kDelphiException;
    bool stop = !exception.first;
    switch (exception.code) {
    case EXCEPTION_BREAKPOINT:
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_INT_OVERFLOW:
    case EXCEPTION_STACK_OVERFLOW:
    case static_cast<DWORD>(0xC0000374):
    case static_cast<DWORD>(0xC0000409):
        stop = true;
        break;
    case EXCEPTION_SINGLE_STEP:
        return DEBUG_STATUS_NO_CHANGE;
    case kCppException:
    case kGccException:
    case kDelphiException:
        stop = stop || stopAtExceptions_;
        if (!stop && step_ && !(target_ && !target_->catches.empty())) {
            ULONG thread = DEBUG_ANY_ID;
            system_->GetCurrentThreadId(&thread);
            exception.ofStep = thread == step_->thread;
        }
        break;
    default:
        break;
    }
    if (!stop && !exception.ofStep) {
        Disturb();
        return ofLanguage ? DEBUG_STATUS_NO_CHANGE : DEBUG_STATUS_GO_NOT_HANDLED;
    }
    exception_ = std::move(exception);
    return DEBUG_STATUS_BREAK;
}

/// Decides whether the user gets to see it.
void Debugger::Session::OnStopped()
{
    const std::vector<ULONG> hits = std::exchange(hits_, {});
    const std::optional<ExceptionInfo> exception = std::exchange(exception_, std::nullopt);
    passOn_ = false;
    if (stopping_) {
        Resume(DEBUG_STATUS_GO, false);
        return;
    }
    if (exception && exception->code == EXCEPTION_BREAKPOINT) {
        const bool ofSystem = ModuleName(exception->address) == L"ntdll";
        if (ofSystem && !started_) {
            started_ = true;
            Resume(DEBUG_STATUS_GO, false);
            return;
        }
        if (ofSystem && interrupting_) {
            interrupting_ = false;
            if (bindWanted_) {
                Bind();
            }
            if (pauseWanted_) {
                pauseWanted_ = false;
                step_.reset();
                ClearTarget();
                system_->SetCurrentThreadId(0); // the thread that the engine has made for this shows nothing
                Pause(L"Paused", false, true);
            } else {
                GoOnAfterInterrupt();
            }
            return;
        }
        step_.reset();
        ClearTarget();
        Pause(L"The program has a breakpoint in its code here", false, true);
        return;
    }
    if (exception && exception->ofStep) {
        // The step would get lost, as the program goes on in a catch block, maybe in the same function.
        if (step_) {
            if (!target_) {
                ReturnToBegin();
            }
            AddCatches();
        }
        Resume(DEBUG_STATUS_GO_NOT_HANDLED, false);
        return;
    }
    if (exception) {
        step_.reset();
        ClearTarget();
        passOn_ = true;
        Pause(TextOf(*exception), true, true);
        return;
    }
    started_ = true;
    if (!hits.empty()) {
        const auto ofUser = [this](ULONG id) {
            return std::ranges::any_of(set_, [id](const auto& entry) { return entry.second.id == id; });
        };
        ULONG64 stack = 0;
        ULONG thread  = 0;
        registers_->GetStackOffset(&stack);
        system_->GetCurrentThreadId(&thread);
        const bool reached = target_ && std::ranges::any_of(hits, [this](ULONG id) {
            return std::ranges::find(target_->ids, id) != target_->ids.end();
        }) && (target_->thread == DEBUG_ANY_ID || target_->thread == thread) && stack >= target_->stack;
        ULONG64 place = 0;
        registers_->GetInstructionOffset(&place);
        if (step_ && !target_ && thread == step_->thread && stack == step_->stack && place == step_->place &&
            step_->disturbed) {
            StepNow(); // the event came first, so this is still the breakpoint where the step begins
        } else if (std::ranges::any_of(hits, ofUser)) {
            step_.reset();
            ClearTarget();
            pauseWanted_ = false;
            Pause(L"Breakpoint", false, false);
        } else if (reached) {
            const bool goOn = target_->goOn;
            ClearTarget();
            if (goOn && step_) {
                StepNow();
            } else if (step_) { // out of a function; the caller may have no source, as that of main
                Land();
            } else {
                step_.reset();
                Pause({}, false, false);
            }
        } else if (step_ && target_ && target_->thread == thread && std::ranges::any_of(hits, [this](ULONG id) {
                       return std::ranges::find(target_->catches, id) != target_->catches.end();
                   })) {
            OnCatch();
        } else { // in a deeper call of the same function
            Resume(DEBUG_STATUS_GO, false);
        }
        return;
    }
    if (step_) {
        ULONG thread = DEBUG_ANY_ID;
        system_->GetCurrentThreadId(&thread);
        thread == step_->thread ? Land() : GoOnInThread();
        return;
    }
    Resume(DEBUG_STATUS_GO, false);
}

/// Another thread has stopped the program in the middle of a step, which the engine has given up by that.
void Debugger::Session::GoOnInThread()
{
    system_->SetCurrentThreadId(step_->thread);
    ULONG64 place = 0;
    ULONG64 stack = 0;
    registers_->GetInstructionOffset(&place);
    registers_->GetStackOffset(&stack);
    if (target_ || (stack < step_->stack && ReturnToBegin())) {
        Resume(DEBUG_STATUS_GO, false);
    } else if (stack == step_->stack && LineOf(place).second == step_->line) {
        StepNow();
    } else {
        Land();
    }
}

// --- Steps ---

void Debugger::Session::Go(Step step)
{
    if (!paused_) {
        return;
    }
    system_->SetCurrentThreadId(threads_.empty() ? 0 : threads_[thread_]);
    symbols_->ResetScope();
    frames_ = Stack();
    Stepping next{.step = step};
    system_->GetCurrentThreadId(&next.thread);
    registers_->GetStackOffset(&next.stack);
    next.place = frames_.empty() ? 0 : frames_.front().InstructionOffset;
    next.line  = LineOf(next.place).second;
    step_ = next;
    if (passOn_) { // from an exception, each step leads to where it is handled
        step_->stack = 0;
        ClearTarget();
        AddCatches();
        if (target_) {
            Resume(DEBUG_STATUS_GO, true);
            return;
        }
        step_ = next;
    }
    if (step == Step::Out) {
        if (frames_.size() < 2 || !ReturnTo(frames_[1], false)) {
            step_.reset();
        }
        Resume(DEBUG_STATUS_GO, true);
        return;
    }
    if (LineOf(frames_.empty() ? 0 : frames_.front().InstructionOffset).second == 0 && !passOn_) {
        Emit(Running{});
        paused_ = false;
        Land(); // to the next caller with source
        return;
    }
    Emit(Running{});
    paused_ = false;
    StepNow();
}

void Debugger::Session::StepNow()
{
    step_->disturbed = false;
    passOn_ = false; // for a step, the engine decides that by the kind of the exception
    control_->SetExecutionStatus(step_->step == Step::Into ? DEBUG_STATUS_STEP_INTO : DEBUG_STATUS_STEP_OVER);
}

HRESULT Debugger::Session::Disturb()
{
    if (step_) {
        step_->disturbed = true;
    }
    return DEBUG_STATUS_NO_CHANGE;
}

/// After a step. In code without source it goes on, until there is some again.
void Debugger::Session::Land()
{
    control_->SetCodeLevel(DEBUG_LEVEL_SOURCE);
    ULONG64 place = 0;
    registers_->GetInstructionOffset(&place);
    const bool hasSource = LineOf(place).second > 0;
    if (hasSource && step_->step == Step::Into && !std::exchange(step_->entered, true)) {
        // The parameters have no values yet where the function begins.
        if (const std::optional<ULONG64> address = AfterEntry(place)) {
            if (const std::optional<ULONG> id = AddAt(*address)) {
                target_ = Target{.ids = {*id}, .thread = step_->thread};
                Resume(DEBUG_STATUS_GO, false);
                return;
            }
        }
    }
    if (hasSource || ++step_->rounds > kMaxRounds) {
        step_.reset();
        Pause({}, false, false);
        return;
    }
    // A function of a DLL is called through a jump.
    BYTE code[2]{};
    ULONG read = 0;
    if (step_->step == Step::Into && SUCCEEDED(memory_->ReadVirtual(place, code, sizeof(code), &read)) && read == sizeof(code) &&
        (code[0] == 0xE9 || code[0] == 0xEB || (code[0] == 0xFF && code[1] == 0x25)) && step_->jumps++ < kMaxJumps) {
        control_->SetCodeLevel(DEBUG_LEVEL_ASSEMBLY);
        control_->SetExecutionStatus(DEBUG_STATUS_STEP_INTO);
        return;
    }
    step_->jumps = 0;
    const std::vector<DEBUG_STACK_FRAME> frames = Stack();
    for (size_t i = 1; i < frames.size(); ++i) {
        if (LineOf(frames[i].InstructionOffset - 1).second > 0) {
            if (ReturnTo(frames[i], step_->step != Step::Out)) {
                Resume(DEBUG_STATUS_GO, false);
                return;
            }
            break;
        }
    }
    step_.reset(); // the program runs on, as after the end of an event handler
    Resume(DEBUG_STATUS_GO, false);
}

/// Prepares a stop where a call in this frame returns to.
bool Debugger::Session::ReturnTo(const DEBUG_STACK_FRAME& frame, bool goOn)
{
    ClearTarget();
    const std::optional<ULONG> id = AddAt(frame.InstructionOffset);
    if (!id) {
        return false;
    }
    Target target;
    target.ids   = {*id};
    target.stack = frame.StackOffset;
    target.goOn  = goOn;
    system_->GetCurrentThreadId(&target.thread);
    target_ = std::move(target);
    return true;
}

void Debugger::Session::ClearTarget()
{
    if (const std::optional<Target> target = std::exchange(target_, std::nullopt)) {
        std::ranges::for_each(target->ids, [this](ULONG id) { Remove(id); });
        std::ranges::for_each(target->catches, [this](ULONG id) { Remove(id); });
    }
}

/// The program was only stopped to change breakpoints. A step that was under way has got lost by that.
void Debugger::Session::GoOnAfterInterrupt()
{
    if (step_ && !target_ && !ReturnToBegin()) {
        step_.reset();
    }
    Resume(DEBUG_STATUS_GO, false);
}

/// Prepares a stop where the function returns to in which the step began.
bool Debugger::Session::ReturnToBegin()
{
    system_->SetCurrentThreadId(step_->thread);
    const std::vector<DEBUG_STACK_FRAME> frames = Stack();
    const auto began = std::ranges::find(frames, step_->stack, &DEBUG_STACK_FRAME::StackOffset);
    return began != frames.end() && ReturnTo(*began, true);
}

/// Prepares a stop where the runtime of C++ begins to handle an exception, in addition to the present target.
void Debugger::Session::AddCatches()
{
    std::vector<ULONG> ids;
    ULONG count    = 0;
    ULONG unloaded = 0;
    symbols_->GetNumberModules(&count, &unloaded);
    for (ULONG i = 0; i < count; ++i) {
        ULONG64 base = 0;
        wchar_t name[256]{};
        if (FAILED(symbols_->GetModuleByIndex(i, &base)) || OfWindows(base) ||
            FAILED(symbols_->GetModuleNameStringWide(DEBUG_MODNAME_MODULE, DEBUG_ANY_ID, base, name, ARRAYSIZE(name), nullptr))) {
            continue;
        }
        // dbghelp.dll takes the first underscore off the public names of a program.
        for (const std::wstring_view function : {L"!_cxa_begin_catch", L"!__cxa_begin_catch"}) {
            ULONG64 address = 0;
            if (SUCCEEDED(symbols_->GetOffsetByNameWide((std::wstring(name) + std::wstring(function)).c_str(), &address))) {
                if (const std::optional<ULONG> id = AddAt(address)) {
                    ids.push_back(*id);
                }
                break;
            }
        }
    }
    if (ids.empty()) {
        return;
    }
    if (!target_) {
        target_ = Target{.thread = step_->thread};
    }
    target_->catches = std::move(ids);
}

/// At the beginning of the function that the code of a catch block calls first.
void Debugger::Session::OnCatch()
{
    const std::vector<DEBUG_STACK_FRAME> frames = Stack();
    // One in a deeper call does not matter to the step.
    if (frames.size() > 1 && frames[1].StackOffset >= step_->stack) {
        step_->entered = true;
        if (!ReturnTo(frames[1], false)) {
            step_.reset();
        }
    }
    Resume(DEBUG_STATUS_GO, false);
}

/// Where the parameters of a function have their values, if it begins at the place; otherwise nothing. That is the next place
/// with a line. If there is none, or the calls before it belong to the user, as those of a constructor to the ones of its base
/// class and members, it is where the parameters are stored.
std::optional<ULONG64> Debugger::Session::AfterEntry(ULONG64 place) const
{
    constexpr ULONG64 kMost = 512; // bytes
    const auto inFunction = [this](ULONG64 address) {
        ULONG64 distance = ~0ull;
        return SUCCEEDED(symbols_->GetNameByOffsetWide(address, nullptr, 0, nullptr, &distance)) ? distance : ~0ull;
    };
    if (inFunction(place) != 0) {
        return std::nullopt;
    }
    ULONG64 line = 0; // the next one
    for (ULONG64 i = 1; i < kMost && line == 0; ++i) {
        ULONG number = 0;
        ULONG64 distance = ~0ull;
        if (SUCCEEDED(symbols_->GetLineByOffsetWide(place + i, &number, nullptr, 0, nullptr, &distance)) && distance == 0 &&
            LineOf(place + i).second > 0) {
            line = place + i;
        }
    }
    if (line != 0 && inFunction(line) != line - place) {
        line = 0;
    }
    ULONG64 stored = place;
    bool storing   = true;
    for (ULONG64 address = place; address < place + kMost && (line == 0 ? storing : address < line);) {
        wchar_t text[1024]{};
        ULONG64 next = 0;
        if (FAILED(control_->DisassembleWide(address, 0, text, ARRAYSIZE(text), nullptr, &next)) || next <= address) {
            break;
        }
        const auto [name, operands] = Instruction(text);
        storing = storing && StoresParameters(name, operands);
        if (storing) {
            stored = next;
        } else if (name == L"call" && operands.find(L"chkstk") == operands.npos) { // that one makes room for large variables
            line = 0;
        }
        address = next;
    }
    if (line != 0) {
        return line;
    }
    return stored > place && inFunction(stored) == stored - place ? std::optional(stored) : std::nullopt;
}

/// The name and the operands of what the engine writes as address, bytes, name and operands.
std::pair<std::wstring_view, std::wstring_view> Debugger::Session::Instruction(std::wstring_view text)
{
    constexpr wchar_t kSpace[] = L" \n";
    const auto word = [&text, &kSpace] {
        text.remove_prefix(std::min(text.find_first_not_of(kSpace), text.size()));
        const std::wstring_view result = text.substr(0, text.find_first_of(kSpace));
        text.remove_prefix(result.size());
        return result;
    };
    word();
    word();
    const std::wstring_view name = word();
    text.remove_prefix(std::min(text.find_first_not_of(kSpace), text.size()));
    return {name, text};
}

/// Whether the instruction prepares the stack at the beginning of a function.
bool Debugger::Session::StoresParameters(std::wstring_view name, std::wstring_view operands)
{
    if (name == L"push" || (name == L"sub" && operands.starts_with(L"rsp,")) || (name == L"lea" && operands.starts_with(L"rbp,")) ||
        (name == L"mov" && operands.starts_with(L"rbp,rsp"))) {
        return true;
    }
    const size_t comma = operands.rfind(L',');
    // From a register to the stack. For the compiler, the first load of "this" from there belongs to the beginning too.
    return name.starts_with(L"mov") && comma != operands.npos && comma + 1 < operands.size() &&
           (operands.find(L"[rsp") != operands.npos || operands.find(L"[rbp") != operands.npos) && iswalpha(operands[comma + 1]) != 0;
}

void Debugger::Session::RunTo(const debug::Breakpoint& place)
{
    if (!paused_) {
        return;
    }
    ClearTarget();
    step_.reset();
    Target target;
    for (const ULONG64 module : modules_) {
        for (const ULONG64 address : AddressesOf(module, place)) {
            if (const std::optional<ULONG> id = AddAt(address)) {
                target.ids.push_back(*id);
            }
        }
    }
    if (target.ids.empty()) {
        Emit(debug::Output{std::format(L"There is no code for {} ({})\n", std::filesystem::path(place.file).filename().wstring(),
                                       place.line)});
        return;
    }
    target_ = std::move(target);
    Resume(DEBUG_STATUS_GO, true);
}

// --- Breakpoints ---

void Debugger::Session::Attach()
{
    ULONG64 handle = 0;
    system_->GetCurrentProcessHandle(&handle);
    symbolProcess_ = reinterpret_cast<HANDLE>(handle);
    values_.Attach(symbolProcess_, [this](ULONG64 address, void* buffer, size_t size) -> size_t {
        ULONG read = 0;
        return SUCCEEDED(memory_->ReadVirtual(address, buffer, static_cast<ULONG>(size), &read)) ? read : 0;
    });
}

bool Debugger::Session::OfWindows(ULONG64 base) const
{
    wchar_t path[MAX_PATH * 4]{};
    wchar_t windows[MAX_PATH]{};
    GetWindowsDirectoryW(windows, ARRAYSIZE(windows));
    return SUCCEEDED(symbols_->GetModuleNameStringWide(DEBUG_MODNAME_IMAGE, DEBUG_ANY_ID, base, path, ARRAYSIZE(path), nullptr)) &&
           _wcsnicmp(path, windows, wcslen(windows)) == 0;
}

/// Those of Windows have no source here, and to look for it would only take time.
void Debugger::Session::AddModule(ULONG64 base)
{
    if (OfWindows(base)) {
        return;
    }
    symbols_->GetNameByOffsetWide(base + 0x1000, nullptr, 0, nullptr, nullptr); // loads the symbols
    DEBUG_MODULE_PARAMETERS parameters{};
    if (FAILED(symbols_->GetModuleParameters(1, &base, 0, &parameters)) || parameters.SymbolType != DEBUG_SYMTYPE_PDB) {
        return;
    }
    modules_.push_back(base);
    for (const debug::Breakpoint& breakpoint : breakpoints_) {
        BindIn(base, breakpoint);
    }
    TellBound();
}

std::vector<ULONG64> Debugger::Session::AddressesOf(ULONG64 module, const debug::Breakpoint& breakpoint) const
{
    const HMODULE library = GetModuleHandleW(L"dbghelp.dll"); // the one that the engine uses
    if (!library) {
        return {};
    }
    static const auto enumerateFiles = reinterpret_cast<decltype(&SymEnumSourceFilesW)>(
        reinterpret_cast<void*>(GetProcAddress(library, "SymEnumSourceFilesW")));
    static const auto enumerateLines = reinterpret_cast<decltype(&SymEnumSourceLinesW)>(
        reinterpret_cast<void*>(GetProcAddress(library, "SymEnumSourceLinesW")));
    static const auto findSymbol = reinterpret_cast<decltype(&SymFromAddrW)>(
        reinterpret_cast<void*>(GetProcAddress(library, "SymFromAddrW")));
    if (!enumerateFiles || !enumerateLines || !findSymbol) {
        return {};
    }
    // The file by its full path, otherwise the only one with its name, as the compiler can have seen it elsewhere. One that
    // is there is another file, such as the MainFm.cpp of another project.
    struct Files {
        std::filesystem::path wanted;
        std::wstring exact;
        std::vector<std::wstring> similar;
    } files{breakpoint.file, {}, {}};
    enumerateFiles(symbolProcess_, module, nullptr, [](PSOURCEFILEW file, PVOID data) -> BOOL {
        Files& found = *static_cast<Files*>(data);
        const std::filesystem::path path = std::filesystem::path(file->FileName).lexically_normal();
        if (EqualNoCase(path.native(), found.wanted.lexically_normal().native())) {
            found.exact = file->FileName;
            return FALSE;
        }
        std::error_code error;
        if (EqualNoCase(path.filename().native(), found.wanted.filename().native()) &&
            (!path.is_absolute() || !std::filesystem::exists(path, error) || std::filesystem::equivalent(path, found.wanted, error))) {
            found.similar.push_back(file->FileName);
        }
        return TRUE;
    }, &files);
    const std::wstring name = !files.exact.empty() ? files.exact : files.similar.size() == 1 ? files.similar.front() : L"";
    if (name.empty()) {
        return {};
    }
    struct Lines {
        ULONG wanted;
        ULONG found;
        std::vector<ULONG64> addresses;
    } lines{static_cast<ULONG>(breakpoint.line), static_cast<ULONG>(breakpoint.line) + kMaxShift + 1, {}};
    enumerateLines(symbolProcess_, module, nullptr, name.c_str(), 0, ESLFLAG_FULLPATH, [](PSRCCODEINFOW line, PVOID data) -> BOOL {
        Lines& found = *static_cast<Lines*>(data);
        if (line->LineNumber >= found.wanted && line->LineNumber < found.found) {
            found.found = line->LineNumber;
            found.addresses.clear();
        }
        if (line->LineNumber == found.found) {
            found.addresses.push_back(line->Address);
        }
        return TRUE;
    }, &lines);
    // A line can have several places, such as that of a loop. Only the first one in each function counts.
    std::map<ULONG64, ULONG64> first;
    for (const ULONG64 address : lines.addresses) {
        alignas(SYMBOL_INFOW) BYTE buffer[sizeof(SYMBOL_INFOW) + 2 * MAX_SYM_NAME]{};
        auto* symbol         = reinterpret_cast<SYMBOL_INFOW*>(buffer);
        symbol->SizeOfStruct = sizeof(SYMBOL_INFOW);
        symbol->MaxNameLen   = MAX_SYM_NAME;
        const ULONG64 function = findSymbol(symbolProcess_, address, nullptr, symbol) ? symbol->Address : address;
        const auto [entry, added] = first.try_emplace(function, address);
        entry->second = std::min(entry->second, address);
    }
    std::vector<ULONG64> addresses;
    for (const auto& [function, address] : first) {
        addresses.push_back(AfterEntry(address).value_or(address)); // as a step into the function does
    }
    return addresses;
}

std::optional<ULONG> Debugger::Session::AddAt(ULONG64 address)
{
    IDebugBreakpoint2* breakpoint = nullptr; // belongs to the engine
    ULONG id = 0;
    if (FAILED(control_->AddBreakpoint2(DEBUG_BREAKPOINT_CODE, DEBUG_ANY_ID, &breakpoint))) {
        return std::nullopt;
    }
    if (FAILED(breakpoint->SetOffset(address)) || FAILED(breakpoint->AddFlags(DEBUG_BREAKPOINT_ENABLED)) ||
        FAILED(breakpoint->GetId(&id))) {
        control_->RemoveBreakpoint2(breakpoint);
        return std::nullopt;
    }
    return id;
}

void Debugger::Session::Remove(ULONG id)
{
    IDebugBreakpoint2* breakpoint = nullptr;
    if (SUCCEEDED(control_->GetBreakpointById2(id, &breakpoint))) {
        control_->RemoveBreakpoint2(breakpoint);
    }
}

void Debugger::Session::BindIn(ULONG64 module, const debug::Breakpoint& breakpoint)
{
    for (const ULONG64 address : AddressesOf(module, breakpoint)) {
        if (!set_.contains(address)) {
            const std::optional<ULONG> id = AddAt(address);
            if (!id) {
                continue;
            }
            set_[address] = {*id, module};
        }
        places_.emplace_back(breakpoint, address);
    }
}

/// After a change of the breakpoints.
void Debugger::Session::Bind()
{
    bindWanted_ = false;
    std::map<ULONG64, Set> before = std::exchange(set_, {});
    places_.clear();
    // Those that stay keep their number, as the program may be stopped at one of them.
    for (const debug::Breakpoint& breakpoint : breakpoints_) {
        for (const ULONG64 module : modules_) {
            for (const ULONG64 address : AddressesOf(module, breakpoint)) {
                if (const auto old = before.extract(address)) {
                    set_[address] = old.mapped();
                } else if (!set_.contains(address)) {
                    const std::optional<ULONG> id = AddAt(address);
                    if (!id) {
                        continue;
                    }
                    set_[address] = {*id, module};
                }
                places_.emplace_back(breakpoint, address);
            }
        }
    }
    for (const auto& [address, old] : before) {
        Remove(old.id);
    }
    TellBound();
}

void Debugger::Session::TellBound()
{
    std::vector<debug::Breakpoint> bound;
    for (const debug::Breakpoint& breakpoint : breakpoints_) {
        if (std::ranges::any_of(places_, [&](const auto& place) { return place.first == breakpoint && set_.contains(place.second); })) {
            bound.push_back(breakpoint);
        }
    }
    if (bound != told_) {
        told_ = bound;
        Emit(Bound{std::move(bound)});
    }
}

// --- What there is to see ---

std::vector<DEBUG_STACK_FRAME> Debugger::Session::Stack()
{
    symbols_->ResetScope();
    std::vector<DEBUG_STACK_FRAME> frames(kMaxFrames);
    ULONG filled = 0;
    control_->GetStackTrace(0, 0, 0, frames.data(), kMaxFrames, &filled);
    frames.resize(filled);
    return frames;
}

/// Without a line if the file is not known.
std::pair<std::wstring, size_t> Debugger::Session::LineOf(ULONG64 address) const
{
    constexpr ULONG kNoLine = 0xF00000; // the compiler gives such numbers to code of its own
    ULONG line = 0;
    wchar_t file[1024]{};
    if (address == 0 || FAILED(symbols_->GetLineByOffsetWide(address, &line, file, ARRAYSIZE(file), nullptr, nullptr)) || line >= kNoLine) {
        return {};
    }
    return {file, line};
}

std::wstring Debugger::Session::ModuleName(ULONG64 address) const
{
    ULONG64 base = 0;
    wchar_t name[256]{};
    if (FAILED(symbols_->GetModuleByOffset(address, 0, nullptr, &base)) ||
        FAILED(symbols_->GetModuleNameStringWide(DEBUG_MODNAME_MODULE, DEBUG_ANY_ID, base, name, ARRAYSIZE(name), nullptr))) {
        return {};
    }
    return name;
}

Frame Debugger::Session::Describe(const DEBUG_STACK_FRAME& frame, bool innermost) const
{
    Frame result;
    // The others are where a call returns to, which can be the next line already.
    const ULONG64 address = frame.InstructionOffset - (innermost ? 0 : 1);
    std::tie(result.file, result.line) = LineOf(address);
    wchar_t name[2048]{};
    symbols_->GetNameByOffsetWide(address, name, ARRAYSIZE(name), nullptr, nullptr);
    const std::wstring_view whole(name);
    const size_t mark = whole.find(L'!');
    result.module   = mark == whole.npos ? ModuleName(address) : std::wstring(whole.substr(0, mark));
    result.function = mark == whole.npos ? std::format(L"0x{:x}", frame.InstructionOffset) : FunctionName(std::wstring(whole.substr(mark + 1)));
    result.external = result.line == 0 || ContainsNoCase(result.file, L"\\Embarcadero\\Studio\\");
    return result;
}

std::wstring Debugger::Session::TextOf(const ExceptionInfo& exception) const
{
    const auto parameter = [&exception](size_t i) { return i < exception.parameters.size() ? exception.parameters[i] : 0; };
    std::wstring text;
    if (exception.code == kDelphiException) {
        const std::wstring name    = values_.DelphiClass(parameter(1));
        const std::wstring message = values_.DelphiMessage(parameter(1));
        text = L"Exception " + (name.empty() ? L"of Delphi" : name) + (message.empty() ? L"" : L": " + message);
    } else if (exception.code == kCppException || exception.code == kGccException) {
        const std::wstring name = values_.CppException(parameter(0));
        text = L"C++ exception" + (name.empty() ? L"" : L" " + name);
    } else {
        const wchar_t* name = ExceptionName(exception.code);
        text = name ? name : std::format(L"Exception 0x{:08X}", exception.code);
        if (exception.code == EXCEPTION_ACCESS_VIOLATION) {
            text += std::format(L" {} address 0x{:x}", parameter(0) == 1 ? L"writing to" : parameter(0) == 8 ? L"executing" : L"reading from",
                                parameter(1));
        }
    }
    return text + (exception.first ? L"" : L" (not handled)");
}

/// @param ownCode  Selects the first frame with source instead of the innermost one.
void Debugger::Session::Pause(const std::wstring& reason, bool exception, bool ownCode)
{
    paused_ = true;
    ULONG current = 0;
    ULONG count   = 0;
    system_->GetCurrentThreadId(&current);
    system_->GetNumberThreads(&count);
    canCall_ = ownCode ? std::nullopt : std::optional(current);
    threads_.assign(count, 0);
    std::vector<ULONG> ids(count);
    if (count == 0 || FAILED(system_->GetThreadIdsByIndex(0, count, threads_.data(), ids.data()))) {
        threads_.clear();
        ids.clear();
    }
    threadInfo_.clear();
    thread_ = 0;
    for (size_t i = 0; i < threads_.size(); ++i) {
        Thread info{.id = ids[i]};
        if (const HANDLE handle = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, ids[i])) {
            wchar_t* name = nullptr;
            if (SUCCEEDED(GetThreadDescription(handle, &name))) {
                info.name = name;
                LocalFree(name);
            }
            CloseHandle(handle);
        }
        if (info.name.empty() && threads_[i] == 0) {
            info.name = L"Main thread";
        }
        threadInfo_.push_back(std::move(info));
        if (threads_[i] == current) {
            thread_ = i;
        }
    }
    frames_ = Stack();
    frame_  = 0;
    if (ownCode) {
        for (size_t i = 0; i < frames_.size(); ++i) {
            const auto [file, line] = LineOf(frames_[i].InstructionOffset - (i == 0 ? 0 : 1));
            if (std::error_code error; line > 0 && std::filesystem::is_regular_file(file, error)) {
                frame_ = i;
                break;
            }
        }
    }
    ShowFrame(reason, true, exception);
}

void Debugger::Session::ShowFrame(const std::wstring& reason, bool moved, bool exception)
{
    Paused paused;
    paused.reason    = reason;
    paused.exception = exception;
    paused.moved     = moved;
    paused.threads   = threadInfo_;
    paused.thread    = thread_;
    paused.frame     = frame_;
    for (size_t i = 0; i < frames_.size(); ++i) {
        paused.frames.push_back(Describe(frames_[i], i == 0));
    }
    objects_.clear();
    paused.generation = ++generation_;
    ReadLocals();
    for (const std::wstring& watch : watches_) {
        std::optional<Variable> value = Evaluate(watch);
        Variable variable = value ? std::move(*value) : Variable{.id = static_cast<size_t>(-1), .value = L"<not known here>"};
        variable.name  = watch;
        variable.watch = true;
        paused.variables.push_back(std::move(variable));
    }
    for (const Member& local : locals_) {
        paused.variables.push_back(Add(local.name, local.object));
    }
    Emit(std::move(paused));
}

void Debugger::Session::ReadLocals()
{
    locals_.clear();
    if (frames_.empty() || FAILED(symbols_->SetScopeFrameByIndex(static_cast<ULONG>(frame_)))) {
        return;
    }
    ComPtr<IDebugSymbolGroup2> group;
    ULONG count = 0;
    if (FAILED(symbols_->GetScopeSymbolGroup2(DEBUG_SCOPE_GROUP_ALL, nullptr, group.GetAddressOf())) ||
        FAILED(group->GetNumberSymbols(&count)) || count == 0) {
        return;
    }
    for (ULONG i = 0; i < count; ++i) {
        DEBUG_SYMBOL_PARAMETERS parameters{};
        wchar_t name[512]{};
        if (FAILED(group->GetSymbolParameters(i, 1, &parameters)) || parameters.ParentSymbol != DEBUG_ANY_ID ||
            FAILED(group->GetSymbolNameWide(i, name, ARRAYSIZE(name), nullptr))) {
            continue;
        }
        Object object{.module = parameters.Module, .type = parameters.TypeId};
        ULONG place = 0;
        if (FAILED(group->GetSymbolOffset(i, &object.address)) || object.address == 0) {
            object.address = 0;
            DEBUG_VALUE value{};
            if (SUCCEEDED(group->GetSymbolRegister(i, &place)) &&
                SUCCEEDED(registers_->GetValues2(DEBUG_REGSRC_FRAME, 1, &place, 0, &value)) && value.Type != DEBUG_VALUE_INVALID) {
                const auto* bytes = reinterpret_cast<const std::byte*>(value.RawBytes);
                object.bytes.assign(bytes, bytes + 16);
            }
        }
        locals_.push_back({name, std::move(object)});
    }
}

Variable Debugger::Session::Add(std::wstring name, Object object)
{
    Description description = DescribeObject(object, 0);
    if (object.address == 0 && object.bytes.empty()) {
        description.value      = L"<not available>";
        description.expandable = false;
    }
    Variable variable{.id = objects_.size(), .name = std::move(name), .value = std::move(description.value),
                      .type = std::move(description.type), .expandable = description.expandable,
                      .calls = object.kind == Object::Kind::Getter};
    objects_.push_back(std::move(object));
    return variable;
}

/// Leaves the selected thread as it is.
void Debugger::Session::TellStacks()
{
    if (!paused_) {
        return;
    }
    Stacks stacks;
    for (const ULONG thread : threads_) {
        system_->SetCurrentThreadId(thread);
        std::vector<Frame>& frames = stacks.frames.emplace_back();
        const std::vector<DEBUG_STACK_FRAME> calls = Stack();
        for (size_t i = 0; i < calls.size(); ++i) {
            frames.push_back(Describe(calls[i], i == 0));
        }
    }
    if (thread_ < threads_.size()) {
        system_->SetCurrentThreadId(threads_[thread_]);
        symbols_->SetScopeFrameByIndex(static_cast<ULONG>(frame_));
    }
    Emit(std::move(stacks));
}

void Debugger::Session::Select(size_t thread, std::optional<size_t> wanted)
{
    if (!paused_ || thread >= threads_.size()) {
        return;
    }
    size_t frame = wanted.value_or(0);
    if (thread != thread_) {
        thread_ = thread;
        system_->SetCurrentThreadId(threads_[thread]);
        frames_ = Stack();
    }
    if (!wanted) {
        while (frame + 1 < frames_.size() && LineOf(frames_[frame].InstructionOffset - (frame == 0 ? 0 : 1)).second == 0) {
            ++frame;
        }
        if (frame + 1 >= frames_.size()) { // none has source
            frame = 0;
        }
    }
    frame_ = frame < frames_.size() ? frame : 0;
    ShowFrame({}, false);
}

void Debugger::Session::Expand(unsigned generation, size_t variable)
{
    if (!paused_ || generation != generation_ || variable >= objects_.size()) {
        return;
    }
    Children children{.generation = generation, .parent = variable};
    const Object object(objects_[variable]); // the vector grows
    if (object.kind == Object::Kind::Getter) {
        std::wstring problem;
        if (std::optional<Object> value = CallGetter(object, problem)) {
            children.variables.push_back(Add(L"Result", std::move(*value)));
        } else {
            children.variables.push_back({.id = static_cast<size_t>(-1), .name = L"Result", .value = L"<" + problem + L">"});
        }
    } else {
        children.variables = ChildrenOf(object);
    }
    Emit(std::move(children));
}

std::vector<Variable> Debugger::Session::ChildrenOf(const Object& object)
{
    std::vector<Member> members;
    if (const std::optional<Visual> visual = VisualOf(object); visual && !visual->visualizer->parts.empty()) {
        members = ItemsOf(*visual, 0);
        if (!members.empty() && !visual->visualizer->hideRaw) {
            Object raw = object;
            raw.raw    = true;
            members.push_back({L"[Raw View]", std::move(raw)});
        }
    }
    if (members.empty()) {
        members = values_.Children(object);
    }
    std::vector<Variable> variables;
    for (Member& member : members) {
        variables.push_back(Add(std::move(member.name), std::move(member.object)));
    }
    return variables;
}

// --- Visualizers ---

/// For the class of the object or the nearest base class that has one.
std::optional<Debugger::Session::Visual> Debugger::Session::VisualOf(const Object& object) const
{
    const std::optional<Object> instance = object.raw ? std::nullopt : values_.Instance(object);
    if (!instance || instance->address == 0) {
        return std::nullopt;
    }
    for (const Member& type : values_.Classes(*instance)) {
        const auto found = std::ranges::find_if(visualizers_, [&type](const Visualizer& other) { return other.Matches(type.name); });
        if (found != visualizers_.end()) {
            return Visual{&*found, type.object};
        }
    }
    return std::nullopt;
}

Description Debugger::Session::DescribeObject(const Object& object, int depth) const
{
    Description description = values_.Describe(object);
    const std::optional<Visual> visual = depth > kMaxVisualDepth ? std::nullopt : VisualOf(object);
    if (!visual) {
        return description;
    }
    for (const Visualizer::Text& text : visual->visualizer->texts) {
        if (IsMet(text.condition, visual->object)) {
            if (const std::optional<std::wstring> filled = FillText(text.text, visual->object, depth)) {
                const bool pointer = description.value.starts_with(L"0x");
                description.value = (pointer ? description.value.substr(0, description.value.find(L' ')) + L" " : L"") + *filled;
            }
            break;
        }
    }
    description.expandable = description.expandable || !visual->visualizer->parts.empty();
    return description;
}

/// Nothing if one of the expressions in the text has no value.
std::optional<std::wstring> Debugger::Session::FillText(const std::wstring& text, const Object& context, int depth) const
{
    std::wstring result;
    for (size_t i = 0; i < text.size(); ++i) {
        const wchar_t c = text[i];
        if ((c == L'{' || c == L'}') && i + 1 < text.size() && text[i + 1] == c) {
            result += c;
            ++i;
        } else if (c == L'{') {
            const size_t end = text.find(L'}', i);
            if (end == text.npos) {
                return std::nullopt;
            }
            const std::wstring expression = text.substr(i + 1, end - i - 1);
            const std::optional<Object> object = ValueOf(expression, &context);
            if (!object) {
                return std::nullopt;
            }
            std::wstring value = DescribeObject(*object, depth + 1).value;
            if (const size_t quote = value.find(L'"'); value.starts_with(L"0x") && quote != value.npos) { // a pointer to a text
                value.erase(0, value[quote - 1] == L'L' ? quote - 1 : quote);
            }
            const size_t comma = expression.rfind(L',');
            const std::wstring format = comma == expression.npos ? std::wstring() : expression.substr(comma + 1);
            if (const size_t quote = value.find(L'"'); format.ends_with(L'b') && quote <= 1 && value.ends_with(L'"') &&
                                                       value.size() >= quote + 2) { // such as "sub", without quotation marks
                value = value.substr(quote + 1, value.size() - quote - 2);
            }
            result += value;
            i = end;
        } else {
            result += c;
        }
    }
    return result;
}

/// Comparisons of two values, or one that is not 0, joined with && and ||, but without parentheses around them.
bool Debugger::Session::IsMet(const std::wstring& condition, const Object& context) const
{
    if (condition.empty()) {
        return true;
    }
    if (const size_t either = condition.find(L"||"); either != condition.npos) {
        return IsMet(condition.substr(0, either), context) || IsMet(condition.substr(either + 2), context);
    }
    if (const size_t both = condition.find(L"&&"); both != condition.npos) {
        return IsMet(condition.substr(0, both), context) && IsMet(condition.substr(both + 2), context);
    }
    for (const std::wstring_view sign : {L"==", L"!=", L"<=", L">=", L"<", L">"}) {
        size_t at = condition.find(sign);
        if (sign == L">" && at != condition.npos && at > 0 && condition[at - 1] == L'-') { // "->"
            at = condition.find(sign, at + 1);
        }
        if (at == condition.npos) {
            continue;
        }
        const std::optional<long long> a = NumberOf(condition.substr(0, at), context);
        const std::optional<long long> b = NumberOf(condition.substr(at + sign.size()), context);
        if (!a || !b) {
            return false;
        }
        return sign == L"==" ? *a == *b : sign == L"!=" ? *a != *b : sign == L"<=" ? *a <= *b : sign == L">=" ? *a >= *b
                                                                   : sign == L"<" ? *a < *b : *a > *b;
    }
    const size_t first = condition.find_first_not_of(L' ');
    const bool negated = first != condition.npos && condition[first] == L'!';
    const std::optional<long long> value = NumberOf(negated ? condition.substr(first + 1) : condition, context);
    return value && (*value != 0) != negated;
}

std::optional<long long> Debugger::Session::NumberOf(std::wstring text, const Object& context) const
{
    std::erase_if(text, [](wchar_t c) { return std::iswspace(c) != 0; });
    if (text == L"nullptr" || text == L"false") {
        return 0;
    }
    if (text == L"true") {
        return 1;
    }
    wchar_t* end = nullptr;
    if (const long long number = std::wcstoll(text.c_str(), &end, 0); !text.empty() && *end == L'\0') {
        return number;
    }
    const std::optional<Object> object = ValueOf(text, &context);
    return object ? values_.Integer(*object) : std::nullopt;
}

/// What the visualizer shows inside. Parts without a value are left out.
std::vector<Member> Debugger::Session::ItemsOf(const Visual& visual, int depth) const
{
    using Kind = Visualizer::Part::Kind;
    std::vector<Member> members;
    const Object& context = visual.object;
    for (const Visualizer::Part& part : visual.visualizer->parts) {
        if (!IsMet(part.condition, context)) {
            continue;
        }
        const long long size  = part.size.empty() ? static_cast<long long>(kMaxItems) : NumberOf(part.size, context).value_or(0);
        const auto count      = static_cast<size_t>(std::clamp<long long>(size, 0, kMaxItems));
        std::optional<Object> value = part.kind == Kind::Item || part.kind == Kind::Expanded ? ValueOf(part.value, &context)
                                      : part.kind == Kind::Indexed ? std::nullopt : ValueOf(part.first, &context);
        const auto add = [&members](size_t i, std::optional<Object> element) {
            if (element) {
                members.push_back({std::format(L"[{}]", i), std::move(*element)});
            }
        };
        switch (part.kind) {
        case Kind::Item:
            if (value) {
                members.push_back({part.name, std::move(*value)});
            }
            break;
        case Kind::Expanded:
            if (value) {
                const std::optional<Visual> inner = depth < kMaxVisualDepth ? VisualOf(*value) : std::nullopt;
                std::vector<Member> more = inner ? ItemsOf(*inner, depth + 1) : std::vector<Member>();
                if (more.empty()) {
                    more = values_.Children(*value);
                }
                std::ranges::move(more, std::back_inserter(members));
            }
            break;
        case Kind::Array:
            for (size_t i = 0; value && i < count; ++i) {
                add(i, values_.Element(*value, static_cast<long long>(i)));
            }
            break;
        case Kind::Indexed:
            for (size_t i = 0; i < count; ++i) {
                std::wstring expression = part.value;
                for (size_t at = expression.find(L"$i"); at != expression.npos; at = expression.find(L"$i", at)) {
                    expression.replace(at, 2, std::to_wstring(i));
                }
                add(i, ValueOf(expression, &context));
            }
            break;
        case Kind::Linked: {
            const std::optional<long long> head = value ? values_.Integer(*value) : std::nullopt;
            for (size_t i = 0; value && i < count; ++i) {
                const std::optional<Object> node = values_.Instance(*value);
                if (!node) { // the last one
                    break;
                }
                add(i, part.value.empty() || part.value == L"this" ? node : ValueOf(part.value, &*node));
                value = ValueOf(part.next, &*node);
                if (value && values_.Integer(*value) == head) { // a ring
                    break;
                }
            }
            break;
        }
        }
    }
    return members;
}

// --- Getters of properties ---

/// Runs the program for a moment: the thread that is stopped calls the getter in place of what it would do next. All other
/// threads run too, as the getter may wait for one of them.
std::optional<Object> Debugger::Session::CallGetter(const Object& getter, std::wstring& problem)
{
#ifdef _M_X64
    ComPtr<IDebugAdvanced> advanced;
    const Values::ResultPlace place = values_.DelphiResultPlace(getter.info);
    if (!canCall_ || thread_ >= threads_.size() || threads_[thread_] != *canCall_) {
        problem = L"only possible in the thread that has stopped at a breakpoint or after a step";
        return std::nullopt;
    }
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 headers{};
    ULONG read = 0;
    alignas(16) CONTEXT saved{};
    saved.ContextFlags = CONTEXT_FULL;
    if (place == Values::ResultPlace::None || FAILED(client_.As(&advanced)) ||
        FAILED(memory_->ReadVirtual(program_, &dos, sizeof(dos), &read)) ||
        FAILED(memory_->ReadVirtual(program_ + static_cast<ULONG64>(dos.e_lfanew), &headers, sizeof(headers), &read)) ||
        FAILED(advanced->GetThreadContext(&saved, sizeof(saved)))) {
        problem = L"cannot be called";
        return std::nullopt;
    }
    // It returns to the start of the program, which does not run a second time.
    const ULONG64 back   = program_ + headers.OptionalHeader.AddressOfEntryPoint;
    const ULONG64 stack  = (saved.Rsp - 0x1000) & ~0xFull;
    const ULONG64 result = stack + 0x100;
    BYTE zero[0x200]{};
    ULONG written = 0;
    alignas(16) CONTEXT context = saved;
    context.Rip = getter.code;
    context.Rsp = stack - 8;
    context.EFlags &= ~0x100u; // not step by step
    context.Rcx = getter.address;
    const ULONG64 index = getter.index ? static_cast<ULONG64>(static_cast<long long>(*getter.index)) : 0;
    (place == Values::ResultPlace::Memory ? context.Rdx : context.R8) = result;
    (place == Values::ResultPlace::Memory ? context.R8 : context.Rdx) = index;
    const std::optional<ULONG> stop = AddAt(back);
    if (!stop || FAILED(memory_->WriteVirtual(stack, zero, sizeof(zero), &written)) ||
        FAILED(memory_->WriteVirtual(stack - 8, const_cast<ULONG64*>(&back), sizeof(back), &written)) ||
        FAILED(advanced->SetThreadContext(&context, sizeof(context)))) {
        if (stop) {
            Remove(*stop);
        }
        problem = L"cannot be called";
        return std::nullopt;
    }
    calling_ = *canCall_;
    control_->SetExecutionStatus(DEBUG_STATUS_GO);
    const bool returned = WaitForCall(*stop);
    std::optional<Object> value;
    if (returned) {
        alignas(16) CONTEXT after{};
        after.ContextFlags = CONTEXT_FULL;
        advanced->GetThreadContext(&after, sizeof(after));
        value = Object{.kind = Object::Kind::Delphi, .info = getter.info};
        value->bytes.resize(16);
        if (place == Values::ResultPlace::Memory) {
            memory_->ReadVirtual(result, value->bytes.data(), 16, &read);
        } else if (place == Values::ResultPlace::Xmm) {
            std::copy_n(reinterpret_cast<const std::byte*>(&after.Xmm0), 16, value->bytes.data());
        } else {
            std::copy_n(reinterpret_cast<const std::byte*>(&after.Rax), 8, value->bytes.data());
        }
    } else if (!exited_) {
        problem = exception_ ? TextOf(*exception_) : std::wstring(L"the getter did not return in time");
    }
    if (!exited_) {
        system_->SetCurrentThreadId(*calling_);
        if (!returned) {
            // The exception belongs to the call, so it must not get to the program. The thread leaves it with a "ret" that leads
            // to the same breakpoint; the engine would pass over one that is where the thread goes on.
            std::vector<BYTE> code(0x1000);
            memory_->ReadVirtual(back, code.data(), static_cast<ULONG>(code.size()), &read);
            const auto leave = std::ranges::find(code, BYTE{0xC3});
            context.Rip = back + static_cast<ULONG64>(leave - code.begin());
            memory_->WriteVirtual(stack - 8, const_cast<ULONG64*>(&back), sizeof(back), &written);
            const bool ready = leave != code.end() && SUCCEEDED(advanced->SetThreadContext(&context, sizeof(context)));
            if (ready) {
                control_->SetExecutionStatus(DEBUG_STATUS_GO_HANDLED);
            }
            if (!ready || !WaitForCall(*stop)) { // such as in a wait without end
                problem += L"; the program may not be able to go on";
                canCall_.reset();
            }
        }
        if (!exited_) {
            system_->SetCurrentThreadId(*calling_);
            advanced->SetThreadContext(&saved, sizeof(saved));
        }
        Remove(*stop);
        symbols_->ResetScope();
        symbols_->SetScopeFrameByIndex(static_cast<ULONG>(frame_));
    } else {
        paused_ = false;
        problem = L"the program has ended";
    }
    calling_.reset();
    hits_.clear();
    exception_.reset();
    return value;
#else
    (void)getter;
    problem = L"only possible in the x64 version of CbprojEditor";
    return std::nullopt;
#endif
}

/// Until the thread of the call comes to the breakpoint; false if something else has stopped it.
bool Debugger::Session::WaitForCall(ULONG id)
{
    hits_.clear();
    exception_.reset();
    auto end         = std::chrono::steady_clock::now() + kCallTime;
    bool interrupted = false;
    while (!exited_) {
        if (std::chrono::steady_clock::now() > end) {
            if (interrupted || !DebugBreakProcess(process_)) {
                return false;
            }
            interrupted = true;
            end += kCallTime;
        }
        const HRESULT result = control_->WaitForEvent(DEBUG_WAIT_DEFAULT, kWaitTime);
        if (FAILED(result)) {
            return false;
        }
        if (result == S_FALSE || exited_) {
            continue;
        }
        ULONG thread = DEBUG_ANY_ID;
        system_->GetCurrentThreadId(&thread);
        if (thread == *calling_ && std::ranges::find(hits_, id) != hits_.end()) {
            return true;
        }
        if (exception_) {
            if (interrupted && exception_->code == EXCEPTION_BREAKPOINT) {
                exception_.reset(); // it is not that of the getter
            }
            return false;
        }
        hits_.clear(); // a breakpoint of the user does not count now
        control_->SetExecutionStatus(DEBUG_STATUS_GO);
    }
    return false;
}

// --- Expressions: names, members, elements and * ---

namespace {

void SkipSpace(std::wstring_view& rest)
{
    while (!rest.empty() && std::iswspace(rest.front())) {
        rest.remove_prefix(1);
    }
}

bool TakeSign(std::wstring_view& rest, std::wstring_view sign)
{
    SkipSpace(rest);
    if (!rest.starts_with(sign)) {
        return false;
    }
    rest.remove_prefix(sign.size());
    return true;
}

/// Also with "::" in it.
std::wstring TakeName(std::wstring_view& rest)
{
    SkipSpace(rest);
    size_t length = 0;
    while (length < rest.size()) {
        if (std::iswalnum(rest[length]) || rest[length] == L'_') {
            ++length;
        } else if (rest.substr(length).starts_with(L"::")) {
            length += 2;
        } else {
            break;
        }
    }
    std::wstring name(rest.substr(0, length));
    rest.remove_prefix(length);
    return name;
}

} // namespace

std::optional<Object> Debugger::Session::Find(const std::wstring& name) const
{
    // The one of the innermost block is the first one.
    const auto local = std::ranges::find(locals_, name, &Member::name);
    if (local != locals_.end()) {
        return local->object;
    }
    if (const auto self = std::ranges::find(locals_, L"this", &Member::name); self != locals_.end()) {
        if (std::optional<Object> member = values_.Find(self->object, name)) {
            return member;
        }
    }
    // A global one, first of the module where the program is stopped.
    std::vector<ULONG64> modules;
    ULONG64 own = 0;
    if (frame_ < frames_.size() && SUCCEEDED(symbols_->GetModuleByOffset(frames_[frame_].InstructionOffset, 0, nullptr, &own))) {
        modules.push_back(own);
    }
    modules.insert(modules.end(), modules_.begin(), modules_.end());
    for (const ULONG64 module : modules) {
        Object object;
        if (SUCCEEDED(symbols_->GetOffsetByNameWide((ModuleName(module) + L"!" + name).c_str(), &object.address)) &&
            SUCCEEDED(symbols_->GetOffsetTypeId(object.address, &object.type, &object.module)) && object.type != 0) {
            return object;
        }
    }
    return std::nullopt;
}

std::optional<Object> Debugger::Session::ParsePrimary(std::wstring_view& rest, const Object* context) const
{
    std::optional<Object> object;
    if (TakeSign(rest, L"(")) {
        object = Parse(rest, context);
        if (!TakeSign(rest, L")")) {
            return std::nullopt;
        }
    } else {
        const std::wstring name = TakeName(rest);
        if (name.empty() || std::iswdigit(name.front())) {
            return std::nullopt;
        }
        object = !context ? Find(name) : name == L"this" ? std::optional(*context) : values_.Find(*context, name);
    }
    while (object) {
        if (TakeSign(rest, L"->") || TakeSign(rest, L".")) {
            const std::wstring name = TakeName(rest);
            object = name.empty() ? std::nullopt : values_.Find(*object, name);
        } else if (TakeSign(rest, L"[")) {
            SkipSpace(rest);
            std::optional<long long> index;
            if (!rest.empty() && std::iswdigit(rest.front())) {
                index = 0;
                while (!rest.empty() && std::iswdigit(rest.front()) && *index < 1'000'000'000) {
                    index = *index * 10 + (rest.front() - L'0');
                    rest.remove_prefix(1);
                }
            } else if (const std::optional<Object> value = Parse(rest, context)) {
                index = values_.Integer(*value);
            }
            if (!index || !TakeSign(rest, L"]")) {
                return std::nullopt;
            }
            object = values_.Element(*object, *index);
        } else {
            break;
        }
    }
    return object;
}

std::optional<Object> Debugger::Session::Parse(std::wstring_view& rest, const Object* context) const
{
    if (TakeSign(rest, L"*")) {
        const std::optional<Object> object = Parse(rest, context);
        return object ? values_.Dereference(*object) : std::nullopt;
    }
    return ParsePrimary(rest, context);
}

/// For a visualizer, a format after a comma such as ",su" has no meaning here.
std::optional<Object> Debugger::Session::ValueOf(const std::wstring& expression, const Object* context) const
{
    std::wstring_view rest(expression);
    std::optional<Object> object = Parse(rest, context);
    SkipSpace(rest);
    return rest.empty() || (context && rest.starts_with(L',')) ? std::move(object) : std::nullopt;
}

std::optional<Variable> Debugger::Session::Evaluate(const std::wstring& expression)
{
    if (!paused_) {
        return std::nullopt;
    }
    std::optional<Object> object = ValueOf(expression, nullptr);
    if (!object) {
        return std::nullopt;
    }
    return Add(expression, std::move(*object));
}

// --- The other side ---

Debugger::Debugger() = default;

Debugger::~Debugger()
{
    Close();
}

void Debugger::Start(HWND window, UINT message, const tools::Call& call, std::vector<Breakpoint> breakpoints, bool stopAtExceptions)
{
    Close();
    session_ = std::make_shared<Session>(window, message, call, std::move(breakpoints), stopAtExceptions, watches_,
                                         visualizers_);
    active_  = true;
    stopped_ = false;
    thread_  = std::thread([session = session_] { session->Run(); });
}

std::vector<Event> Debugger::Take()
{
    if (!session_) {
        return {};
    }
    std::vector<Event> events = session_->TakeEvents();
    for (const Event& event : events) {
        if (std::holds_alternative<Paused>(event)) {
            stopped_ = true;
        } else if (std::holds_alternative<Running>(event)) {
            stopped_ = false;
        } else if (std::holds_alternative<Ended>(event)) {
            thread_.join(); // it has nothing left to do
            active_  = false;
            stopped_ = false;
        }
    }
    if (!active_) {
        session_.reset();
    }
    return events;
}

void Debugger::Send(Command command)
{
    if (session_ && active_) {
        session_->Push(std::move(command));
    }
}

void Debugger::Continue()
{
    Send([](Session& session) { session.Continue(); });
}

void Debugger::Pause()
{
    Send([](Session& session) { session.RequestPause(); });
}

void Debugger::Go(Step step)
{
    Send([step](Session& session) { session.Go(step); });
}

void Debugger::RunTo(const Breakpoint& place)
{
    Send([place](Session& session) { session.RunTo(place); });
}

void Debugger::Stop()
{
    Send([](Session& session) { session.Stop(); });
}

void Debugger::Close()
{
    Stop();
    if (thread_.joinable()) {
        thread_.join();
    }
    session_.reset();
    active_  = false;
    stopped_ = false;
}

void Debugger::SetBreakpoints(std::vector<Breakpoint> breakpoints)
{
    Send([breakpoints = std::move(breakpoints)](Session& session) { session.SetBreakpoints(breakpoints); });
}

void Debugger::StopAtExceptions(bool stop)
{
    Send([stop](Session& session) { session.StopAtExceptions(stop); });
}

void Debugger::SetWatches(std::vector<std::wstring> expressions)
{
    watches_ = std::move(expressions);
    Send([watches = watches_](Session& session) { session.SetWatches(watches); });
}

void Debugger::Select(size_t thread, std::optional<size_t> frame)
{
    Send([=](Session& session) { session.Select(thread, frame); });
}

void Debugger::ReadStacks()
{
    Send([](Session& session) { session.TellStacks(); });
}

void Debugger::Expand(unsigned generation, size_t variable)
{
    Send([=](Session& session) { session.Expand(generation, variable); });
}

std::optional<Variable> Debugger::Evaluate(const std::wstring& expression)
{
    if (!stopped_) {
        return std::nullopt;
    }
    const auto answer = std::make_shared<std::promise<std::optional<Variable>>>();
    std::future<std::optional<Variable>> future = answer->get_future();
    Send([answer, expression](Session& session) { answer->set_value(session.Evaluate(expression)); });
    return future.wait_for(kAnswerTime) == std::future_status::ready ? future.get() : std::nullopt;
}

} // namespace debug
