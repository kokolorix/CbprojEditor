#include "ToolCommand.h"

#include <shellapi.h>
#include <shlwapi.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <regex>

#include "Project.h"
#include "ProjectOptions.h"
#include "StudioVariables.h"
#include "TextFile.h"

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")

namespace {

using tools::Call;
using tools::Values;

constexpr wchar_t kArguments[]  = L"DebuggerArgs"; // the only value that is a list of arguments
constexpr wchar_t kPrefix[]     = L"CBP_";         // of the environment variables
constexpr wchar_t kPowerShell[] = L"WindowsPowerShell\\v1.0\\powershell.exe"; // in the system folder
constexpr size_t kMaxVariable   = 32000;           // likewise Windows for a variable, about
constexpr size_t kMaxCmdLine    = 8000;            // cmd.exe takes 8191 characters

std::wstring ErrorText(DWORD error)
{
    wchar_t text[512]{};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0, text,
                   ARRAYSIZE(text), nullptr);
    StrTrimW(text, L" \r\n");
    return *text ? text : std::format(L"Error {}", error);
}

std::wstring Trimmed(const std::wstring& text)
{
    const size_t first = text.find_first_not_of(L" \t");
    return first == std::wstring::npos ? std::wstring() : text.substr(first, text.find_last_not_of(L" \t") - first + 1);
}

std::wstring WithoutQuotes(const std::wstring& text)
{
    return text.size() >= 2 && text.front() == L'"' && text.back() == L'"' ? text.substr(1, text.size() - 2) : text;
}

/// Replaces "%TEMP%" and the like. What is not set stays.
std::wstring ExpandEnvironment(const std::wstring& text)
{
    std::wstring result(ExpandEnvironmentStringsW(text.c_str(), nullptr, 0), L'\0');
    result.resize(ExpandEnvironmentStringsW(text.c_str(), result.data(), static_cast<DWORD>(result.size())));
    result.resize(result.empty() ? 0 : result.size() - 1); // the terminator
    return result;
}

/// The value of a placeholder. Without @p unknown a name that does not exist is an error, too.
std::wstring ValueOf(const std::wstring& name, const Values& values, bool* unknown = nullptr)
{
    const std::optional<std::wstring> value = values(name);
    if (!value) {
        if (!unknown) {
            throw std::wstring(L"$(" + name + L") is neither a placeholder nor a property of the project.");
        }
        *unknown = true;
        return {};
    }
    const auto known = std::ranges::find_if(tools::Placeholders(), [&name](const tools::Placeholder& placeholder) {
        return placeholder.name && EqualNoCase(placeholder.name, name);
    });
    if (value->empty() && known != tools::Placeholders().end() && known->needs) {
        throw std::wstring(L"The tool uses $(" + name + L"), but there is no " + known->needs + L" now.");
    }
    return *value;
}

/// Calls @p text for what is between the placeholders, and @p placeholder with a name and the text after it.
template <typename Text, typename Name>
void Split(const std::wstring& source, const Text& text, const Name& placeholder)
{
    static const std::wregex pattern(LR"(\$\((\w+)\))");
    size_t position = 0;
    for (std::wsregex_iterator match(source.begin(), source.end(), pattern), end; match != end; ++match) {
        const auto at = static_cast<size_t>(match->position());
        text(source.substr(position, at - position));
        position = at + static_cast<size_t>(match->length());
        placeholder((*match)[1].str(), position < source.size() ? source[position] : L'\0');
    }
    text(source.substr(position));
}

/// For a path, which stands alone.
std::wstring FillPlain(const std::wstring& source, const Values& values)
{
    std::wstring result;
    Split(ExpandEnvironment(source), [&](const std::wstring& text) { result += text; },
          [&](const std::wstring& name, wchar_t) { result += ValueOf(name, values); });
    return result;
}

/// Makes a value part of a quoted argument, as CommandLineToArgvW reads it.
///
/// @param quote  What a quotation mark becomes.
/// @param ends   The closing quotation mark follows.
std::wstring Escape(const std::wstring& value, const wchar_t* quote, bool ends)
{
    std::wstring result;
    size_t backslashes = 0;
    for (const wchar_t c : value) {
        if (c == L'"') {
            result.append(backslashes, L'\\');
            result += quote;
        } else {
            result += c;
        }
        backslashes = c == L'\\' ? backslashes + 1 : 0;
    }
    return ends ? result.append(backslashes, L'\\') : result;
}

/// Tells whether a text ends within quotation marks.
class Quotes {
public:
    /// @param escapes  A backslash takes the meaning from a quotation mark.
    explicit Quotes(bool escapes) : escapes_(escapes) {}
    void Add(const std::wstring& text)
    {
        size_t backslashes = 0;
        for (const wchar_t c : text) {
            if (c == L'"' && (!escapes_ || backslashes % 2 == 0)) {
                open_ = !open_;
            }
            backslashes = c == L'\\' ? backslashes + 1 : 0;
        }
    }
    bool Open() const { return open_; }

private:
    bool escapes_;
    bool open_ = false;
};

/// The arguments of a program. A value gets quotation marks where it needs them and has none.
std::wstring FillArguments(const std::wstring& source, const Values& values)
{
    std::wstring result;
    Quotes quotes(true);
    Split(ExpandEnvironment(source),
          [&](const std::wstring& text) {
              result += text;
              quotes.Add(text);
          },
          [&](const std::wstring& name, wchar_t next) {
              const std::wstring value = ValueOf(name, values);
              if (EqualNoCase(name, kArguments)) {
                  result += value;
              } else if (quotes.Open()) {
                  result += Escape(value, L"\\\"", next == L'"');
              } else if (value.find_first_of(L" \t\r\n\"") != std::wstring::npos) {
                  result += L'"' + Escape(value, L"\\\"", true) + L'"';
              } else {
                  result += value;
              }
          });
    return result;
}

/// The arguments as a program would get them.
std::vector<std::wstring> SplitArguments(const std::wstring& arguments)
{
    std::vector<std::wstring> result;
    int count = 0;
    // The first one would be read by the rules for a program.
    if (wchar_t** parts = CommandLineToArgvW((L"x " + arguments).c_str(), &count)) {
        result.assign(parts + 1, parts + count);
        LocalFree(parts);
    }
    return result;
}

/// Whether cmd.exe or a program would not take the text as one argument without quotation marks.
bool NeedsQuotes(const std::wstring& text)
{
    return text.empty() || text.find_first_of(L" \t\"&|<>()^,;=") != std::wstring::npos;
}

/// The arguments for cmd.exe. Those with a character that has a meaning for it are quoted, not marked with ^, as a
/// batch file that passes them on would lose that.
std::wstring CmdList(const std::wstring& arguments)
{
    std::wstring result;
    for (const std::wstring& argument : SplitArguments(arguments)) {
        result += result.empty() ? L"" : L" ";
        result += NeedsQuotes(argument) ? L'"' + Escape(argument, L"\"\"", true) + L'"' : argument;
    }
    return result;
}

/// Adds a value as a variable, and returns its name.
std::wstring AddVariable(Call& call, std::wstring value)
{
    std::wstring name = std::format(L"{}Value{}", kPrefix, call.variables.size() + 1);
    call.variables.emplace_back(name, std::move(value));
    return name;
}

/// A line for cmd.exe. A value is within quotation marks, or has nothing that would need them. It comes from a variable
/// because of percent signs, which cmd.exe does not look for in there again.
///
/// @param call  Gets the variables; without it the values are in the text.
std::wstring FillCmd(const std::wstring& source, const Values& values, Call* call)
{
    std::wstring result;
    size_t length = 0;
    Quotes quotes(false);
    Split(source,
          [&](const std::wstring& text) {
              result += text;
              quotes.Add(text);
          },
          [&](const std::wstring& name, wchar_t next) {
              std::wstring value = ValueOf(name, values);
              if (value.empty()) {
                  return;
              }
              if (value.find_first_of(L"\r\n") != std::wstring::npos) {
                  throw std::wstring(L"$(" + name + L") has several lines, which cmd.exe cannot take. PowerShell can.");
              }
              bool quote = false;
              if (EqualNoCase(name, kArguments)) {
                  value = CmdList(value);
              } else {
                  quote = !quotes.Open() && NeedsQuotes(value);
                  if (quote || quotes.Open()) {
                      // Doubled, as cmd.exe would see the end of the quotes otherwise.
                      value = Escape(value, L"\"\"", quote || next == L'"');
                  }
              }
              length += value.size();
              const std::wstring inserted = call ? L'%' + AddVariable(*call, std::move(value)) + L'%' : value;
              result += quote ? L'"' + inserted + L'"' : inserted;
          });
    if (result.size() + length > kMaxCmdLine) {
        throw std::wstring(L"The command line is too long for cmd.exe.");
    }
    return result;
}

std::wstring PowerShellString(const std::wstring& text)
{
    std::wstring result = L"'";
    for (const wchar_t c : text) {
        const bool quote = c == L'\'' || (c >= L'\x2018' && c <= L'\x201B'); // it takes them all as one
        result.append(quote ? 2 : 1, c);
    }
    return result + L'\'';
}

/// The arguments as strings of PowerShell: "$('-a','b c')" gives several to a program, and the text within
/// quotation marks.
std::wstring PowerShellList(const std::wstring& arguments)
{
    std::wstring list;
    for (const std::wstring& argument : SplitArguments(arguments)) {
        list += (list.empty() ? L"" : L",") + PowerShellString(argument);
    }
    return L"$(" + (list.empty() ? std::wstring(L"@()") : list) + L")";
}

/// For PowerShell, whose variables are values and never commands. "$(...)" is also its own notation, so
/// what is unknown stays.
///
/// @param call  Gets the variables; without it the values are in the text, as strings where they stand alone.
std::wstring FillPowerShell(const std::wstring& source, const Values& values, Call* call)
{
    std::wstring result;
    Quotes quotes(false);
    Split(source,
          [&](const std::wstring& text) {
              result += text;
              quotes.Add(text);
          },
          [&](const std::wstring& name, wchar_t) {
              bool unknown = false;
              std::wstring value = ValueOf(name, values, &unknown);
              if (unknown) {
                  result += L"$(" + name + L")";
              } else if (EqualNoCase(name, kArguments)) {
                  result += PowerShellList(value);
              } else if (call) {
                  result += L"${env:" + AddVariable(*call, std::move(value)) + L"}";
              } else {
                  result += quotes.Open() ? value : PowerShellString(value);
              }
          });
    return result;
}

/// Whether a command is just the path of a program or a script, which may have spaces without quotation marks.
bool IsPath(const std::wstring& command)
{
    static const std::wregex pattern(
        LR"re((?:[a-z]:\\|\\\\|\.{1,2}\\|\$\(\w+\)|%\w+%)[^"'|;&<>]*\.(?:exe|com|cmd|bat|ps1))re", std::regex::icase);
    if (command.find(L'\\') != std::wstring::npos && PathFileExistsW(command.c_str())) {
        return true;
    }
    static const std::wregex placeholder(LR"(\$\(\w+\))"); // such as the target of the project
    return std::regex_match(command, pattern) || std::regex_match(command, placeholder);
}

bool IsBatch(const std::filesystem::path& file)
{
    return EqualNoCase(file.extension().native(), L".cmd") || EqualNoCase(file.extension().native(), L".bat");
}

/// The path of a program that is given without its folder or extension; empty if it is not in the PATH.
std::wstring FindProgram(const std::wstring& name)
{
    for (const wchar_t* extension : {L".com", L".exe", L".bat", L".cmd"}) {
        std::wstring path(SearchPathW(nullptr, name.c_str(), extension, 0, nullptr, nullptr), L'\0');
        if (!path.empty()) {
            path.resize(SearchPathW(nullptr, name.c_str(), extension, static_cast<DWORD>(path.size()), path.data(), nullptr));
            return path;
        }
    }
    return {};
}

/// A program that Windows only finds because it is registered, such as "chrome"; otherwise empty.
std::wstring RegisteredProgram(const std::wstring& name)
{
    if (name.empty() || name.find_first_of(L"\\/") != std::wstring::npos) {
        return {};
    }
    const std::wstring key = L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" + name +
                             (std::filesystem::path(name).has_extension() ? L"" : L".exe");
    for (const HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        wchar_t path[MAX_PATH]{};
        DWORD size = sizeof(path);
        if (RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, path, &size) == ERROR_SUCCESS) {
            return WithoutQuotes(path);
        }
    }
    return {};
}

std::wstring SystemProgram(const wchar_t* name)
{
    wchar_t folder[MAX_PATH]{};
    GetSystemDirectoryW(folder, ARRAYSIZE(folder));
    return (std::filesystem::path(folder) / name).wstring();
}

/// With its arguments.
std::wstring CmdLine(const Tool& tool, const Values& values, Call* call)
{
    std::wstring line = Trimmed(tool.command);
    if (IsPath(line)) {
        line = L'"' + line + L'"';
    }
    return FillCmd(line + L" " + tool.arguments, values, call);
}

/// The script for a file, by lines because quotation marks and the limit of cmd.exe end with each of them.
std::wstring CmdScript(const Tool& tool, const Values& values, Call* call)
{
    std::wstring script;
    for (size_t begin = 0; begin < tool.command.size();) {
        const size_t end = std::min(tool.command.find(L'\n', begin), tool.command.size());
        script += FillCmd(tool.command.substr(begin, end - begin), values, call) + L'\n';
        begin = end + 1;
    }
    return script;
}

/// For the temporary files of the scripts.
std::filesystem::path ScriptFolder()
{
    std::error_code error;
    return std::filesystem::temp_directory_path(error) / L"CbprojEditor";
}

void SetScript(Call& call, const std::wstring& script, const wchar_t* extension, std::string head)
{
    static int count = 0;
    call.script = ScriptFolder() / std::format(L"{}-{}{}", GetCurrentProcessId(), ++count, extension);
    call.scriptText = std::move(head);
    for (const char c : ToUtf8(script)) {
        call.scriptText += c == '\n' ? std::string("\r\n") : std::string(1, c);
    }
}

void SetBatch(Call& call, const std::wstring& script)
{
    const bool ascii = std::ranges::all_of(script, [](wchar_t c) { return c < 0x80; });
    SetScript(call, script, L".cmd", ascii ? "@echo off\r\n" : "@echo off\r\nchcp 65001 >nul\r\n");
}

/// Nobody knows when a script is no longer needed, so those of the days before go.
void RemoveOldScripts()
{
    std::error_code error;
    const auto limit = std::filesystem::file_time_type::clock::now() - std::chrono::hours(24);
    for (std::filesystem::directory_iterator file(ScriptFolder(), error), end; !error && file != end; file.increment(error)) {
        std::error_code ignored;
        if (file->last_write_time(ignored) < limit && !ignored) {
            std::filesystem::remove(file->path(), ignored);
        }
    }
}

void PrepareCmd(const Tool& tool, const Values& values, Call& call)
{
    std::wstring line;
    if (tool.IsScript()) {
        SetBatch(call, CmdScript(tool, values, &call));
        line = L'"' + call.script.wstring() + L"\" " + FillCmd(tool.arguments, values, &call);
    } else {
        line = CmdLine(tool, values, &call);
    }
    call.console = true;
    call.program = SystemProgram(L"cmd.exe");
    // With /s only the outer quotation marks go.
    call.parameters = (tool.window == Tool::Window::KeepOpen ? L"/s /k \"" : L"/s /c \"") + line + L'"';
}

/// With its arguments.
std::wstring PowerShellLine(const Tool& tool, const Values& values, Call* call)
{
    std::wstring line = Trimmed(tool.command);
    if (IsPath(line)) {
        line = L'"' + line + L'"';
    }
    if (line.starts_with(L'"') || line.starts_with(L'\'')) {
        line = L"& " + line; // otherwise it would only show the text
    }
    return FillPowerShell(line + L" " + tool.arguments, values, call);
}

void PreparePowerShell(const Tool& tool, const Values& values, Call& call)
{
    std::wstring command;
    if (tool.IsScript()) {
        // With a byte order mark, as it would be ANSI otherwise. Nothing can be before "param(...)".
        SetScript(call, FillPowerShell(tool.command, values, &call), L".ps1", "\xEF\xBB\xBF");
        command = L"-File \"" + call.script.wstring() + L"\" " + FillArguments(tool.arguments, values);
    } else {
        command = L"-Command \"" + Escape(PowerShellLine(tool, values, &call), L"\\\"", true) + L'"';
    }
    call.console = true;
    call.program = SystemProgram(kPowerShell);
    call.parameters = std::wstring(L"-NoLogo -ExecutionPolicy Bypass ") +
                      (tool.window == Tool::Window::KeepOpen ? L"-NoExit " : L"") + command;
}

/// Sets variables of this process, which a new one takes over, until the end of the block.
class Variables {
public:
    explicit Variables(const std::vector<std::pair<std::wstring, std::wstring>>& variables)
    {
        for (const auto& [name, value] : variables) {
            std::optional<std::wstring> before;
            SetLastError(ERROR_SUCCESS);
            const DWORD size = GetEnvironmentVariableW(name.c_str(), nullptr, 0);
            if (size > 0 || GetLastError() != ERROR_ENVVAR_NOT_FOUND) {
                before.emplace(size, L'\0');
                before->resize(GetEnvironmentVariableW(name.c_str(), before->data(), size));
            }
            before_.emplace_back(name, std::move(before));
            complete_ = (SetEnvironmentVariableW(name.c_str(), value.c_str()) || value.empty()) && complete_;
        }
    }
    ~Variables()
    {
        for (auto variable = before_.rbegin(); variable != before_.rend(); ++variable) { // a name can be there twice
            SetEnvironmentVariableW(variable->first.c_str(), variable->second ? variable->second->c_str() : nullptr);
        }
    }
    Variables(const Variables&) = delete;
    Variables& operator=(const Variables&) = delete;

    /// Whether Windows has taken all of them.
    bool Complete() const { return complete_; }

private:
    std::vector<std::pair<std::wstring, std::optional<std::wstring>>> before_;
    bool complete_ = true;
};

} // namespace

namespace tools {

const std::vector<Placeholder>& Placeholders()
{
    static const std::vector<Placeholder> placeholders{
        {L"Group", L"File of the project group", L"project group"},
        {L"GroupDir", L"Its folder", L"project group"},
        {L"GroupName", L"Its name without the extension", L"project group"},
        {},
        {L"Project", L"File of the selected or the active project", L"project"},
        {L"ProjectDir", L"Its folder", L"project"},
        {L"ProjectName", L"Its name without the extension", L"project"},
        {L"Config", L"Active configuration", L"project"},
        {L"Platform", L"Active platform", L"project"},
        {L"Target", L"File that the project builds", L"known output file of a project"},
        {},
        {L"File", L"File that is shown", L"file"},
        {L"FileDir", L"Its folder", L"file"},
        {L"FileName", L"Its name without the extension", L"file"},
        {L"FileExt", L"Its extension with the dot", nullptr},
        {L"Line", L"Line of the caret, from 1", nullptr},
        {L"Column", L"Column of the caret, from 1", nullptr},
        {L"Selection", L"Selected text", nullptr},
        {},
        {kArguments, L"Parameters in the debugger options of the project", nullptr},
        {L"DebuggerHost", L"Host application of the debugger options", nullptr},
        {L"DebuggerDir", L"Working directory of the debugger options", nullptr},
    };
    return placeholders;
}

Call Prepare(const Tool& tool, const Values& values)
{
    Call call;
    call.hidden = tool.window == Tool::Window::Hidden;
    call.folder = WithoutQuotes(Trimmed(FillPlain(tool.folder, values)));
    for (const wchar_t* name : {L"ProjectDir", L"FileDir"}) {
        if (call.folder.empty()) {
            call.folder = values(name).value_or(L"");
        }
    }
    if (tool.kind == Tool::Kind::PowerShell) {
        PreparePowerShell(tool, values, call);
    } else if (tool.kind == Tool::Kind::Cmd) {
        PrepareCmd(tool, values, call);
    } else {
        call.program = WithoutQuotes(Trimmed(FillPlain(tool.command, values)));
        const std::wstring found = FindProgram(call.program);
        if (IsBatch(found)) { // it runs in cmd.exe anyway, which has rules of its own for the arguments
            Tool batch = tool;
            batch.command = L'"' + found + L'"';
            PrepareCmd(batch, values, call);
        } else {
            call.program = found.empty() ? call.program : found; // Windows knows more, such as "chrome"
            call.parameters = FillArguments(tool.arguments, values);
        }
    }
    if (call.console) { // for scripts
        for (const Placeholder& placeholder : Placeholders()) {
            std::wstring value = placeholder.name ? values(placeholder.name).value_or(L"") : std::wstring();
            if (!value.empty() && value.size() <= kMaxVariable) {
                call.variables.emplace_back(std::wstring(kPrefix) + placeholder.name, std::move(value));
            }
        }
    }
    return call;
}

std::vector<std::wstring> IconPlaces(const Tool& tool, const Values& values)
{
    std::vector<std::wstring> places;
    const auto add = [&](const std::wstring& source, bool program) {
        try {
            std::wstring place = Trimmed(FillPlain(source, values));
            if (program) {
                place = WithoutQuotes(place);
                for (const std::wstring& found : {FindProgram(place), RegisteredProgram(place)}) {
                    if (!found.empty()) {
                        place = found;
                        break;
                    }
                }
            }
            if (!place.empty()) {
                places.push_back(std::move(place));
            }
        } catch (const std::wstring&) { // the value of a placeholder is missing
        }
    };
    add(tool.icon, false);
    if (tool.kind == Tool::Kind::PowerShell) {
        places.push_back(SystemProgram(kPowerShell));
    } else if (tool.kind == Tool::Kind::Cmd) {
        places.push_back(SystemProgram(L"cmd.exe"));
    } else {
        add(tool.command, true);
    }
    return places;
}

Call PrepareRun(const Project& project, const std::vector<Property>& evaluated)
{
    const auto value = [&evaluated](const wchar_t* name) {
        const auto found = std::ranges::find_if(evaluated, [name](const Property& other) { return EqualNoCase(other.name, name); });
        return found == evaluated.end() ? std::wstring() : found->value;
    };
    std::filesystem::path program = ProgramPath(project, evaluated);
    if (program.empty()) {
        throw std::wstring(L"The project builds no program for Windows, and its debugger options name no host application.");
    }
    if (!program.has_parent_path()) {
        const std::wstring found = FindProgram(program.wstring());
        if (found.empty()) {
            throw std::wstring(L"The host application " + program.wstring() + L" is neither in the folder of the project nor in the PATH.");
        }
        program = found;
    }
    if (!PathFileExistsW(program.c_str())) {
        const bool host = !Trimmed(value(L"Debugger_HostApplication")).empty();
        throw std::wstring(program.wstring() + L" does not exist. " +
                           (host ? L"The debugger options name it as the host application."
                                 : L"Has the project been built for the active configuration and platform?"));
    }
    Call call;
    call.program    = program.wstring();
    call.parameters = DebuggerText(value(L"Debugger_RunParams"));
    const std::wstring folder = WithoutQuotes(Trimmed(DebuggerText(value(L"Debugger_CWD"))));
    call.folder = (folder.empty() ? program.parent_path() : (project.path.parent_path() / folder).lexically_normal()).wstring();
    for (const auto& [name, own] : *studio::Present()) { // the debugger passes on what C++Builder has
        call.variables.emplace_back(name, studio::ValueOf(name));
    }
    for (const options::Pair& variable : options::SplitPairs(value(L"Debugger_EnvVars"))) {
        if (!variable.plain && !variable.name.empty()) {
            call.variables.emplace_back(variable.name, variable.value);
        }
    }
    return call;
}

Call PrepareBatch(const std::wstring& script, const std::wstring& folder)
{
    Call call;
    call.console = true;
    call.hidden  = true;
    call.folder  = folder;
    SetBatch(call, script);
    call.program    = SystemProgram(L"cmd.exe");
    call.parameters = L"/s /c \"\"" + call.script.wstring() + L"\"\"";
    return call;
}

std::wstring Resolve(const Tool& tool, const Values& values)
{
    const bool cmd = tool.kind == Tool::Kind::Cmd;
    if (tool.IsScript()) {
        return cmd ? CmdScript(tool, values, nullptr) : FillPowerShell(tool.command, values, nullptr);
    }
    return cmd ? CmdLine(tool, values, nullptr) : PowerShellLine(tool, values, nullptr);
}

std::wstring Start(HWND owner, const Call& call, HANDLE* process)
{
    if (process) {
        *process = nullptr;
    }
    if (call.console) {
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION console{};
        std::wstring error = StartConsole(call, call.hidden ? CREATE_NO_WINDOW : CREATE_NEW_CONSOLE, startup, console);
        if (error.empty()) {
            CloseHandle(console.hThread);
            CloseHandle(console.hProcess);
        }
        return error;
    }
    const wchar_t* folder = call.folder.empty() ? nullptr : call.folder.c_str();
    if (folder && !PathIsDirectoryW(folder)) {
        return L"The folder " + call.folder + L" does not exist.";
    }
    const Variables variables(call.variables);
    if (!variables.Complete()) {
        return L"Windows does not take one of the environment variables.";
    }
    SHELLEXECUTEINFOW info{};
    info.cbSize       = sizeof(info);
    info.fMask        = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI | (process ? SEE_MASK_NOCLOSEPROCESS : 0);
    info.hwnd         = owner;
    info.lpFile       = call.program.c_str();
    info.lpParameters = call.parameters.c_str();
    info.lpDirectory  = folder;
    info.nShow        = call.hidden ? SW_HIDE : SW_SHOWNORMAL;
    if (ShellExecuteExW(&info)) {
        if (process) {
            *process = info.hProcess;
        }
        return {};
    }
    if (GetLastError() == ERROR_CANCELLED) { // the user did not allow it
        return {};
    }
    return call.program + L"\n\n" + ErrorText(GetLastError());
}

std::wstring StartConsole(const Call& call, DWORD flags, STARTUPINFOW& startup, PROCESS_INFORMATION& process)
{
    const wchar_t* folder = call.folder.empty() ? nullptr : call.folder.c_str();
    if (folder && !PathIsDirectoryW(folder)) {
        return L"The folder " + call.folder + L" does not exist.";
    }
    if (!call.script.empty()) {
        std::error_code ignored;
        std::filesystem::create_directories(call.script.parent_path(), ignored);
        RemoveOldScripts();
        if (const std::wstring problem = WriteFileBytes(call.script, call.scriptText); !problem.empty()) {
            return call.script.wstring() + L"\n\n" + problem;
        }
    }

    const Variables variables(call.variables);
    if (!variables.Complete()) {
        return L"A value is too long, such as the selected text.";
    }
    std::wstring line = L'"' + call.program + L"\" " + call.parameters;
    // Only the console of a trial run gets handles.
    if (!CreateProcessW(call.program.c_str(), line.data(), nullptr, nullptr, startup.hStdOutput != nullptr, flags,
                        nullptr, folder, &startup, &process)) {
        return call.program + L"\n\n" + ErrorText(GetLastError());
    }
    return {};
}

} // namespace tools
