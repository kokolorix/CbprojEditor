#include "NewProject.h"

#include <algorithm>
#include <iterator>
#include <string_view>
#include <utility>

#include "TextFile.h"
#include "Xml.h"

namespace fs = std::filesystem;

namespace newproject {
namespace {

constexpr std::string_view kRule = "//---------------------------------------------------------------------------\n";

constexpr std::string_view kVclSource = R"(
#include <vcl.h>
#pragma hdrstop
#include <tchar.h>
//-
USEFORM("Unit1.cpp", Form1);
//-
int WINAPI _tWinMain(HINSTANCE, HINSTANCE, LPTSTR, int)
{
	try
	{
		Application->Initialize();
		Application->MainFormOnTaskBar = true;
		Application->CreateForm(__classid(TForm1), &Form1);
		Application->Run();
	}
	catch (Exception &exception)
	{
		Application->ShowException(&exception);
	}
	catch (...)
	{
		try
		{
			throw Exception("");
		}
		catch (Exception &exception)
		{
			Application->ShowException(&exception);
		}
	}
	return 0;
}
//-
)";

constexpr std::string_view kPackageSource = R"(
#include <System.hpp>
#pragma hdrstop
#pragma package(smart_init)
//-

//   Package source.
//-


#pragma argsused
extern "C" int _libmain(unsigned long reason)
{
	return 1;
}
//-
)";

constexpr std::string_view kLibrarySource = R"(
#include <vcl.h>
#include <windows.h>
#pragma hdrstop
#pragma argsused

int WINAPI DllEntryPoint(HINSTANCE hinst, unsigned long reason, void* lpReserved)
{
	return 1;
}
//-
)";

constexpr std::string_view kConsoleSource = R"(
#include <vcl.h>
#include <windows.h>

#pragma hdrstop
#pragma argsused

#include <tchar.h>

#include <stdio.h>

int _tmain(int argc, _TCHAR* argv[])
{
	return 0;
}
//-
)";

constexpr std::string_view kWinApiSource = R"(
#include <windows.h>

#pragma hdrstop
#pragma argsused

#include <tchar.h>

int WINAPI _tWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPTSTR lpCmdLine, int nCmdShow)
{
	return 0;
}
//-
)";

constexpr std::string_view kVclHeader     = "#include <vcl.h>\n#include <tchar.h>\n\n";
constexpr std::string_view kDefaultHeader = "#ifdef _WIN32\n#include <tchar.h>\n#endif\n\n";

/// What the kinds differ in.
struct Traits {
    const wchar_t* appType;
    const wchar_t* projectType;
    bool vcl;               ///< The VCL is there, although it may not be used.
    std::string_view source; ///< Of the main source; empty if there is none.
};

Traits TraitsOf(Kind kind)
{
    switch (kind) {
    case Kind::Vcl:
        return {L"Application", L"CppVCLApplication", true, kVclSource};
    case Kind::Package:
        return {L"Package", L"CppPackage", true, kPackageSource};
    case Kind::Library:
        return {L"Library", L"CppDynamicLibrary", true, kLibrarySource};
    case Kind::Console:
        return {L"Console", L"CppConsoleApplication", true, kConsoleSource};
    case Kind::WinApi:
        return {L"Application", L"CppGuiApplication", false, kWinApiSource};
    default:
        return {L"StaticLibrary", L"CppStaticLibrary", false, {}};
    }
}

/// With the line ends of Windows, and a whole line for each "//-".
std::string Source(std::string_view text)
{
    std::string result;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        const std::string_view line = text.substr(0, end);
        result += line == "//-" ? kRule.substr(0, kRule.size() - 1) : line;
        result += "\r\n";
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    }
    return result;
}

/// The text of the project, line by line.
class Text {
public:
    void Open(const std::wstring& element, const std::wstring& attributes = {})
    {
        Line(L'<' + element + (attributes.empty() ? L"" : L' ' + attributes) + L'>');
        open_.push_back(element);
    }
    void Close()
    {
        const std::wstring element = std::move(open_.back());
        open_.pop_back();
        Line(L"</" + element + L'>');
    }
    void Add(const std::wstring& element, std::wstring_view value, const std::wstring& attributes = {})
    {
        Line(L'<' + element + (attributes.empty() ? L"" : L' ' + attributes) + L'>' + xml::Escape(value) + L"</" + element +
             L'>');
    }
    void Line(const std::wstring& line) { text_ += std::wstring(open_.size() * 4, L' ') + line + L"\r\n"; }
    const std::wstring& Result() const { return text_; }

private:
    std::vector<std::wstring> open_;
    std::wstring text_;
};

constexpr std::pair<const wchar_t*, const wchar_t*> kConfigurations[]{{L"Debug", L"Cfg_1"}, {L"Release", L"Cfg_2"}};

struct Platform {
    const wchar_t* name;
    bool enabled;
};
constexpr Platform kPlatforms[]{{L"Win32", true}, {L"Win64", false}, {L"Win64x", true}};

/// The groups that switch the levels on.
void AddLevels(Text& text)
{
    const auto add = [&text](const std::wstring& key, const std::wstring& condition, const std::vector<std::wstring>& parents) {
        text.Open(L"PropertyGroup", L"Condition=\"" + condition + L" or '$(" + key + L")'!=''\"");
        text.Add(key, L"true");
        if (!parents.empty()) {
            text.Add(L"CfgParent", parents.front());
        }
        for (const std::wstring& parent : parents) {
            text.Add(parent, L"true");
        }
        text.Close();
    };
    const auto addPlatforms = [&add](const std::wstring& key, std::vector<std::wstring> parents) {
        parents.insert(parents.begin(), key);
        for (const Platform& platform : kPlatforms) {
            add(key + L'_' + platform.name,
                L"('$(Platform)'=='" + std::wstring(platform.name) + L"' and '$(" + key + L")'=='true')", parents);
        }
    };
    add(L"Base", L"'$(Config)'=='Base'", {});
    addPlatforms(L"Base", {});
    for (const auto& [name, key] : kConfigurations) {
        add(key, L"'$(Config)'=='" + std::wstring(name) + L"'", {L"Base"});
        addPlatforms(key, {L"Base"});
    }
}

void OpenSettings(Text& text, const std::wstring& key)
{
    text.Open(L"PropertyGroup", L"Condition=\"'$(" + key + L")'!=''\"");
}

void AddBase(Text& text, Kind kind, const Traits& traits, const std::wstring& name)
{
    const bool packages = kind == Kind::Vcl || kind == Kind::Package; // the runtime ones
    OpenSettings(text, L"Base");
    text.Add(L"DCC_CBuilderOutput", L"JPHNE");
    if (packages) {
        text.Add(L"DynamicRTL", L"true");
        text.Add(L"UsePackages", L"true");
    }
    if (kind == Kind::Package) {
        text.Add(L"ILINK_GenerateLibFile", L"true");
    }
    if (kind == Kind::Package || kind == Kind::Library) {
        text.Add(L"ILINK_GenerateImportLibrary", L"true");
    }
    text.Add(L"IntermediateOutputDir", L".\\$(Platform)\\$(Config)");
    if (kind != Kind::Package) { // it goes to the folder that the options of C++Builder name
        text.Add(L"FinalOutputDir", L".\\$(Platform)\\$(Config)");
    }
    text.Add(L"BCC_wpar", L"false");
    text.Add(L"BCC_OptimizeForSpeed", L"true");
    text.Add(L"BCC_ExtendedErrorInfo", L"true");
    text.Add(L"ILINK_TranslatedLibraryPath", L"$(BDSLIB)\\$(PLATFORM)\\release\\$(LANGDIR);$(ILINK_TranslatedLibraryPath)");
    text.Add(L"ProjectType", traits.projectType);
    text.Add(L"DCC_Namespace", traits.vcl ? L"System;Xml;Data;Datasnap;Web;Soap;Vcl;Vcl.Imaging;Vcl.Touch;Vcl.Samples;Vcl.Shell;"
                                            L"$(DCC_Namespace)"
                                          : L"System;Xml;Data;Datasnap;Web;Soap;$(DCC_Namespace)");
    if (traits.vcl && kind != Kind::Package) {
        text.Add(L"AllPackageLibs", L"rtl.lib;vcl.lib");
    }
    text.Add(L"_TCHARMapping", kind == Kind::Package ? L"char" : L"wchar_t");
    text.Add(L"Multithreaded", L"true");
    if (kind == Kind::Vcl) {
        text.Add(L"Icon_MainIcon", L"$(BDS)\\bin\\cbuilder_PROJECTICON.ico");
        text.Add(L"UWP_CppLogo44", L"$(BDS)\\bin\\Artwork\\Windows\\UWP\\cppreg_UwpDefault_44.png");
        text.Add(L"UWP_CppLogo150", L"$(BDS)\\bin\\Artwork\\Windows\\UWP\\cppreg_UwpDefault_150.png");
        text.Add(L"SanitizedProjectName", name);
    }
    text.Close();
    for (const Platform& platform : kPlatforms) {
        OpenSettings(text, L"Base_" + std::wstring(platform.name));
        for (const auto& [property, value] : PlatformDefaults(kind, platform.name, name + L"PCH1.h")) {
            text.Add(property, value);
        }
        text.Close();
    }
}

void AddConfigurations(Text& text, Kind kind)
{
    for (const auto& [name, key] : kConfigurations) {
        const bool debug = std::wstring_view(name) == L"Debug";
        OpenSettings(text, key);
        if (debug) {
            for (const auto& [property, value] : {std::pair{L"BCC_OptimizeForSpeed", L"false"},
                                                  {L"BCC_DisableOptimizations", L"true"},
                                                  {L"DCC_Optimize", L"false"},
                                                  {L"DCC_DebugInfoInExe", L"true"},
                                                  {L"Defines", L"_DEBUG;$(Defines)"},
                                                  {L"BCC_InlineFunctionExpansion", L"false"},
                                                  {L"BCC_UseRegisterVariables", L"None"},
                                                  {L"DCC_Define", L"DEBUG"},
                                                  {L"BCC_DebugLineNumbers", L"true"},
                                                  {L"TASM_DisplaySourceLines", L"true"},
                                                  {L"BCC_StackFrames", L"true"},
                                                  {L"ILINK_FullDebugInfo", L"true"},
                                                  {L"TASM_Debugging", L"Full"},
                                                  {L"BCC_SourceDebuggingOn", L"true"},
                                                  {L"BCC_EnableCPPExceptions", L"true"},
                                                  {L"BCC_DisableFramePtrElimOpt", L"true"},
                                                  {L"BCC_DisableSpellChecking", L"true"},
                                                  {L"CLANG_UnwindTables", L"true"},
                                                  {L"ILINK_LibraryPath", L"$(BDSLIB)\\$(PLATFORM)\\debug;$(ILINK_LibraryPath)"},
                                                  {L"ILINK_TranslatedLibraryPath", L"$(BDSLIB)\\$(PLATFORM)\\debug\\$(LANGDIR);"
                                                                                   L"$(ILINK_TranslatedLibraryPath)"}}) {
                text.Add(property, value);
            }
        } else {
            text.Add(L"Defines", L"NDEBUG;$(Defines)");
            text.Add(L"TASM_Debugging", L"None");
        }
        text.Close();
        for (const Platform& platform : kPlatforms) {
            const bool win32 = std::wstring_view(platform.name) == L"Win32";
            if (kind != Kind::Vcl && !win32) {
                continue;
            }
            OpenSettings(text, std::wstring(key) + L'_' + platform.name);
            if (kind == Kind::Vcl) {
                text.Add(L"AppDPIAwarenessMode", L"PerMonitorV2");
                text.Add(L"LinkPackageImports", L"rtl.bpi;vcl.bpi");
            }
            if (win32) {
                text.Add(L"BCC_UseClassicCompiler", L"false");
                if (debug) {
                    text.Add(L"ILINK_LibraryPath", L"$(BDSLIB)\\$(PLATFORM)$(CC_SUFFIX)\\debug;$(ILINK_LibraryPath)");
                }
            }
            text.Close();
        }
    }
}

void AddItems(Text& text, Kind kind, const std::wstring& name)
{
    int order = 0;
    const auto include = [](const std::wstring& file) { return L"Include=\"" + xml::Escape(file) + L'"'; };
    const auto addOrder = [&] { text.Add(L"BuildOrder", std::to_wstring(order++)); };
    text.Open(L"ItemGroup");
    if (kind != Kind::StaticLibrary) {
        text.Open(L"CppCompile", include(name + L".cpp"));
        addOrder();
        text.Close();
    }
    text.Open(L"PCHCompile", include(name + L"PCH1.h"));
    addOrder();
    text.Add(L"PCH", L"true");
    text.Close();
    if (kind == Kind::Package) {
        text.Open(L"PackageImport", include(L"rtl.bpi"));
        addOrder();
        text.Close();
    }
    if (kind == Kind::Vcl || kind == Kind::StaticLibrary) {
        text.Open(L"CppCompile", include(L"Unit1.cpp"));
        if (kind == Kind::Vcl) {
            text.Add(L"Form", L"Form1");
            text.Add(L"FormType", L"dfm");
        }
        text.Add(L"DependentOn", L"Unit1.h");
        addOrder();
        text.Close();
    }
    if (kind == Kind::Vcl) {
        text.Line(L"<FormResources Include=\"Unit1.dfm\"/>");
    }
    text.Open(L"BuildConfiguration", include(L"Base"));
    text.Add(L"Key", L"Base");
    text.Close();
    for (const auto& [configuration, key] : kConfigurations) {
        text.Open(L"BuildConfiguration", include(configuration));
        text.Add(L"Key", key);
        text.Add(L"CfgParent", L"Base");
        text.Close();
    }
    text.Close();
}

void AddExtensions(Text& text, Kind kind, const Traits& traits, const std::wstring& name)
{
    text.Open(L"ProjectExtensions");
    text.Add(L"Borland.Personality", L"CPlusPlusBuilder.Personality.12");
    text.Add(L"Borland.ProjectType", traits.projectType);
    text.Open(L"BorlandProject");
    text.Open(L"CPlusPlusBuilder.Personality");
    text.Open(L"ProjectProperties");
    for (const auto& [property, value] : {std::pair{L"AutoShowDeps", L"False"},
                                          {L"ManagePaths", L"True"},
                                          {L"VerifyPackages", L"True"},
                                          {L"IndexFiles", L"False"}}) {
        text.Add(L"ProjectProperties", value, L"Name=\"" + std::wstring(property) + L'"');
    }
    text.Close();
    if (kind != Kind::StaticLibrary) {
        text.Open(L"Source");
        text.Add(L"Source", name + L".cpp", L"Name=\"MainSource\"");
        text.Close();
    }
    text.Close();
    text.Open(L"Platforms");
    for (const Platform& platform : kPlatforms) {
        text.Add(L"Platform", platform.enabled ? L"True" : L"False", L"value=\"" + std::wstring(platform.name) + L'"');
    }
    text.Close();
    text.Close();
    text.Add(L"ProjectFileVersion", L"12");
    text.Close();
}

std::string ProjectText(Kind kind, const std::wstring& name, const std::wstring& guid)
{
    const Traits traits = TraitsOf(kind);
    Text text;
    text.Open(L"Project", L"xmlns=\"http://schemas.microsoft.com/developer/msbuild/2003\"");
    text.Open(L"PropertyGroup");
    text.Add(L"ProjectGuid", guid);
    text.Add(L"ProjectVersion", L"20.3");
    text.Add(L"FrameworkType", traits.vcl ? L"VCL" : L"None");
    text.Add(L"AppType", traits.appType);
    if (kind != Kind::StaticLibrary) {
        text.Add(L"MainSource", name + L".cpp");
    }
    text.Add(L"Base", L"True");
    text.Add(L"Config", L"Debug", L"Condition=\"'$(Config)'==''\"");
    text.Add(L"Platform", L"Win64x", L"Condition=\"'$(Platform)'==''\"");
    text.Add(L"ProjectName", name, L"Condition=\"'$(ProjectName)'==''\"");
    text.Add(L"TargetedPlatforms", L"1048577"); // Win32 is 1, Win64 is 2 and Win64x 1048576
    text.Close();
    AddLevels(text);
    AddBase(text, kind, traits, name);
    AddConfigurations(text, kind);
    AddItems(text, kind, name);
    AddExtensions(text, kind, traits, name);
    for (const wchar_t* file :
         {L"$(BDS)\\Bin\\CodeGear.Cpp.Targets",
          L"$(APPDATA)\\Embarcadero\\$(BDSAPPDATABASEDIR)\\$(PRODUCTVERSION)\\UserTools.proj",
          L"$(MSBuildProjectName).deployproj"}) {
        text.Line(L"<Import Project=\"" + std::wstring(file) + L"\" Condition=\"Exists('" + file + L"')\"/>");
    }
    text.Close();
    return "\xEF\xBB\xBF" + ToUtf8(text.Result());
}

} // namespace

std::vector<std::pair<std::wstring, std::wstring>> PlatformDefaults(Kind kind, std::wstring_view platform,
                                                                    const std::wstring& pch)
{
    const bool vcl = TraitsOf(kind).vcl;
    std::vector<std::pair<std::wstring, std::wstring>> properties;
    if (vcl && platform != L"Win64x") {
        properties.emplace_back(L"IncludePath", L"$(BDSINCLUDE)\\windows\\vcl;$(IncludePath)");
    }
    properties.emplace_back(L"DCC_Namespace", std::wstring(L"Winapi;System.Win;Data.Win;Datasnap.Win;Web.Win;Soap.Win;Xml.Win;") +
                                                  (platform == L"Win32" ? L"Bde;" : L"") + L"$(DCC_Namespace)");
    if (kind != Kind::StaticLibrary) {
        properties.emplace_back(L"BT_BuildType", L"Debug");
        properties.emplace_back(L"VerInfo_IncludeVerInfo", L"true");
        properties.emplace_back(L"VerInfo_Keys",
                                L"CompanyName=;FileDescription=$(MSBuildProjectName);FileVersion=1.0.0.0;InternalName=;LegalCopyright=;"
                                L"LegalTrademarks=;OriginalFilename=;ProgramID=com.embarcadero.$(MSBuildProjectName);"
                                L"ProductName=$(MSBuildProjectName);ProductVersion=1.0.0.0;Comments=");
        properties.emplace_back(L"VerInfo_Locale", L"1033");
    }
    if (kind == Kind::Vcl || kind == Kind::WinApi) {
        properties.emplace_back(L"Manifest_File", L"$(BDS)\\bin\\default_app.manifest");
    }
    if (!pch.empty()) {
        properties.emplace_back(L"BCC_PCHName_Clang", pch);
    }
    return properties;
}

std::vector<unit::File> Create(Kind kind, const fs::path& project, const std::wstring& guid)
{
    const fs::path directory = project.parent_path();
    const std::wstring name = project.stem().wstring();
    const Traits traits = TraitsOf(kind);
    const bool useVcl = traits.vcl && kind != Kind::Package;

    std::vector<unit::File> files;
    if (!traits.source.empty()) {
        files.push_back({directory / (name + L".cpp"), Source(std::string(kRule) + std::string(traits.source))});
    }
    files.push_back({directory / (name + L"PCH1.h"), Source(useVcl ? kVclHeader : kDefaultHeader)});
    if (kind == Kind::Vcl || kind == Kind::StaticLibrary) {
        std::vector<unit::File> unit = kind == Kind::Vcl ? unit::Create(unit::Kind::Form, directory / L"Unit1", "TForm1", {})
                                                         : unit::Create(unit::Kind::Unit, directory / L"Unit1", {}, {});
        std::ranges::move(unit, std::back_inserter(files));
    }
    files.push_back({project, ProjectText(kind, name, guid)});
    return files;
}

} // namespace newproject
