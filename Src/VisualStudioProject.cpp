#include "VisualStudioProject.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <regex>
#include <set>

#include "BdsLib.h"
#include "Project.h"
#include "TextFile.h"

#pragma comment(lib, "bcrypt.lib")

namespace fs = std::filesystem;

namespace vs {
namespace {

constexpr wchar_t kNamespace[] = L"http://schemas.microsoft.com/developer/msbuild/2003";
constexpr char kUtf8Mark[] = "\xEF\xBB\xBF";

using List = std::vector<std::wstring>;

bool In(std::wstring_view text, std::initializer_list<const wchar_t*> list)
{
    return std::ranges::any_of(list, [text](const wchar_t* entry) { return EqualNoCase(text, entry); });
}

bool IsTrue(std::wstring_view text)
{
    return EqualNoCase(text, L"true");
}

const wchar_t* TrueOrFalse(bool value)
{
    return value ? L"true" : L"false";
}

bool IsNumber(const std::wstring& text)
{
    return !text.empty() && text.size() < 10 &&
           std::ranges::all_of(text, [](wchar_t c) { return c >= L'0' && c <= L'9'; });
}

bool IsRooted(std::wstring_view path)
{
    return path.starts_with(L'\\') || path.starts_with(L'/') || (path.size() > 1 && path[1] == L':');
}

std::wstring WithoutSlash(std::wstring path)
{
    path.erase(path.find_last_not_of(L'\\') + 1);
    return path;
}

std::wstring FileName(const std::wstring& path)
{
    return path.substr(path.find_last_of(L"\\/") + 1);
}

size_t ExtensionAt(const std::wstring& path)
{
    const size_t dot   = path.rfind(L'.');
    const size_t slash = path.find_last_of(L"\\/");
    return dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash) ? path.size() : dot;
}

std::wstring WithExtension(const std::wstring& path, const wchar_t* extension)
{
    return path.substr(0, ExtensionAt(path)) + extension;
}

bool HasExtension(const std::wstring& path, std::initializer_list<const wchar_t*> extensions)
{
    return In(path.substr(ExtensionAt(path)), extensions);
}

/// The entries of a list, each one once, without references to the list that it extends.
List Entries(const std::wstring& text)
{
    List result;
    for (std::wstring& entry : msbuild::SplitList(text)) {
        if (!In(entry, {L"$(IncludePath)", L"$(LibraryPath)", L"$(Defines)", L"$(ILINK_LibraryPath)"}) &&
            !Contains(result, entry)) {
            result.push_back(std::move(entry));
        }
    }
    return result;
}

/// Without those that are nothing but a macro.
List WithoutMacros(List entries)
{
    std::erase_if(entries, [](const std::wstring& entry) {
        return entry.starts_with(L"$(") && entry.find(L')') == entry.size() - 1;
    });
    return entries;
}

/// A folder of C++Builder that the toolset searches anyway.
bool IsStandardFolder(const std::wstring& path)
{
    static const std::wregex pattern(
        LR"(\$\(BDS\)\\include(\\(dinkumware64|dinkumware|windows(\\(crtl|sdk|rtl|vcl|fmx))?|boost_\d+_\d+))?)"
        LR"(|\$\(BDS\)\\lib\\(win32c?|win64x?)\\(debug|release)(\\psdk)?)"
        LR"(|\$\(BDSCOMMONDIR\)\\(hpp|dcp|lib)(\\.*)?)",
        std::regex::icase);
    return std::regex_match(WithoutSlash(path), pattern);
}

/// The project as C++Builder sees it in one configuration, but with the folders of the installation
/// and the files of the build as macros.
msbuild::Values Globals(const Configuration& configuration, const std::wstring& file = {})
{
    msbuild::Values globals{{L"Config", configuration.name},
                            {L"Platform", configuration.bdsPlatform},
                            {L"BDS", L"$(BDS)"},
                            {L"BDSINCLUDE", L"$(BDS)\\include"},
                            {L"BDSLIB", L"$(BDS)\\lib"},
                            {L"BDSBIN", L"$(BDS)\\bin"},
                            {L"BDSCOMMONDIR", L"$(BDSCOMMONDIR)"},
                            {L"BDSPROJECTSDIR", L"$(BDSPROJECTSDIR)"}};
    for (const wchar_t* what : {L"PROJECT", L"INPUT", L"OUTPUT"}) {
        for (const wchar_t* part : {L"PATH", L"DIR", L"NAME", L"FILENAME", L"EXT"}) {
            const std::wstring name = std::wstring(what) + part;
            globals.emplace(name, L'<' + name + L'>'); // see EventCommand()
        }
    }
    if (!file.empty()) {
        globals.emplace(L"FileToCompile", file);
    }
    return globals;
}

struct Evaluated {
    const Configuration* configuration = nullptr;
    std::unique_ptr<msbuild::Evaluation> project;
    bcb::Switches switches;
    List staticLibraries;
    /// The sources with settings of their own, by their name in the project.
    struct File {
        std::unique_ptr<msbuild::Evaluation> project;
        std::wstring compilerSwitches;
    };
    std::map<std::wstring, File, msbuild::LessNoCase> files;

    std::wstring Get(std::wstring_view name) const { return project->Property(name); }
    bool Is(std::wstring_view name) const { return IsTrue(Get(name)); }
};

/// What the compiler needs, for a configuration or a single file.
struct CompilerSettings {
    List includes;
    List defines;
    std::wstring precompiledHeader;
    std::wstring switches;
    std::wstring moreSwitches;
};

struct ResourceSettings {
    std::wstring compiler;
    std::wstring includes;
    std::wstring defines;
};

/// A file in the project.
struct Entry {
    std::wstring type;
    std::wstring include;
    std::wstring folder;  ///< The ID of the virtual folder.
    std::wstring details; ///< Its elements as text.
};

/// The text of an MSBuild file, line by line.
class Lines {
public:
    void Add(std::wstring_view line) { (text_ += line) += L"\r\n"; }
    /// An element with a text; nothing if that is empty.
    void Add(size_t depth, std::wstring_view name, std::wstring_view value)
    {
        if (!value.empty()) {
            Add(std::wstring(depth * 2, L' ') +
                std::format(L"<{0}>{1}</{0}>", name, Replace(xml::Escape(value), L"\n", L"\r\n")));
        }
    }
    const std::wstring& Text() const { return text_; }

private:
    std::wstring text_;
};

class Maker {
public:
    Maker(const Context& context, const Source& source, const std::vector<Reference>& references)
        : context_(context), source_(source), references_(references), directory_(source.path.parent_path()),
          stem_(source.path.stem().wstring()), configurations_(source.configurations)
    {
    }

    ProjectFiles Make();

private:
    void Evaluate();
    void EvaluateForToolset();
    std::wstring Obstacle() const;
    std::wstring Obstacle(const Evaluated& project) const;
    std::wstring LeaveOutPlatforms();
    const Evaluated& First() const { return evaluated_.front(); }
    const Evaluated* Find(const std::wstring& configuration, const std::wstring& platform) const;
    std::vector<const Evaluated*> WithFallbacks(const Evaluated& project) const;

    std::wstring ProjectPath(const std::wstring& path) const;
    List Folders(const std::wstring& list) const;
    std::wstring FolderExpression(const std::wstring& path) const;
    std::wstring FromSettings(const std::wstring& path) const;
    std::wstring OutputFolder(const Evaluated& project) const;
    bool Exists(const std::wstring& path) const;
    std::wstring WithName(const std::wstring& text) const { return Replace(text, L"{name}", stem_); }
    static std::wstring If(const Configuration& configuration)
    {
        return std::format(L"Condition=\"'$(Configuration)|$(Platform)'=='{}'\"", configuration.Key());
    }

    CompilerSettings Compiler(const msbuild::Evaluation& project, const Configuration& configuration,
                              const std::wstring& switches) const;
    ResourceSettings Resources(const msbuild::Evaluation& project) const;
    std::wstring EventCommand(std::wstring command) const;

    std::wstring Comment(const std::wstring& kind = {}) const;
    void AddHead(Lines& lines, const wchar_t* kind) const;
    void AddUserProperties(Lines& lines) const;
    void AddOutput(Lines& lines, Evaluated& project);
    void AddDelphi(Lines& lines, const Evaluated& project) const;
    void AddPackages(Lines& lines, Evaluated& project);
    void AddVersion(Lines& lines, const Evaluated& project) const;
    void AddTools(Lines& lines, const Evaluated& project) const;
    void AddBuildLog(Lines& lines) const;
    std::wstring ToolsetProject();
    std::wstring BuiltInMakefile() const;
    std::string MakefileProject() const;

    void CollectEntries();
    void AddEntry(const wchar_t* type, const std::wstring& include, const msbuild::Item& item,
                  const std::wstring& details = {});
    void AddCompanions(const msbuild::Item& item, std::initializer_list<const wchar_t*> extensions);
    std::wstring SourceDetails(const msbuild::Item& item) const;
    std::wstring ResourceDetails(const msbuild::Item& item) const;
    std::wstring EntriesText() const;
    std::wstring ReferencesText() const;
    std::string Filters() const;

    const Context& context_;
    const Source& source_;
    const std::vector<Reference>& references_;
    const fs::path directory_;
    const std::wstring stem_;
    std::vector<Configuration> configurations_; ///< Those that are generated.
    std::vector<Evaluated> evaluated_; ///< In the order of the configurations.
    std::vector<Evaluated> others_;    ///< Of a platform that is not generated.
    std::wstring appType_;
    std::wstring pchHeader_;
    std::vector<Entry> entries_;
    std::set<std::wstring, msbuild::LessNoCase> known_; ///< The names in the entries.
    std::vector<std::wstring> notes_;
};

void Maker::Evaluate()
{
    const auto evaluate = [this](const Configuration& configuration) {
        return Evaluated{.configuration = &configuration,
                         .project       = std::make_unique<msbuild::Evaluation>(context_.files, source_.path,
                                                                          Globals(configuration), true)};
    };
    for (const Configuration& configuration : source_.configurations) {
        evaluated_.push_back(evaluate(configuration));
    }
    // Also without this platform, its lists of libraries may be the only ones, see WithFallbacks().
    static const Configuration win32[]{{L"Debug", L"Win32", L"Win32"}, {L"Release", L"Win32", L"Win32"}};
    if (!Find(L"Debug", L"Win32")) {
        for (const Configuration& configuration : win32) {
            others_.push_back(evaluate(configuration));
        }
    }
    appType_ = First().Get(L"AppType");
    if (const auto headers = First().project->Items(L"PCHCompile"); !headers.empty()) {
        pchHeader_ = headers.front().include;
    }
}

/// Reads what costs more time, once it is clear that the toolset can build the project.
void Maker::EvaluateForToolset()
{
    for (Evaluated& project : evaluated_) {
        const Configuration& configuration = *project.configuration;
        project.switches = context_.switches.Read(source_.path, configuration.name, configuration.bdsPlatform);
        for (const wchar_t* type : {L"CppCompile", L"ResourceCompile"}) {
            for (const msbuild::Item& item : project.project->Items(type)) {
                if (!IsTrue(item.Metadata(L"OptionOverrides"))) {
                    continue;
                }
                Evaluated::File file;
                file.project = std::make_unique<msbuild::Evaluation>(context_.files, source_.path,
                                                                     Globals(configuration, item.include), false);
                if (HasExtension(item.include, {L".cpp", L".cc", L".cxx", L".c"})) {
                    file.compilerSwitches = context_.switches
                                                .Read(source_.path, configuration.name, configuration.bdsPlatform,
                                                      item.include)
                                                .compiler;
                }
                project.files.insert_or_assign(item.include, std::move(file));
            }
        }
    }
}

/// Why the toolset cannot build the project on any platform; empty if it can.
std::wstring Maker::Obstacle() const
{
    const std::wstring projectType = First().Get(L"ProjectType");
    const std::wstring framework   = First().Get(L"FrameworkType");
    if (context_.settings.toolset.empty()) {
        return L"no platform toolset is set";
    }
    if (!In(appType_, {L"Application", L"Package", L"StaticLibrary", L"Library", L"Console"})) {
        return L"AppType " + appType_;
    }
    // AppType decides: a service with the project type Console is built as an application.
    if ((EqualNoCase(appType_, L"Library") && !In(projectType, {L"Library", L"CppDynamicLibrary"})) ||
        (EqualNoCase(appType_, L"Application") &&
         !In(projectType, {L"", L"CppVCLApplication", L"Application", L"Console"})) ||
        (EqualNoCase(appType_, L"StaticLibrary") && !EqualNoCase(projectType, L"CppStaticLibrary"))) {
        return L"ProjectType " + projectType;
    }
    if (!In(framework, {L"", L"VCL", L"None"})) {
        return L"framework " + framework;
    }
    if (EqualNoCase(framework, L"None") && EqualNoCase(appType_, L"Application")) {
        return L"application without the VCL";
    }
    if (First().project->Items(L"CppCompile").empty()) {
        return L"no C++ sources";
    }
    return {};
}

/// Likewise, but only on the platform of this configuration.
std::wstring Maker::Obstacle(const Evaluated& project) const
{
    if (std::ranges::any_of(project.project->Items(L"DelphiCompile"), [](const msbuild::Item& item) {
            return !HasExtension(item.include, {L".pas"});
        })) {
        return L"DelphiCompile without .pas";
    }
    if (!project.project->Items(L"LibFiles").empty() || !project.project->Items(L"DefFile").empty()) {
        return L"library or .def files";
    }
    if (project.configuration->bdsPlatform == L"Win32" &&
        !EqualNoCase(project.Get(L"BCC_UseClassicCompiler"), L"false")) {
        return L"classic compiler bcc32";
    }
    return {};
}

const Evaluated* Maker::Find(const std::wstring& configuration, const std::wstring& platform) const
{
    for (const std::vector<Evaluated>* projects : {&evaluated_, &others_}) {
        for (const Evaluated& project : *projects) {
            if (project.configuration->name == configuration && project.configuration->platform == platform) {
                return &project;
            }
        }
    }
    return nullptr;
}

/// The configurations whose list of libraries is taken if the one of the project itself is empty, as C++Builder
/// often keeps it for one only. The project itself is the first.
std::vector<const Evaluated*> Maker::WithFallbacks(const Evaluated& project) const
{
    const Configuration& own = *project.configuration;
    const std::wstring other = own.name == L"Debug" ? L"Release" : L"Debug";
    std::vector<const Evaluated*> result{&project};
    for (const Evaluated* candidate : {Find(other, own.platform), Find(own.name, L"Win32"), Find(other, L"Win32")}) {
        if (candidate && std::ranges::find(result, candidate) == result.end()) {
            result.push_back(candidate);
        }
    }
    return result;
}

/// Relative to the project; what begins with a macro stays. A folder of the user becomes one again, so that
/// the file is the same for all users.
std::wstring Maker::ProjectPath(const std::wstring& path) const
{
    if (path.starts_with(L"$(") || !IsRooted(path)) {
        return path;
    }
    for (const wchar_t* variable : {L"LOCALAPPDATA", L"APPDATA"}) {
        const std::wstring folder = WithoutSlash(EnvironmentVariable(variable)) + L'\\';
        const auto below = [&folder](const std::wstring& text) {
            return folder.size() > 1 && EqualNoCase(std::wstring_view(text).substr(0, folder.size()), folder);
        };
        if (below(path) && !below(directory_.native())) {
            return std::format(L"$({})\\{}", variable, path.substr(folder.size()));
        }
    }
    return RelativePath(directory_, path);
}

List Maker::Folders(const std::wstring& list) const
{
    List result;
    for (const std::wstring& entry : Entries(list)) {
        if (!entry.starts_with(L'\\')) {
            result.push_back(WithoutSlash(ProjectPath(entry)));
        }
    }
    return result;
}

/// A folder without ".." in it, which MSBuild makes when it reads the project.
std::wstring Maker::FolderExpression(const std::wstring& path) const
{
    const std::wstring folder = WithoutSlash(path);
    return IsRooted(folder) || folder.starts_with(L"$(")
               ? folder + L'\\'
               : std::format(L"$([System.IO.Path]::GetFullPath('$(MSBuildProjectDirectory)\\{}\\'))", folder);
}

/// A path in the settings, as an expression in the project.
std::wstring Maker::FromSettings(const std::wstring& path) const
{
    if (IsRooted(path) || path.starts_with(L"$(")) {
        return path;
    }
    const std::wstring folder = RelativePath(directory_, context_.settings.folder);
    return IsRooted(folder) ? folder + L'\\' + path : L"$(MSBuildProjectDirectory)\\" + folder + L'\\' + path;
}

std::wstring Maker::OutputFolder(const Evaluated& project) const
{
    const std::wstring folder = project.Get(L"FinalOutputDir");
    return WithoutSlash(ProjectPath(
        folder.empty() ? L".\\" + project.configuration->bdsPlatform + L'\\' + project.configuration->name : folder));
}

bool Maker::Exists(const std::wstring& path) const
{
    std::error_code error;
    return fs::exists(directory_ / path, error);
}

CompilerSettings Maker::Compiler(const msbuild::Evaluation& project, const Configuration& configuration,
                                 const std::wstring& switches) const
{
    CompilerSettings result;
    for (const std::wstring& folder : Entries(project.Property(L"IncludePath") + L';' + project.Property(L"BCC_IncludePath"))) {
        if (!IsStandardFolder(folder) && !folder.starts_with(L'\\')) {
            result.includes.push_back(WithoutSlash(ProjectPath(folder)));
        }
    }
    result.defines = Entries(project.Property(L"BCC_Defines") + L';' + project.Property(L"Defines"));
    std::erase_if(result.defines,
                  [](const std::wstring& define) { return In(define, {L"_DEBUG", L"NDEBUG", L"$(BCC_Defines)"}); });
    if (!EqualNoCase(project.Property(L"BCC_PCHUsage"), L"None")) {
        result.precompiledHeader = pchHeader_.empty() ? project.Property(L"BCC_PCHName_Clang") : pchHeader_;
    }
    result.switches = switches;
    if (switches.empty() && configuration.bdsPlatform == L"Win32" &&
        IsTrue(project.Property(L"BCC_ExternalTypeFilesClang"))) {
        result.moreSwitches = L"-fborland-define-external-types";
    }
    if (const List own = msbuild::SplitList(project.Property(L"BCC_UserSuppliedOptions"), L'\0'); !own.empty()) {
        result.moreSwitches += (result.moreSwitches.empty() ? L"" : L" ") + own.front();
    }
    return result;
}

ResourceSettings Maker::Resources(const msbuild::Evaluation& project) const
{
    List defines = Entries(project.Property(L"Defines") + L';' + project.Property(L"BRCC_Defines"));
    std::erase_if(defines, [](const std::wstring& define) { return In(define, {L"_DEBUG", L"NDEBUG"}); });
    return {EqualNoCase(project.Property(L"BRCC_CompilerToUse"), L"rc") ? L"rc" : L"brcc32",
            Join(Folders(project.Property(L"BRCC_IncludePath") + L';' + project.Property(L"IncludePath")), L";"),
            Join(defines, L";")};
}

/// The command of a build event with the macros of Visual Studio.
std::wstring Maker::EventCommand(std::wstring command) const
{
    // A program that is a project of the group is called in one configuration, but built in the current one.
    static const std::wregex output(LR"(\\(Win32|Win64x?)\\(Debug|Release)\\)", std::regex::icase);
    std::wstring result;
    auto begin = command.cbegin();
    for (std::wsregex_iterator it(command.cbegin(), command.cend(), output), end; it != end; ++it) {
        const std::wstring_view rest(&*command.cbegin() + it->position() + it->length(),
                                     command.size() - static_cast<size_t>(it->position() + it->length()));
        size_t length = std::min(rest.find_first_of(L" \t\r\n\"'"), rest.size());
        if (length > 4 && EqualNoCase(rest.substr(length - 4, 4), L".exe")) {
            length -= 4;
        }
        if (Contains(context_.tools, rest.substr(0, length))) {
            result.append(begin, (*it)[2].first);
            result += L"$(Configuration)";
            begin = (*it)[2].second;
        }
    }
    result.append(begin, command.cend());

    const std::pair<const wchar_t*, std::wstring> macros[] = {
        {L"<PROJECTPATH>", L"$(MSBuildProjectDirectory)\\" + stem_ + L".cbproj"},
        {L"<INPUTPATH>", L"$(MSBuildProjectDirectory)\\" + stem_ + L".cbproj"},
        {L"<PROJECTDIR>", L"$(MSBuildProjectDirectory)\\"},
        {L"<INPUTDIR>", L"$(MSBuildProjectDirectory)\\"},
        {L"<PROJECTNAME>", stem_},
        {L"<INPUTNAME>", stem_},
        {L"<PROJECTFILENAME>", stem_ + L".cbproj"},
        {L"<INPUTFILENAME>", stem_ + L".cbproj"},
        {L"<PROJECTEXT>", L".cbproj"},
        {L"<INPUTEXT>", L".cbproj"},
        {L"<OUTPUTPATH>", L"$(TargetPath)"},
        {L"<OUTPUTDIR>", L"$(OutDir)"},
        {L"<OUTPUTNAME>", L"$(TargetName)"},
        {L"<OUTPUTFILENAME>", L"$(TargetFileName)"},
        {L"<OUTPUTEXT>", L"$(TargetExt)"},
    };
    for (const auto& [macro, replacement] : macros) {
        result = Replace(std::move(result), macro, replacement);
    }
    // The Studio writes a stray carriage return before the "&&" that joins two lines. It is read as the end
    // of the line, and no line can begin with "&&".
    result = Replace(std::move(result), L"\n&&", L"&&");
    const List trimmed = msbuild::SplitList(result, L'\0');
    return trimmed.empty() ? std::wstring() : trimmed.front();
}

std::wstring Maker::Comment(const std::wstring& kind) const
{
    return L"<!-- " + FromUtf8(kGeneratedBy) + L" from " + Replace(stem_, L"--", L"- -") + L".cbproj" + kind +
           L". Change that file, not this one, and generate it again. -->";
}

void Maker::AddHead(Lines& lines, const wchar_t* kind) const
{
    lines.Add(L"<?xml version=\"1.0\" encoding=\"utf-8\"?>");
    lines.Add(Comment(L", " + std::wstring(kind)));
    lines.Add(std::format(L"<Project DefaultTargets=\"Build\" xmlns=\"{}\">", kNamespace));
    lines.Add(L"  <ItemGroup Label=\"ProjectConfigurations\">");
    for (const Configuration& configuration : configurations_) {
        lines.Add(std::format(L"    <ProjectConfiguration Include=\"{}\">", configuration.Key()));
        lines.Add(3, L"Configuration", configuration.name);
        lines.Add(3, L"Platform", configuration.platform);
        lines.Add(L"    </ProjectConfiguration>");
    }
    lines.Add(L"  </ItemGroup>");
    lines.Add(L"  <PropertyGroup Label=\"Globals\">");
    lines.Add(2, L"VCProjectVersion", L"18.0");
    lines.Add(2, L"ProjectGuid", source_.guid);
    lines.Add(2, L"Keyword", L"Win32Proj");
    lines.Add(2, L"ProjectName", source_.name);
    lines.Add(2, L"RootNamespace", source_.name);
}

void Maker::AddUserProperties(Lines& lines) const
{
    for (const auto& [name, value] : context_.settings.properties) {
        lines.Add(2, name, WithName(value));
    }
}

void Maker::AddDelphi(Lines& lines, const Evaluated& project) const
{
    if (project.project->Items(L"DelphiCompile").empty()) {
        return;
    }
    const auto list = [&](const std::wstring& text) { return Join(WithoutMacros(Entries(text)), L";"); };
    lines.Add(2, L"BcbDccDefines", list(project.Get(L"DCC_Define") + L';' + project.Get(L"Defines")));
    lines.Add(2, L"BcbDccNamespaces", list(project.Get(L"DCC_Namespace")));
    lines.Add(2, L"BcbDccUsePackages", list(project.Get(L"DCC_UsePackage")));
    List folders;
    for (const std::wstring& folder : WithoutMacros(Entries(project.Get(L"DCC_UnitSearchPath")))) {
        if (!IsStandardFolder(folder)) {
            folders.push_back(WithoutSlash(ProjectPath(folder)));
        }
    }
    lines.Add(2, L"BcbDccSearchPath", Join(folders, L";"));
    lines.Add(2, L"BcbDccDebugInfo", TrueOrFalse(project.Is(L"DCC_DebugInfoInExe")));
    for (const auto& [name, property] : {std::pair{L"BcbDccOptimize", L"DCC_Optimize"},
                                         std::pair{L"BcbDccHints", L"DCC_Hints"},
                                         std::pair{L"BcbDccWarnings", L"DCC_Warnings"}}) {
        if (const std::wstring value = project.Get(property); In(value, {L"true", L"false"})) {
            lines.Add(2, name, TrueOrFalse(IsTrue(value)));
        }
    }
    if (const std::wstring output = project.Get(L"DCC_CBuilderOutput"); !EqualNoCase(output, L"All")) {
        lines.Add(2, L"BcbDccCBuilderOutput", output);
    }
    lines.Add(2, L"BcbDccAdditionalOptions", project.Get(L"DCC_AdditionalSwitches"));
}

void Maker::AddPackages(Lines& lines, Evaluated& project)
{
    const std::wstring key = project.configuration->Key();
    if (EqualNoCase(appType_, L"Package")) {
        List imports;
        for (const msbuild::Item& item : project.project->Items(L"PackageImport")) {
            imports.push_back(FileName(item.include));
        }
        lines.Add(2, L"BcbLinkPackageImports", Join(imports, L" "));
        lines.Add(2, L"BcbPackageDescription", project.Get(L"ILINK_Description"));
        lines.Add(2, L"BcbPackageType", project.Is(L"DesignOnlyPackage")    ? L"Designtime"
                                        : project.Is(L"RuntimeOnlyPackage") ? L"Runtime"
                                                                            : L"");
        return;
    }
    if (EqualNoCase(appType_, L"StaticLibrary")) {
        return;
    }
    if (project.Is(L"UsePackages")) {
        List imports;
        for (const Evaluated* candidate : WithFallbacks(project)) {
            imports = Entries(candidate->Get(L"LinkPackageImports"));
            if (imports.empty()) {
                continue;
            }
            project.staticLibraries = Entries(candidate->Get(L"LinkPackageStatics"));
            if (candidate == &project) {
                break;
            }
            if (project.configuration->platform != L"Win32" && candidate->configuration->platform == L"Win32") {
                // What Win32 links statically is a package on the other platforms.
                for (const std::wstring& library : project.staticLibraries) {
                    if (const std::wstring package = WithExtension(library, L".bpi"); !Contains(imports, package)) {
                        imports.push_back(package);
                    }
                }
                project.staticLibraries.clear();
            }
            if (candidate->configuration->name != project.configuration->name) { // that of Win32 is the usual case
                notes_.push_back(key + L" has no list of packages, that of " + candidate->configuration->Key() +
                                 L" is used");
            }
            break;
        }
        if (imports.empty()) {
            imports = {L"rtl.bpi", L"vcl.bpi"};
            notes_.push_back(key + L" has no list of packages, only rtl and vcl are used");
        }
        for (std::wstring& package : imports) {
            package += ExtensionAt(package) == package.size() ? L".bpi" : L"";
        }
        lines.Add(2, L"BcbLinkPackageImports", Join(imports, L" "));
        return;
    }
    // Without runtime packages the RTL, the VCL and all else are linked as .lib files.
    for (const Evaluated* candidate : WithFallbacks(project)) {
        List libraries = Entries(candidate->Get(L"LinkPackageStatics"));
        if (libraries.empty()) {
            libraries = Entries(candidate->Get(L"LinkPackageImports"));
        }
        for (const std::wstring& library : libraries) {
            const std::wstring name = WithExtension(FileName(library), L".lib");
            const bool standard = project.configuration->platform != L"Win32" && In(name, {L"rtl.lib", L"vcl.lib"});
            if (!standard && !Contains(project.staticLibraries, name)) { // the toolset links the standard ones itself
                project.staticLibraries.push_back(name);
            }
        }
        if (!project.staticLibraries.empty()) {
            return;
        }
    }
    notes_.push_back(key + L" has no list of static libraries, only the standard ones are used");
}

void Maker::AddVersion(Lines& lines, const Evaluated& project) const
{
    // The icon of an old working copy may be gone, then that of the first configuration is taken.
    std::wstring icon = project.Get(L"Icon_MainIcon");
    for (const std::wstring& candidate : {icon, First().Get(L"Icon_MainIcon")}) {
        if (candidate.starts_with(L"$(") || (!candidate.empty() && Exists(candidate))) {
            icon = candidate;
            break;
        }
    }
    lines.Add(2, L"Icon_MainIcon", ProjectPath(icon));
    lines.Add(2, L"Manifest_File", project.Get(L"Manifest_File"));
    lines.Add(2, L"AppDPIAwarenessMode", project.Get(L"AppDPIAwarenessMode"));
    const bool version = project.Is(L"VerInfo_IncludeVerInfo");
    lines.Add(2, L"VerInfo_IncludeVerInfo", TrueOrFalse(version));
    if (!version) {
        return;
    }
    if (const std::wstring locale = project.Get(L"VerInfo_Locale"); IsNumber(locale)) {
        lines.Add(2, L"VerInfo_Locale", std::format(L"{:04X}", std::stoi(locale)));
    }
    List numbers;
    for (const auto& [name, standard] : {std::pair{L"VerInfo_MajorVer", L"1"}, std::pair{L"VerInfo_MinorVer", L"0"},
                                         std::pair{L"VerInfo_Release", L"0"}, std::pair{L"VerInfo_Build", L"0"}}) {
        const std::wstring number = project.Get(name);
        numbers.push_back(IsNumber(number) ? number : standard);
    }
    lines.Add(2, L"VerInfo_FileVersionStr", Join(numbers, L"."));
    lines.Add(2, L"VerInfo_Keys", project.Get(L"VerInfo_Keys"));
}

/// Where the output goes and what is linked, the first part of what each configuration sets.
void Maker::AddOutput(Lines& lines, Evaluated& project)
{
    const std::wstring output  = OutputFolder(project);
    const std::wstring imports = project.Get(L"BPILibOutputDir");
    const std::wstring importOutput = imports.empty() ? output : WithoutSlash(ProjectPath(imports));
    lines.Add(L"  <PropertyGroup " + If(*project.configuration) + L">");
    lines.Add(2, L"OutDir", FolderExpression(output));
    if (!EqualNoCase(importOutput, output)) {
        lines.Add(2, L"BcbBpiOutDir", FolderExpression(importOutput));
    }
    AddDelphi(lines, project);
    AddPackages(lines, project);
    if (EqualNoCase(appType_, L"Library") && project.Is(L"ILINK_GenerateImportLibrary")) {
        lines.Add(2, L"BcbDllImportLib", L"true");
    }
    if (EqualNoCase(appType_, L"StaticLibrary")) {
        if (const std::wstring size = project.Get(L"TLIB_PageSize");
            project.configuration->platform == L"Win32" && IsNumber(size)) {
            lines.Add(2, L"BcbLibPageSize", size);
        }
    } else {
        AddVersion(lines, project);
    }
    lines.Add(L"  </PropertyGroup>");
}

/// The settings of the compilers and the linker and the build events of a configuration.
void Maker::AddTools(Lines& lines, const Evaluated& project) const
{
    const bool win32 = project.configuration->platform == L"Win32";
    const CompilerSettings compiler =
        Compiler(*project.project, *project.configuration, project.switches.compiler);
    const auto inherited = [](List entries, const wchar_t* name) {
        if (!entries.empty()) {
            entries.push_back(std::format(L"%({})", name));
        }
        return Join(entries, L";");
    };

    lines.Add(L"  <ItemDefinitionGroup " + If(*project.configuration) + L">");
    lines.Add(L"    <ClCompile>");
    lines.Add(3, L"PrecompiledHeader", compiler.precompiledHeader.empty() ? L"NotUsing" : L"Use");
    lines.Add(3, L"PrecompiledHeaderFile", compiler.precompiledHeader);
    lines.Add(3, L"AdditionalIncludeDirectories", inherited(compiler.includes, L"AdditionalIncludeDirectories"));
    lines.Add(3, L"PreprocessorDefinitions", inherited(compiler.defines, L"PreprocessorDefinitions"));
    // These two are only shown in Visual Studio, the switches decide.
    lines.Add(3, L"Optimization", project.Is(L"BCC_DisableOptimizations") ? L"Disabled"
                                  : project.Is(L"BCC_OptimizeMaximum")    ? L"Full"
                                  : project.Is(L"BCC_OptimizeForSize")    ? L"MinSpace"
                                  : project.Is(L"BCC_OptimizeForSpeed")   ? L"MaxSpeed"
                                  : project.configuration->name == L"Debug" ? L"Disabled"
                                                                            : L"MaxSpeed");
    lines.Add(3, L"DebugInformationFormat", project.Is(L"BCC_SourceDebuggingOn") ? L"ProgramDatabase" : L"None");
    lines.Add(3, L"BcbClangOptions", compiler.switches);
    lines.Add(3, L"BccAdditionalOptions", compiler.moreSwitches);
    lines.Add(L"    </ClCompile>");

    const ResourceSettings resources = Resources(*project.project);
    lines.Add(L"    <ResourceCompile>");
    lines.Add(3, L"BcbResourceCompiler", resources.compiler);
    lines.Add(3, L"AdditionalIncludeDirectories", resources.includes);
    lines.Add(3, L"PreprocessorDefinitions", resources.defines);
    lines.Add(L"    </ResourceCompile>");

    if (!EqualNoCase(appType_, L"StaticLibrary")) {
        // The toolset itself searches the folder of the import libraries, by default the output folder.
        std::wstring imports = project.Get(L"BPILibOutputDir");
        imports = imports.empty() ? OutputFolder(project) : WithoutSlash(ProjectPath(imports));
        List folders;
        for (const std::wstring& entry : Entries(project.Get(L"ILINK_LibraryPath"))) {
            const std::wstring folder = WithoutSlash(ProjectPath(entry));
            if (!IsStandardFolder(entry) && !entry.starts_with(L'\\') && !EqualNoCase(folder, imports)) {
                folders.push_back(folder);
            }
        }
        lines.Add(L"    <Link>");
        lines.Add(3, L"GenerateDebugInformation",
                  TrueOrFalse(project.Is(win32 ? L"ILINK_FullDebugInfo" : L"BCC_SourceDebuggingOn")));
        lines.Add(3, L"AdditionalLibraryDirectories", inherited(folders, L"AdditionalLibraryDirectories"));
        if (win32 || !project.Is(L"UsePackages")) {
            lines.Add(3, L"AdditionalDependencies", inherited(project.staticLibraries, L"AdditionalDependencies"));
        }
        lines.Add(3, L"BcbLinkOptions", project.switches.linker);
        if (win32) { // written even if empty, as otherwise the toolset takes its own ones
            for (const auto& [name, value] : {std::pair{L"BcbLinkStartupObjs", &project.switches.startupObjects},
                                              std::pair{L"BcbLinkObjs", &project.switches.objects},
                                              std::pair{L"BcbLinkLibsBefore", &project.switches.librariesBefore},
                                              std::pair{L"BcbLinkLibs", &project.switches.libraries}}) {
                lines.Add(std::format(L"      <{0}>{1}</{0}>", name, xml::Escape(*value)));
            }
        }
        lines.Add(L"    </Link>");
    }
    for (const wchar_t* event : {L"PreBuildEvent", L"PreLinkEvent", L"PostBuildEvent"}) {
        if (const std::wstring command = EventCommand(project.Get(event)); !command.empty()) {
            lines.Add(std::format(L"    <{}>", event));
            lines.Add(3, L"Command", command);
            lines.Add(std::format(L"    </{}>", event));
        }
    }
    lines.Add(L"  </ItemDefinitionGroup>");
}

void Maker::AddBuildLog(Lines& lines) const
{
    if (!context_.settings.buildLog.empty()) {
        lines.Add(L"  <ItemDefinitionGroup>");
        lines.Add(L"    <BuildLog>");
        lines.Add(3, L"Path", FromSettings(WithName(context_.settings.buildLog)));
        lines.Add(L"    </BuildLog>");
        lines.Add(L"  </ItemDefinitionGroup>");
    }
}

std::wstring Maker::ToolsetProject()
{
    const Settings& settings = context_.settings;
    const bool package = EqualNoCase(appType_, L"Package");
    const bool library = EqualNoCase(appType_, L"Library");
    const bool archive = EqualNoCase(appType_, L"StaticLibrary");
    const bool console = EqualNoCase(appType_, L"Console");

    Lines lines;
    AddHead(lines, package   ? L"a package"
                   : library ? L"a DLL"
                   : archive ? L"a static library"
                   : console ? L"a console application"
                             : L"a VCL application");
    lines.Add(2, L"BdsVersion", context_.bdsVersion);
    lines.Add(L"  </PropertyGroup>");
    lines.Add(L"  <Import Project=\"$(VCTargetsPath)\\Microsoft.Cpp.Default.props\" />");
    lines.Add(L"  <PropertyGroup Label=\"Configuration\">");
    lines.Add(2, L"ConfigurationType", package || library ? L"DynamicLibrary" : archive ? L"StaticLibrary" : L"Application");
    lines.Add(2, L"PlatformToolset", settings.toolset);
    if (library) { // for the toolset a dynamic library is a package otherwise
        lines.Add(2, L"BcbPackage", L"false");
    }
    if (console) {
        lines.Add(2, L"BcbConsole", L"true");
    }
    if ((archive || library || console) && EqualNoCase(First().Get(L"FrameworkType"), L"None")) {
        lines.Add(2, L"BcbFramework", L"None");
    }
    lines.Add(L"  </PropertyGroup>");
    for (const Evaluated& project : evaluated_) {
        lines.Add(L"  <PropertyGroup " + If(*project.configuration) + L" Label=\"Configuration\">");
        lines.Add(2, L"UseDebugLibraries", TrueOrFalse(project.configuration->name == L"Debug"));
        lines.Add(2, L"BcbUseRuntimePackages", TrueOrFalse(package || project.Is(L"UsePackages")));
        lines.Add(L"  </PropertyGroup>");
    }
    lines.Add(L"  <Import Project=\"$(VCTargetsPath)\\Microsoft.Cpp.props\" />");
    lines.Add(L"  <ImportGroup Label=\"ExtensionSettings\" />");
    lines.Add(L"  <ImportGroup Label=\"Shared\" />");
    lines.Add(L"  <ImportGroup Label=\"PropertySheets\">");
    lines.Add(L"    <Import Project=\"$(UserRootDir)\\Microsoft.Cpp.$(Platform).user.props\" "
              L"Condition=\"exists('$(UserRootDir)\\Microsoft.Cpp.$(Platform).user.props')\" Label=\"LocalAppDataPlatform\" />");
    lines.Add(L"  </ImportGroup>");
    lines.Add(L"  <PropertyGroup Label=\"UserMacros\" />");

    lines.Add(L"  <PropertyGroup>");
    lines.Add(2, L"TargetName", stem_);
    AddUserProperties(lines);
    const std::wstring intermediate = WithName(settings.intermediateFolder);
    lines.Add(2, L"IntDir",
              intermediate.empty() ? L"$(MSBuildProjectDirectory)\\Vs\\" + stem_ + L"\\$(Platform)\\$(Configuration)\\"
              : IsRooted(intermediate) || intermediate.starts_with(L"$(")
                  ? FolderExpression(intermediate)
                  : FolderExpression(RelativePath(directory_, settings.folder) + L'\\' + intermediate));
    if (!package && !archive && !library) {
        if (!console) {
            lines.Add(2, L"LocalDebuggerCommandArguments", settings.debuggerArguments);
        }
        lines.Add(2, L"LocalDebuggerWorkingDirectory", L"$(OutDir)");
    }
    lines.Add(L"  </PropertyGroup>");

    for (Evaluated& project : evaluated_) {
        AddOutput(lines, project);
    }
    for (const Evaluated& project : evaluated_) {
        AddTools(lines, project);
    }
    AddBuildLog(lines);

    std::wstring text = lines.Text() + EntriesText() + ReferencesText() +
                        L"  <Import Project=\"$(VCTargetsPath)\\Microsoft.Cpp.targets\" />\r\n";
    for (const std::wstring& import : settings.imports) {
        text += L"  <Import Project=\"" + xml::Escape(FromSettings(import)) + L"\" />\r\n";
    }
    if (text.find(L"<BcbBpiOutDir>") != std::wstring::npos) { // the linker does not make the folder, and the toolset only for Delphi units
        text += L"  <Target Name=\"MakeBpiFolder\" BeforeTargets=\"PrepareForBuild\">\r\n"
                L"    <MakeDir Directories=\"$(BcbBpiOutDir)\" />\r\n"
                L"  </Target>\r\n";
    }
    return text + L"  <ImportGroup Label=\"ExtensionTargets\" />\r\n</Project>\r\n";
}

/// A project that lets the MSBuild of C++Builder build the .cbproj, for source trees without a template.
std::wstring Maker::BuiltInMakefile() const
{
    Lines lines;
    AddHead(lines, L"which C++Builder builds");
    lines.Add(L"  </PropertyGroup>");
    lines.Add(L"  <Import Project=\"$(VCTargetsPath)\\Microsoft.Cpp.Default.props\" />");
    lines.Add(L"  <PropertyGroup Label=\"Configuration\">");
    lines.Add(2, L"ConfigurationType", L"Makefile");
    lines.Add(2, L"PlatformToolset", L"$(DefaultPlatformToolset)");
    lines.Add(L"  </PropertyGroup>");
    lines.Add(L"  <Import Project=\"$(VCTargetsPath)\\Microsoft.Cpp.props\" />");
    lines.Add(L"  <PropertyGroup>");
    // C++Builder is a 32-bit program, so its entry is in that part of the registry.
    const std::wstring key = L"\\SOFTWARE\\Embarcadero\\BDS\\" + context_.bdsVersion;
    lines.Add(2, L"BDS",
              L"$([MSBuild]::GetRegistryValueFromView('HKEY_LOCAL_MACHINE" + key +
                  L"', 'RootDir', null, RegistryView.Registry32).TrimEnd('\\'))");
    lines.Add(2, L"IntDir", L"$(MSBuildProjectDirectory)\\Vs\\" + stem_ + L"\\$(Platform)\\$(Configuration)\\");
    AddUserProperties(lines);
    lines.Add(L"  </PropertyGroup>");
    for (const Evaluated& project : evaluated_) {
        const auto build = [&](const wchar_t* target) {
            return std::format(L"call \"$(BDS)\\bin\\rsvars.bat\" && msbuild \"$(MSBuildProjectDirectory)\\{}.cbproj\" "
                               L"/nologo /t:{} /p:Config={} /p:Platform={}",
                               stem_, target, project.configuration->name, project.configuration->bdsPlatform);
        };
        const wchar_t* extension = EqualNoCase(appType_, L"Package")         ? L".bpl"
                                   : EqualNoCase(appType_, L"Library")       ? L".dll"
                                   : EqualNoCase(appType_, L"StaticLibrary") ? L".lib"
                                                                             : L".exe";
        List defines = Entries(project.Get(L"BCC_Defines") + L';' + project.Get(L"Defines"));
        // What IntelliSense would not understand.
        std::ranges::copy(List{L"__published=public", L"__fastcall=", L"__closure=", L"__classmethod=static"},
                          std::back_inserter(defines));
        lines.Add(L"  <PropertyGroup " + If(*project.configuration) + L">");
        lines.Add(2, L"OutDir", FolderExpression(OutputFolder(project)));
        lines.Add(2, L"NMakeBuildCommandLine", build(L"Make"));
        lines.Add(2, L"NMakeReBuildCommandLine", build(L"Build"));
        lines.Add(2, L"NMakeCleanCommandLine", build(L"Clean"));
        lines.Add(2, L"NMakeOutput", L"$(OutDir)" + stem_ + extension);
        lines.Add(2, L"NMakePreprocessorDefinitions", Join(defines, L";"));
        lines.Add(2, L"NMakeIncludeSearchPath", Join(Folders(project.Get(L"IncludePath")), L";"));
        lines.Add(2, L"IncludePath", L"$(BDS)\\include;$(BDS)\\include\\windows\\crtl;$(BDS)\\include\\windows\\sdk;"
                                     L"$(BDS)\\include\\windows\\rtl;$(BDS)\\include\\windows\\vcl;"
                                     L"$(BDS)\\include\\windows\\fmx");
        lines.Add(2, L"LocalDebuggerCommand", L"$(NMakeOutput)");
        lines.Add(2, L"LocalDebuggerCommandArguments", context_.settings.debuggerArguments);
        lines.Add(2, L"LocalDebuggerWorkingDirectory", L"$(OutDir)");
        lines.Add(L"  </PropertyGroup>");
    }
    AddBuildLog(lines);
    return lines.Text() + L"  <Import Project=\"$(VCTargetsPath)\\Microsoft.Cpp.targets\" />\r\n</Project>\r\n";
}

/// Removes the parts for configurations that are not generated.
void KeepConfigurations(xml::Node& project, const std::vector<Configuration>& configurations)
{
    static const std::wregex pattern(LR"((\w+)\|(\w+)'?\s*$)");
    const auto unwanted = [&](const xml::Node& node) {
        std::wstring text(node.name == L"ProjectConfiguration" ? node.Attribute(L"Include")
                                                               : node.Attribute(L"Condition"));
        std::wsmatch match;
        return std::regex_search(text, match, pattern) &&
               std::ranges::none_of(configurations, [&match](const Configuration& configuration) {
                   return EqualNoCase(configuration.Key(), match[1].str() + L'|' + match[2].str());
               });
    };
    std::erase_if(project.children, unwanted);
    for (xml::Node& node : project.children) {
        if (node.name == L"ItemGroup") {
            std::erase_if(node.children, unwanted);
        }
    }
}

std::string ReadTemplate(const fs::path& file)
{
    std::string text;
    if (const std::wstring error = ReadFileBytes(file, text); !error.empty()) {
        throw xml::Error(L"Cannot read " + file.wstring() + L"\n" + error);
    }
    return text;
}

std::string MakefileText(const xml::Node& project, const std::wstring& comment)
{
    return std::string(kUtf8Mark) + "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n" + ToUtf8(comment) +
           "\r\n" + xml::Write(project);
}

std::string Maker::MakefileProject() const
{
    const std::wstring items = EntriesText() + ReferencesText();
    if (context_.settings.makefileTemplate.empty()) {
        std::wstring text = BuiltInMakefile();
        text.insert(text.rfind(L"  <Import "), items);
        return kUtf8Mark + ToUtf8(text);
    }
    // The include path as in the project, as the template may have another base for the macros.
    std::wstring includes;
    for (const xml::Node& group : source_.root->children) {
        if (group.name == L"PropertyGroup" && group.Attribute(L"Condition") == L"'$(Base)'!=''" &&
            group.Child(L"IncludePath")) {
            includes = group.ChildText(L"IncludePath");
        }
    }
    std::wstring text = FromUtf8(ReadTemplate(context_.settings.makefileTemplate));
    for (const auto& [mark, value] : {std::pair{L"{0}", &stem_}, std::pair{L"{1}", &source_.guid},
                                      std::pair{L"{2}", static_cast<const std::wstring*>(&includes)},
                                      std::pair{L"{3}", &source_.name}}) {
        text = Replace(std::move(text), mark, xml::Escape(*value));
    }
    xml::Node project = xml::Parse(ToUtf8(text));
    KeepConfigurations(project, configurations_);
    if (!includes.empty()) {
        for (xml::Node& group : project.children) {
            for (xml::Node& property : group.children) {
                if (group.name == L"PropertyGroup" && property.name == L"IncludePath") {
                    property.text += L';' + includes;
                }
            }
        }
    }
    std::ranges::move(xml::Parse(ToUtf8(L"<Items>" + items + L"</Items>")).children,
                      std::back_inserter(project.children));
    return MakefileText(project, Comment());
}

void Maker::AddEntry(const wchar_t* type, const std::wstring& include, const msbuild::Item& item,
                     const std::wstring& details)
{
    if (!include.empty() && known_.insert(include).second) {
        entries_.push_back({type, include, item.Metadata(L"VirtualFolder"), details});
    }
}

/// The files with the same name that belong to a source.
void Maker::AddCompanions(const msbuild::Item& item, std::initializer_list<const wchar_t*> extensions)
{
    for (const wchar_t* extension : extensions) {
        const std::wstring include = WithExtension(item.include, extension);
        if (!EqualNoCase(include, item.include) && Exists(include)) {
            Lines details;
            details.Add(3, L"DependentUpon", item.include);
            AddEntry(HasExtension(include, {L".dfm"}) ? L"None" : L"ClInclude", include, item, details.Text());
        }
    }
}

/// Where the settings of a source differ from those of the project.
std::wstring Maker::SourceDetails(const msbuild::Item& item) const
{
    Lines lines;
    lines.Add(3, L"BcbObjectSuffix", item.Metadata(L"Suffix"));
    for (const Evaluated& project : evaluated_) {
        const auto file = project.files.find(item.include);
        if (file == project.files.end()) {
            continue;
        }
        const Configuration& configuration = *project.configuration;
        const CompilerSettings general = Compiler(*project.project, configuration, project.switches.compiler);
        const CompilerSettings own = Compiler(*file->second.project, configuration, file->second.compilerSwitches);
        const auto add = [&](const wchar_t* name, const std::wstring& ours, const std::wstring& theirs) {
            if (!EqualNoCase(ours, theirs)) {
                lines.Add(std::format(L"      <{0} {1}>{2}</{0}>", name, If(configuration), xml::Escape(ours)));
            }
        };
        if (!EqualNoCase(own.precompiledHeader, general.precompiledHeader)) {
            add(L"PrecompiledHeader", own.precompiledHeader.empty() ? L"NotUsing" : L"Use", {});
        }
        add(L"AdditionalIncludeDirectories", Join(own.includes, L";"), Join(general.includes, L";"));
        add(L"PreprocessorDefinitions", Join(own.defines, L";"), Join(general.defines, L";"));
        add(L"BcbClangOptions", own.switches, general.switches);
        add(L"BccAdditionalOptions", own.moreSwitches, general.moreSwitches);
    }
    return lines.Text();
}

std::wstring Maker::ResourceDetails(const msbuild::Item& item) const
{
    Lines lines;
    for (const Evaluated& project : evaluated_) {
        const auto file = project.files.find(item.include);
        if (file == project.files.end()) {
            continue;
        }
        const ResourceSettings own = Resources(*file->second.project);
        for (const auto& [name, value] : {std::pair{L"BcbResourceCompiler", &own.compiler},
                                          std::pair{L"AdditionalIncludeDirectories", &own.includes},
                                          std::pair{L"PreprocessorDefinitions", &own.defines}}) {
            lines.Add(std::format(L"      <{0} {1}>{2}</{0}>", name, If(*project.configuration), xml::Escape(*value)));
        }
    }
    return lines.Text();
}

/// The files of the project. C++Builder has the same ones in all configurations.
void Maker::CollectEntries()
{
    const msbuild::Evaluation& project = *First().project;
    const std::vector<msbuild::Item> sources = project.Items(L"CppCompile");
    std::vector<msbuild::Item> units = project.Items(L"DelphiCompile");
    std::erase_if(units, [](const msbuild::Item& item) { return !HasExtension(item.include, {L".pas"}); });

    for (const msbuild::Item& item : sources) {
        AddEntry(L"ClCompile", item.include, item, SourceDetails(item));
    }
    for (const msbuild::Item& item : project.Items(L"PCHCompile")) { // a type of its own, so that it can be compiled
        AddEntry(L"BcbPchHeader", item.include, item);
    }
    for (const msbuild::Item& item : project.Items(L"ResourceCompile")) {
        AddEntry(L"ResourceCompile", item.include, item, ResourceDetails(item));
    }
    for (const msbuild::Item& item : project.Items(L"ResFiles")) {
        AddEntry(L"BcbResFile", item.include, item);
    }
    for (const msbuild::Item& item : project.Items(L"RcItem")) {
        Lines details;
        for (const wchar_t* name : {L"ResourceType", L"ResourceId"}) {
            details.Add(std::format(L"      <{0}>{1}</{0}>", name, xml::Escape(item.Metadata(name))));
        }
        AddEntry(L"BcbRcItem", item.include, item, details.Text());
    }
    for (const msbuild::Item& item : units) {
        AddEntry(L"BcbPasCompile", item.include, item);
    }
    for (const msbuild::Item& item : units) {
        AddCompanions(item, {L".hpp", L".dfm"});
    }
    for (const msbuild::Item& item : sources) {
        AddCompanions(item, {L".h", L".dfm"});
    }
    for (const msbuild::Item& item : project.Items(L"FormResources")) {
        AddCompanions(item, {L".h", L".dfm"});
    }
    for (const msbuild::Item& item : project.Items(L"None")) {
        AddEntry(HasExtension(item.include, {L".h", L".hpp", L".rh", L".inc"}) ? L"ClInclude" : L"None", item.include,
                 item);
    }
    AddEntry(L"None", stem_ + L".cbproj", {});
}

/// The items of a toolset project have types of their own. For another one they are plain files.
void MakeStandard(std::vector<Entry>& entries)
{
    for (Entry& entry : entries) {
        if (entry.type.starts_with(L"Bcb")) {
            entry.type = entry.type == L"BcbPchHeader" ? L"ClInclude" : L"None";
            entry.details.clear();
        } else if (entry.type != L"ClInclude" && entry.type != L"None") {
            entry.details.clear();
        }
    }
}

std::wstring Maker::EntriesText() const
{
    std::map<std::wstring, std::wstring> groups; // by type, in this order
    for (const Entry& entry : entries_) {
        std::wstring& text = groups[entry.type];
        text += L"    <" + entry.type + L" Include=\"" + xml::Escape(entry.include) + L'"';
        text += entry.details.empty() ? L" />\r\n" : L">\r\n" + entry.details + L"    </" + entry.type + L">\r\n";
    }
    std::wstring result;
    for (const auto& [type, text] : groups) {
        result += L"  <ItemGroup>\r\n" + text + L"  </ItemGroup>\r\n";
    }
    return result;
}

std::wstring Maker::ReferencesText() const
{
    Lines lines;
    lines.Add(L"  <ItemGroup Label=\"ProjectReferences\">");
    for (const Reference& reference : references_) {
        lines.Add(L"    <ProjectReference Include=\"" + xml::Escape(RelativePath(directory_, reference.path)) + L"\">");
        lines.Add(3, L"Project", reference.guid);
        lines.Add(3, L"Name", reference.name);
        for (const wchar_t* name :
             {L"ReferenceOutputAssembly", L"LinkLibraryDependencies", L"UseLibraryDependencyInputs"}) {
            lines.Add(3, name, L"false");
        }
        lines.Add(L"    </ProjectReference>");
    }
    lines.Add(L"  </ItemGroup>");
    return lines.Text();
}

/// Always the same GUID for a folder of a project.
std::wstring FolderGuid(const std::wstring& project, const std::wstring& folder)
{
    std::string text = ToUtf8(project + L'|' + folder);
    std::array<unsigned char, 16> hash{};
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_MD5_ALGORITHM, nullptr, 0))) {
        throw xml::Error(L"The IDs of the folders could not be calculated.");
    }
    BCryptHash(algorithm, nullptr, 0, reinterpret_cast<PUCHAR>(text.data()), static_cast<ULONG>(text.size()),
               hash.data(), static_cast<ULONG>(hash.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    const auto& h = hash;
    std::wstring result = std::format(L"{{{:02x}{:02x}{:02x}{:02x}-{:02x}{:02x}-{:02x}{:02x}-{:02x}{:02x}-", h[3], h[2],
                                      h[1], h[0], h[5], h[4], h[7], h[6], h[8], h[9]);
    for (size_t i = 10; i < h.size(); ++i) {
        result += std::format(L"{:02x}", h[i]);
    }
    return result + L'}';
}

/// The virtual folders of the project; a file in none of them is in that of its path.
std::string Maker::Filters() const
{
    msbuild::Values folders; // by ID
    const std::function<void(const xml::Node&, const std::wstring&)> read = [&](const xml::Node& parent,
                                                                                const std::wstring& path) {
        for (const xml::Node& node : parent.children) {
            const bool folder = node.name == L"VFOLDER";
            const std::wstring name = folder ? path + std::wstring(node.Attribute(L"name")) : path;
            if (folder) {
                folders.insert_or_assign(std::wstring(node.Attribute(L"ID")), name);
            }
            read(node, folder ? name + L'\\' : path);
        }
    };
    if (const xml::Node* extensions = source_.root->Child(L"ProjectExtensions")) {
        read(*extensions, L"");
    }

    std::vector<std::wstring> of; // for each entry
    std::set<std::wstring, msbuild::LessNoCase> all;
    for (const Entry& entry : entries_) {
        std::wstring folder;
        if (const auto known = folders.find(entry.folder); !entry.folder.empty() && known != folders.end()) {
            folder = known->second;
        }
        if (const size_t slash = entry.include.rfind(L'\\'); folder.empty() && slash != std::wstring::npos) {
            folder = entry.include.substr(0, slash);
            if (folder == L"." || folder == L"..") {
                folder.clear();
            }
            while (folder.starts_with(L"..\\")) {
                folder.erase(0, 3);
            }
        }
        for (size_t end = 0; !folder.empty() && end != std::wstring::npos;) {
            end = folder.find(L'\\', end + 1);
            all.insert(folder.substr(0, end)); // those above are needed as well
        }
        of.push_back(std::move(folder));
    }

    Lines lines;
    lines.Add(L"<?xml version=\"1.0\" encoding=\"utf-8\"?>");
    lines.Add(std::format(L"<Project ToolsVersion=\"4.0\" xmlns=\"{}\">", kNamespace));
    lines.Add(L"  <ItemGroup>");
    for (const std::wstring& folder : all) {
        lines.Add(L"    <Filter Include=\"" + xml::Escape(folder) + L"\">");
        lines.Add(3, L"UniqueIdentifier", FolderGuid(stem_, folder));
        lines.Add(L"    </Filter>");
    }
    lines.Add(L"  </ItemGroup>");
    lines.Add(L"  <ItemGroup>");
    for (size_t i = 0; i < entries_.size(); ++i) {
        const std::wstring start = L"    <" + entries_[i].type + L" Include=\"" + xml::Escape(entries_[i].include) + L'"';
        if (of[i].empty()) {
            lines.Add(start + L" />");
        } else {
            lines.Add(start + L">");
            lines.Add(3, L"Filter", of[i]);
            lines.Add(L"    </" + entries_[i].type + L">");
        }
    }
    lines.Add(L"  </ItemGroup>");
    lines.Add(L"</Project>");
    return kUtf8Mark + ToUtf8(lines.Text());
}

/// Leaves out the optional platforms that the toolset cannot build. Returns why it cannot build another one, or
/// nothing.
std::wstring Maker::LeaveOutPlatforms()
{
    List obstructed;
    std::wstring reason;
    for (const Evaluated& project : evaluated_) {
        if (const std::wstring obstacle = Obstacle(project); !obstacle.empty()) {
            if (!project.configuration->optional) {
                return obstacle;
            }
            reason = obstacle;
            obstructed.push_back(project.configuration->platform);
        }
    }
    const auto leftOut = [&obstructed](const Configuration& configuration) {
        return Contains(obstructed, configuration.platform);
    };
    if (std::ranges::all_of(configurations_, leftOut)) {
        return reason;
    }
    std::erase_if(configurations_, leftOut);
    for (auto it = evaluated_.begin(); it != evaluated_.end();) {
        if (leftOut(*it->configuration)) {
            others_.push_back(std::move(*it));
            it = evaluated_.erase(it);
        } else {
            ++it;
        }
    }
    return {};
}

ProjectFiles Maker::Make()
{
    Evaluate();
    ProjectFiles result;
    result.makefileReason = Obstacle();
    if (result.makefileReason.empty()) {
        result.makefileReason = LeaveOutPlatforms();
    }
    result.configurations = configurations_;
    if (result.makefileReason.empty()) {
        EvaluateForToolset();
        CollectEntries();
        result.project = kUtf8Mark + ToUtf8(ToolsetProject());
    } else {
        CollectEntries();
        MakeStandard(entries_);
        result.project = MakefileProject();
        if (!context_.settings.userTemplate.empty()) {
            xml::Node user = xml::Parse(ReadTemplate(context_.settings.userTemplate));
            KeepConfigurations(user, configurations_);
            result.user = MakefileText(user, Comment());
        }
    }
    result.filters = Filters();
    result.notes   = std::move(notes_);
    return result;
}

} // namespace

Reference Source::AsReference() const
{
    return {name, guid, fs::path(path).replace_extension(L".vcxproj")};
}

ProjectFiles MakeProject(const Context& context, const Source& source, const std::vector<Reference>& references)
{
    return Maker(context, source, references).Make();
}

std::wstring RelativePath(const fs::path& folder, const fs::path& path)
{
    const fs::path from = (folder / L"").lexically_normal().parent_path();
    const fs::path to   = path.lexically_normal();
    if (!EqualNoCase(from.root_name().native(), to.root_name().native())) {
        return to.wstring();
    }
    auto a = from.begin();
    auto b = to.begin();
    while (a != from.end() && b != to.end() && EqualNoCase(a->native(), b->native())) {
        ++a;
        ++b;
    }
    fs::path result;
    for (; a != from.end(); ++a) {
        result /= L"..";
    }
    for (; b != to.end(); ++b) {
        result /= *b;
    }
    return result.empty() ? L"." : result.wstring();
}

std::wstring Replace(std::wstring text, std::wstring_view what, std::wstring_view with)
{
    for (size_t at = 0; (at = text.find(what, at)) != std::wstring::npos; at += with.size()) {
        text.replace(at, what.size(), with);
    }
    return text;
}

std::wstring Join(const std::vector<std::wstring>& entries, std::wstring_view separator)
{
    std::wstring result;
    for (const std::wstring& entry : entries) {
        if (&entry != &entries.front()) {
            result += separator;
        }
        result += entry;
    }
    return result;
}

bool Contains(const std::vector<std::wstring>& list, std::wstring_view text)
{
    return std::ranges::any_of(list, [text](const std::wstring& entry) { return EqualNoCase(entry, text); });
}

} // namespace vs
