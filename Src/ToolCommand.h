#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/// A program or a command line that the user has added to the menu Tools.
struct Tool {
    enum class Kind {
        Program,    ///< Anything that Windows can start or open.
        PowerShell, ///< A script or commands for Windows PowerShell.
        Cmd,        ///< A batch file or commands for cmd.exe.
    };
    enum class Window {
        Normal,
        KeepOpen, ///< The console stays after the end; not for a program.
        Hidden,
    };

    std::wstring name;
    Kind kind = Kind::Program;
    std::wstring command;   ///< This one and the next two can have placeholders, such as "$(File)".
    std::wstring arguments;
    std::wstring folder;    ///< Where it starts; empty for the folder of the project or else of the file.
    Window window = Window::Normal;
    bool saveFirst = true;  ///< Writes all changed files before.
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
};

/// Throws a std::wstring with the reason if the tool cannot be started now.
Call Prepare(const Tool& tool, const Values& values);

/// Returns the reason if that fails, otherwise an empty string. It does not wait for the end.
std::wstring Start(HWND owner, const Call& call);

} // namespace tools
