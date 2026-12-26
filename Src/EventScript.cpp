#include "EventScript.h"

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <optional>
#include <utility>

#include "BdsLib.h"
#include "MsBuild.h"

namespace events {
namespace {

/// Replaces the macros like MSBuild, also "%25" by a percent sign afterwards.
///
/// @param unknown  Gets the names of those without a value.
std::wstring Expand(const std::wstring& text, const tools::Values& values, std::vector<std::wstring>* unknown)
{
    std::wstring result;
    for (size_t position = 0;;) {
        const size_t begin = text.find(L"$(", position);
        const size_t end   = begin == std::wstring::npos ? begin : text.find(L')', begin);
        if (end == std::wstring::npos) {
            result += text.substr(position);
            return msbuild::Unescape(std::move(result));
        }
        result += text.substr(position, begin - position);
        const std::wstring name = text.substr(begin + 2, end - begin - 2);
        const std::optional<std::wstring> value = values(name);
        result += value.value_or(L"");
        if (!value && unknown && std::ranges::find(*unknown, name) == unknown->end()) {
            unknown->push_back(name);
        }
        position = end + 1;
    }
}

} // namespace

const std::vector<tools::Placeholder>& Macros()
{
    static const std::vector<tools::Placeholder> macros{
        {L"PROJECTPATH", L"File of the project", nullptr},
        {L"PROJECTDIR", L"Its folder, without a backslash at the end", nullptr},
        {L"PROJECTNAME", L"Its name without the extension", nullptr},
        {L"PROJECTFILENAME", L"Its name with the extension", nullptr},
        {L"PROJECTEXT", L"Its extension with the dot", nullptr},
        {},
        {L"OUTPUTPATH", L"File that is built", nullptr},
        {L"OUTPUTDIR", L"Its folder, with a backslash at the end", nullptr},
        {L"OUTPUTNAME", L"Its name without the extension", nullptr},
        {L"OUTPUTFILENAME", L"Its name with the extension", nullptr},
        {L"OUTPUTEXT", L"Its extension with the dot", nullptr},
        {},
        {L"INPUTPATH", L"File of the project", nullptr},
        {L"INPUTDIR", L"Its folder, with a backslash at the end", nullptr},
        {L"INPUTNAME", L"Its name without the extension", nullptr},
        {L"INPUTFILENAME", L"Its name with the extension", nullptr},
        {L"INPUTEXT", L"Its extension with the dot", nullptr},
        {},
        {L"Config", L"Configuration", nullptr},
        {L"Platform", L"Platform", nullptr},
        {L"DEFINES", L"Defines", nullptr},
        {L"INCLUDEPATH", L"Folders with headers", nullptr},
        {L"BDS", L"Folder of C++Builder", nullptr},
        {L"SystemRoot", L"Folder of Windows", nullptr},
    };
    return macros;
}

tools::Values Values(const Project& project, const std::vector<Property>& evaluated)
{
    std::vector<Property> values;
    const auto addFile = [&values](const std::wstring& name, const std::filesystem::path& file, bool backslash) {
        std::wstring folder = file.parent_path().wstring();
        if (backslash && !folder.empty() && !folder.ends_with(L'\\')) {
            folder += L'\\';
        }
        values.push_back({name + L"PATH", file.wstring()});
        values.push_back({name + L"DIR", std::move(folder)});
        values.push_back({name + L"NAME", file.stem().wstring()});
        values.push_back({name + L"FILENAME", file.filename().wstring()});
        values.push_back({name + L"EXT", file.extension().wstring()});
    };
    addFile(L"PROJECT", project.path, false);
    addFile(L"INPUT", project.path, true);
    addFile(L"OUTPUT", TargetPath(project, evaluated), true);
    values.push_back({L"MSBuildProjectName", project.path.stem().wstring()});
    values.push_back({L"MSBuildProjectDirectory", project.path.parent_path().wstring()});
    values.push_back({L"MSBuildProjectFullPath", project.path.wstring()});
    std::ranges::copy(evaluated, std::back_inserter(values));
    return [values = std::move(values)](const std::wstring& name) -> std::optional<std::wstring> {
        const auto found = std::ranges::find_if(values, [&name](const Property& value) { return EqualNoCase(value.name, name); });
        if (found != values.end()) {
            return found->value;
        }
        std::wstring variable = EnvironmentVariable(name.c_str());
        return variable.empty() ? std::nullopt : std::optional(std::move(variable));
    };
}

std::wstring Resolve(const std::wstring& commands, const tools::Values& values)
{
    std::vector<std::wstring> unknown;
    const std::wstring text = Expand(commands, values, &unknown);
    std::wstring remarks;
    for (const std::wstring& name : unknown) {
        remarks += L"rem $(" + name + L") has no known value, so it is empty.\n";
    }
    return remarks + text;
}

tools::Call Prepare(const std::wstring& commands, const tools::Values& values, std::wstring_view event)
{
    // C++Builder joins the lines, so that each one runs only if the one before has not failed.
    std::wstring line;
    for (const std::wstring& command : msbuild::SplitList(Expand(commands, values, nullptr), L'\n')) {
        line += (line.empty() ? L"" : L"&&") + command;
    }
    if (line.empty()) {
        throw std::wstring(L"There are no commands.");
    }
    const std::wstring folder = values(event == L"PreLinkEvent" ? L"OUTPUTDIR" : L"PROJECTDIR").value_or(L"");
    const std::wstring bds = values(L"BDS").value_or(L"");
    tools::Call call = tools::PrepareBatch(line + L'\n', folder);
    if (!bds.empty()) {
        call.variables.emplace_back(L"BDS", bds); // as rsvars.bat sets it before a build
    }
    return call;
}

} // namespace events
