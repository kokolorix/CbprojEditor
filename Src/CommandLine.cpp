#include "CommandLine.h"

#include <algorithm>
#include <format>

#include "Project.h"

namespace {

namespace fs = std::filesystem;

fs::path FullPath(const std::wstring& path)
{
    std::error_code error;
    const fs::path full = fs::absolute(path, error);
    return (error ? fs::path(path) : full).lexically_normal();
}

bool IsGroup(const fs::path& file)
{
    return EqualNoCase(file.extension().native(), L".groupproj");
}

bool IsProject(const fs::path& file)
{
    return EqualNoCase(file.extension().native(), L".cbproj");
}

/// A number from 1, or nothing.
std::optional<size_t> Number(const std::wstring& text)
{
    if (text.empty() || text.size() > 9 || !std::ranges::all_of(text, [](wchar_t c) { return c >= L'0' && c <= L'9'; })) {
        return std::nullopt;
    }
    const size_t number = std::stoul(text);
    return number > 0 ? std::optional(number) : std::nullopt;
}

} // namespace

CommandLine CommandLine::Parse(const std::vector<std::wstring>& arguments)
{
    CommandLine result;
    const auto fail = [&result](std::wstring error) {
        if (result.error.empty()) {
            result.error = std::move(error);
        }
    };
    const auto show = [&](const std::wstring& path) {
        if (!result.file.empty()) {
            fail(L"Only one file can be shown, but there is a second one: " + path);
        }
        result.file = FullPath(path);
    };

    for (size_t i = 0; i < arguments.size(); ++i) {
        const std::wstring& argument = arguments[i];
        if (argument.empty()) {
            continue;
        }
        if (argument == L"/?") {
            result.help = true;
            continue;
        }
        if (argument.front() != L'-') {
            if (const fs::path path = FullPath(argument); IsGroup(path) || IsProject(path)) {
                result.files.push_back(path);
            } else {
                show(argument);
            }
            continue;
        }

        // "--name value" or "--name=value"
        const size_t start = argument.starts_with(L"--") ? 2 : 1;
        const size_t equal = argument.find(L'=');
        const std::wstring name = argument.substr(start, equal == std::wstring::npos ? equal : equal - start);
        if (EqualNoCase(name, L"help") || EqualNoCase(name, L"h") || name == L"?") {
            result.help = true;
            continue;
        }
        const bool path = EqualNoCase(name, L"group") || EqualNoCase(name, L"project") || EqualNoCase(name, L"file");
        const bool line = EqualNoCase(name, L"line");
        if (!path && !line && !EqualNoCase(name, L"column")) {
            fail(L"Unknown option: " + argument);
            continue;
        }
        std::wstring value;
        if (equal != std::wstring::npos) {
            value = argument.substr(equal + 1);
        } else if (i + 1 < arguments.size()) {
            value = arguments[++i];
        }
        if (value.empty()) {
            fail(L"The value is missing: " + argument);
        } else if (!path) {
            std::optional<size_t>& number = line ? result.line : result.column;
            number = Number(value);
            if (!number) {
                fail(std::format(L"This is not a {}: {}", line ? L"line" : L"column", value));
            }
        } else if (EqualNoCase(name, L"group")) {
            result.files.push_back(FullPath(value));
        } else if (EqualNoCase(name, L"project")) {
            result.project = FullPath(value);
        } else {
            show(value);
        }
    }

    // Without a group the project is what to open.
    if (!result.project.empty() && std::ranges::none_of(result.files, [&result](const fs::path& file) {
            return IsGroup(file) || EqualNoCase(file.native(), result.project.native());
        })) {
        result.files.push_back(result.project);
    }
    if (result.column && !result.line) {
        fail(L"A column needs a line.");
    }
    if (result.line && result.file.empty()) {
        fail(L"A line needs a file.");
    }
    return result;
}

std::vector<std::wstring> CommandLine::Arguments() const
{
    std::vector<std::wstring> arguments;
    for (const fs::path& path : files) {
        arguments.insert(arguments.end(), {L"--group", path.native()});
    }
    if (!project.empty()) {
        arguments.insert(arguments.end(), {L"--project", project.native()});
    }
    if (!file.empty()) {
        arguments.insert(arguments.end(), {L"--file", file.native()});
    }
    if (line) {
        arguments.insert(arguments.end(), {L"--line", std::to_wstring(*line)});
    }
    if (column) {
        arguments.insert(arguments.end(), {L"--column", std::to_wstring(*column)});
    }
    return arguments;
}

const wchar_t* CommandLine::Usage()
{
    return L"CbprojEditor [group or projects] [file] [options]\n\n"
           L"--group <file>\tthe .groupproj to open\n"
           L"--project <file>\tthe .cbproj to open, or to go to in the group\n"
           L"--file <file>\tthe file to show\n"
           L"--line <number>\tthe line in it, from 1\n"
           L"--column <number>\tthe column, from 1\n\n"
           L"If the group or the projects are open already, that window goes to the file.";
}
