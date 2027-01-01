#pragma once

#include <windows.h>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct Project;
struct Property;

/// A program or a command line that the user has added to the menu Tools.
struct Tool {
    enum class Kind {
        Program,    ///< Anything that Windows can start or open.
        PowerShell, ///< A file with a script, or commands for Windows PowerShell.
        Cmd,        ///< A batch file, or commands for cmd.exe.
    };
    enum class Window {
        Normal,
        KeepOpen, ///< The console stays after the end; not for a program.
        Hidden,
    };

    std::wstring name;
    Kind kind = Kind::Program;
    std::wstring command;   ///< This one and the next two can have placeholders, such as "$(File)". Several lines,
                            ///< with "\n" in between, are a script; not for a program.
    std::wstring arguments;
    std::wstring folder;    ///< Where it starts; empty for the folder of the project or else of the file.
    std::wstring icon;      ///< As in IconPlace, also with placeholders; empty for that of the program.
    Window window = Window::Normal;
    bool saveFirst = true;  ///< Writes all changed files before.
    bool ofProject = false; ///< Kept with the project and only there for it, see EditorFile().

    bool operator==(const Tool&) const = default;
    bool IsScript() const { return kind != Kind::Program && command.find(L'\n') != std::wstring::npos; }
};

/// Fills in the placeholders of a tool and starts it.
///
/// A value never becomes part of a command: a program and cmd.exe get it quoted, and PowerShell reads it from
/// an environment variable. So a file name or a selected text with characters like & or ; does no harm.
namespace tools {

struct Placeholder {
    const wchar_t* name;
    const wchar_t* description;
    const wchar_t* needs; ///< What is missing if it has no value; nullptr if it may be empty.
};

/// Those that are always there, in groups with an empty entry in between. Besides them there are the
/// properties of the project.
const std::vector<Placeholder>& Placeholders();

/// The value of a placeholder; nothing if there is none of this name.
using Values = std::function<std::optional<std::wstring>(const std::wstring& name)>;

/// What is to be started.
struct Call {
    std::wstring program;
    std::wstring parameters;
    std::wstring folder;
    std::vector<std::pair<std::wstring, std::wstring>> variables; ///< For its environment.
    bool console = false; ///< PowerShell or cmd.exe.
    bool hidden = false;
    std::filesystem::path script; ///< Is written before the start; empty if there is none.
    std::string scriptText;       ///< Its bytes.
};

/// Throws a std::wstring with the reason if the tool cannot be started now.
Call Prepare(const Tool& tool, const Values& values);

/// Where its icon can be, the best place first, see LoadToolIcon(): the chosen one, then that of the program, of PowerShell
/// or of cmd.exe. A place that lacks the value of a placeholder is left out.
std::vector<std::wstring> IconPlaces(const Tool& tool, const Values& values);

/// For the program of a project, see ProgramPath(), as the debugger of C++Builder starts it: with the parameters, the
/// working directory and the environment variables of its options. Throws likewise.
Call PrepareRun(const Project& project, const std::vector<Property>& evaluated);

/// For the text of a batch file without placeholders, in a hidden console.
Call PrepareBatch(const std::wstring& script, const std::wstring& folder);

/// The command of PowerShell or cmd.exe with the values in it, to be looked at. They are as the script gets them, but
/// Prepare() does not write them into it. Throws likewise.
std::wstring Resolve(const Tool& tool, const Values& values);

/// Returns the reason if that fails, otherwise an empty string. It does not wait for the end.
///
/// @param process  Gets the handle of the program, which the caller closes, or nullptr if there is none, as when the user
///                 did not allow the start. Not for a console.
std::wstring Start(HWND owner, const Call& call, HANDLE* process = nullptr);

/// Likewise for a console, with a say in how it is started. The caller closes the handles.
std::wstring StartConsole(const Call& call, DWORD flags, STARTUPINFOW& startup, PROCESS_INFORMATION& process);

} // namespace tools
