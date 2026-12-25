#include "BcbSwitches.h"

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string_view>

#include "Project.h"
#include "TextFile.h"

namespace bcb {
namespace {

bool In(std::wstring_view text, std::initializer_list<const wchar_t*> list)
{
    return std::ranges::any_of(list, [text](const wchar_t* entry) { return EqualNoCase(text, entry); });
}

/// Parameters that only steer the build.
bool IsControl(std::wstring_view name)
{
    return In(name, {L"Condition", L"ProjectFileName", L"KibitzTask", L"AllKibitzOptions", L"ForceExecute",
                     L"PlatformTarget", L"ShowStdOut", L"RunOutOfProcess", L"SubProcessesNumber"});
}

/// Parameters that the platform toolset sets itself: files, folders, output, dependencies and the
/// precompiled header.
bool IsOfToolset(int tool, std::wstring_view name)
{
    switch (tool) {
    case 0:
        return In(name, {L"Compile", L"Defines", L"InternalDefines", L"IncludePath", L"SysIncludePath",
                         L"SystemIncludePath", L"IWithSysRoot", L"IDirAfter", L"FrameworkRoot", L"OutputDir",
                         L"OutputFilename", L"MainFileName", L"DependencyFile", L"DependencyFileTarget",
                         L"DependencyIncDepHeaders", L"AutoDependencyOutput", L"ParallelDependencies", L"IncludePCH",
                         L"PCHName", L"PCHUsage", L"EmitPCH", L"ObjectFileNameForDebug_v15",
                         L"EnableBatchCompilation", L"TargetOutputDir", L"RunPreprocessor", L"EmitNativeAssembly",
                         L"RemoveTmpVFSFiles", L"RemappingFile", L"UseSplitDWARF", L"DwoOutput",
                         L"UserSuppliedOptions"});
    case 1:
        return In(name, {L"LibraryPath", L"SysLibraryPath", L"SysRoot", L"Frameworks", L"ObjectSearchPath",
                         L"IntermediateOutputPath", L"BpiLibOutputDir", L"ObjFiles", L"OutputFile", L"MapFile",
                         L"LibFiles", L"DefFile", L"ResFiles", L"FormResources", L"AdditionalOptions"});
    default:
        return In(name, {L"SysRoot", L"SysLibRoot", L"LibraryPath", L"ObjectLinkerFile", L"Android_ObjectLinkerFile",
                         L"Window_ObjectLinkerFile", L"StartLnk_Linux_Android", L"StartLnk_IOS", L"StartLnk_Window",
                         L"FrameworkRoot", L"FrameworkReferences", L"UseLibrariesToLink", L"UseLibrariesToLink_lld",
                         L"DefFile", L"ResFiles", L"UsePackagesToLink", L"UsePackagesToLink_lld", L"ObjFiles",
                         L"SetEndCodeToUse", L"MapFile", L"GenerateMapFile", L"iOSOutputMapFile",
                         L"AndroidOutputMapFile", L"WindowOutputMSLinkMapFile", L"WindowOutputLLDMapFile",
                         L"GeneratePDBFile", L"VFSOverlayDir", L"RemoveTmpVFSFiles", L"GenerateImportLibrary_lld",
                         L"OutputFileName", L"AndroidNDKLinkerFile", L"AdditionalOptions"});
    }
}

const xml::Node* Find(const xml::Node& parent, const std::function<bool(const xml::Node&)>& matches)
{
    for (const xml::Node& node : parent.children) {
        if (matches(node)) {
            return &node;
        }
        if (const xml::Node* below = Find(node, matches)) {
            return below;
        }
    }
    return nullptr;
}

std::wstring Quoted(const std::wstring& text, bool quotes)
{
    return quotes && text.find_first_of(L" \t") != std::wstring::npos ? L'"' + text + L'"' : text;
}

std::wstring Join(const std::vector<std::wstring>& entries, const wchar_t* separator)
{
    std::wstring result;
    for (const std::wstring& entry : entries) {
        result += (result.empty() ? L"" : separator) + entry;
    }
    return result;
}

/// The switch for a value; empty if there is none.
std::wstring SwitchFor(const xml::Node& option, const std::wstring& value, const std::wstring& platform)
{
    bool anyPlatform = true;
    bool ours = false;
    for (const xml::Node& node : option.children) {
        if (node.name == L"Platform") {
            anyPlatform = false;
            ours = ours || EqualNoCase(node.text, platform);
        }
    }
    if ((!anyPlatform && !ours) || EqualNoCase(option.ChildText(L"ExcludeFromCommandLine"), L"true")) {
        return {};
    }
    const std::vector<std::wstring> standard = msbuild::SplitList(option.ChildText(L"DefaultValue"), L'\0');
    if (!standard.empty() && EqualNoCase(value, standard.front())) { // C++Builder leaves it out
        return {};
    }
    const std::wstring on(option.ChildText(L"EnabledText"));
    const xml::Node* argument = option.Child(L"Argument");
    if (!argument) {
        return EqualNoCase(value, L"true")    ? on
               : EqualNoCase(value, L"false") ? std::wstring(option.ChildText(L"DisabledText"))
                                              : std::wstring();
    }
    std::wstring_view type = argument->Attribute(L"Type");
    if (type.empty()) {
        type = argument->Attribute(L"type");
    }
    const std::wstring separator(argument->ChildText(L"Separator"));
    const bool quotes = EqualNoCase(argument->ChildText(L"RequiresQuotes"), L"true");
    if (EqualNoCase(type, L"valuelist")) {
        for (const xml::Node& entry : argument->children) {
            if (entry.name == L"ValueList" && EqualNoCase(entry.ChildText(L"Value"), value)) {
                return on + std::wstring(entry.ChildText(L"EnabledText"));
            }
        }
        return on + value; // such as a language standard that is newer than the list
    }
    if (In(type, {L"stringlist", L"directorylist", L"filelist"})) {
        const std::wstring_view between = argument->ChildText(L"ValueSeparator");
        std::vector<std::wstring> entries = msbuild::SplitList(value, between.empty() ? L';' : between.front());
        const bool split = EqualNoCase(argument->ChildText(L"Split"), L"true");
        for (std::wstring& entry : entries) {
            entry = (split ? on + separator : std::wstring()) + Quoted(entry, quotes);
        }
        return entries.empty() ? std::wstring()
               : split         ? Join(entries, L" ")
                               : on + separator + Join(entries, L";");
    }
    return on + separator + Quoted(value, quotes);
}

std::wstring Trimmed(const std::wstring& text)
{
    const std::vector<std::wstring> parts = msbuild::SplitList(text, L'\0');
    return parts.empty() ? std::wstring() : parts.front();
}

/// The switches in the order of the descriptions, which is that of C++Builder.
template <typename Description>
std::wstring SwitchesOf(const msbuild::Evaluation& project, const std::wstring& platform, const Description& tool)
{
    std::vector<std::wstring> result;
    const std::function<void(const xml::Node&)> read = [&](const xml::Node& parent) {
        for (const xml::Node& node : parent.children) {
            if (node.name != L"Option") {
                read(node);
                continue;
            }
            const std::wstring_view name = node.Attribute(L"Name");
            const auto parameter = std::ranges::find_if(
                tool.parameters, [name](const auto& entry) { return EqualNoCase(entry.first, name); });
            if (parameter == tool.parameters.end()) {
                continue;
            }
            // Visual Studio finds the place of an error only in this format.
            const std::wstring value = EqualNoCase(name, L"BorlandDiagnosticFormat")
                                           ? std::wstring(L"borland")
                                           : Trimmed(project.Expand(parameter->second));
            if (!value.empty()) {
                if (std::wstring text = SwitchFor(node, value, platform); !text.empty()) {
                    result.push_back(std::move(text));
                }
            }
        }
    };
    read(tool.options);
    return Join(result, L" ");
}

} // namespace

const SwitchReader::Description& SwitchReader::Describe(Tool tool)
{
    static constexpr struct {
        const wchar_t* target;
        const wchar_t* task;
        const char* name;
    } kTools[Tools] = {{L"_CLANGCoreCompile", L"CLANG", "clang"},
                       {L"_PerformBCCILink", L"ILINK32", "ilink32"},
                       {L"_PerformCLANGLDLink", L"LD", "ld"}};

    const std::lock_guard lock(mutex_);
    if (tools_[tool]) {
        return *tools_[tool];
    }
    const auto& [target, task, name] = kTools[tool];
    auto result = std::make_unique<Description>();

    const std::filesystem::path targets = root_ / L"bin" / L"CodeGear.Cpp.Targets";
    const auto root = files_.Get(targets);
    if (!root) {
        throw xml::Error(L"C++Builder is needed for its compiler switches, but there is no " + targets.wstring());
    }
    const xml::Node* build = Find(*root, [&](const xml::Node& node) {
        return node.name == L"Target" && node.Attribute(L"Name") == target;
    });
    const xml::Node* call = build ? Find(*build, [&](const xml::Node& node) { return node.name == task; }) : nullptr;
    if (!call) {
        throw xml::Error(targets.wstring() + L" does not call " + task + L" in " + target);
    }
    for (const auto& [parameter, expression] : call->attributes) {
        if (!IsControl(parameter) && !IsOfToolset(tool, parameter)) {
            result->parameters.emplace_back(parameter, expression);
        }
    }

    // The description is a resource, which is stored as it is.
    const std::filesystem::path library = root_ / L"bin" / L"Borland.Build.Tasks.Cpp.dll";
    std::string bytes;
    if (const std::wstring error = ReadFileBytes(library, bytes); !error.empty()) {
        throw xml::Error(L"Cannot read " + library.wstring() + L"\n" + error);
    }
    constexpr std::string_view kEnd = "</TaskMetadata>";
    const size_t begin = bytes.find("<TaskMetadata Name=\"" + std::string(name) + '"');
    const size_t end   = begin == std::string::npos ? begin : bytes.find(kEnd, begin);
    if (end == std::string::npos) {
        throw xml::Error(library.wstring() + L" does not describe " + task);
    }
    result->options =
        xml::Parse(std::string_view(bytes).substr(begin, end + kEnd.size() - begin), xml::Space::Keep);
    tools_[tool] = std::move(result);
    return *tools_[tool];
}

Switches SwitchReader::Read(const std::filesystem::path& project, const std::wstring& configuration,
                            const std::wstring& platform, const std::wstring& file)
{
    msbuild::Values globals{{L"Config", configuration}, {L"Platform", platform}, {L"BDS", root_.wstring()}};
    if (!file.empty()) {
        globals.emplace(L"FileToCompile", file);
    }
    const Description& compiler = Describe(Compiler);
    const msbuild::Evaluation evaluation(files_, project, std::move(globals), false);
    if (evaluation.Property(L"USING_CLANG").empty()) {
        throw xml::Error(L"The project does not import CodeGear.Cpp.Targets.");
    }

    Switches result;
    result.compiler = SwitchesOf(evaluation, platform, compiler);
    if (!file.empty() || EqualNoCase(evaluation.Property(L"TLibLink"), L"true")) {
        return result;
    }
    const bool win32 = EqualNoCase(platform, L"Win32");
    result.linker = SwitchesOf(evaluation, platform, Describe(win32 ? Linker32 : Linker64));
    const std::wstring more = Trimmed(evaluation.Expand(
        win32 ? L"$(ILinkTarget) $(ILINK_AdditionalOptions)" : L"$(ILINK_AdditionalOptions)"));
    if (!more.empty()) {
        result.linker += (result.linker.empty() ? L"" : L" ") + more;
    }
    if (win32) {
        const auto list = [&evaluation](const wchar_t* expression) {
            return Join(msbuild::SplitList(evaluation.Expand(expression)), L" ");
        };
        result.startupObjects  = list(L"$(ILINK_StartupObjs);$(DelphiRTLBpis)");
        result.objects         = list(L"$(ILINK_AdditionalObjs)");
        result.librariesBefore = list(L"$(CodeGuard_Lib);$(DelphiRTLLibs)");
        result.libraries       = list(L"$(ILINK_AdditionalLibs)");
    }
    return result;
}

} // namespace bcb
