// Writes Res/VclPalette.txt: what the form designer needs to add components and event handlers. The pages of
// the palette are those that the design-time packages of C++Builder register, everything else comes from the
// components themselves and from the headers of the VCL.
//
// This is a program for C++Builder, not a part of CbprojEditor. With the bin folder of C++Builder in the PATH:
//
//   bcc32x -tC -tR -tU -tV VclPalette.cpp rtl.bpi vcl.bpi
//   VclPalette <folder of C++Builder> ..\Res\VclCatalog.txt ..\Res\VclPalette.txt
//
// The lines of the file, whose fields are separated by spaces:
//
//   page <name, which may have spaces>
//    <class>                                  one of its components
//   class <name> <unit> <component | graphic | window | container>
//     <property> = <value>                    what a new one stores; @ stands for its name
//   event <type> <unit> <result> (<parameters as C++Builder writes them>)
//
// A container is a window that takes other controls.

#include <vcl.h>
#include <System.Actions.hpp>
#include <System.Rtti.hpp>
#include <System.SysUtils.hpp>
#include <System.TypInfo.hpp>

#include <algorithm>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <stdio.h>
#include <string>
#include <vector>

using namespace System::Typinfo;

namespace {

std::vector<std::string> pages;
std::map<std::string, std::vector<std::string>> onPage;

std::string Narrow(const System::UnicodeString& text)
{
    return AnsiString(text).c_str();
}

void __fastcall TakeComponents(const System::UnicodeString page, TComponentClass const* classes,
                               const System::NativeInt high)
{
    const std::string name = Narrow(page);
    for (System::NativeInt i = 0; i <= high; ++i) {
        const std::string unit = Narrow(classes[i]->UnitName());
        if (unit.rfind("FMX.", 0) == 0) {
            continue;
        }
        if (std::find(pages.begin(), pages.end(), name) == pages.end()) {
            pages.push_back(name);
        }
        std::vector<std::string>& list = onPage[name];
        const std::string type = Narrow(classes[i]->ClassName());
        if (std::find(list.begin(), list.end(), type) == list.end()) {
            list.push_back(type);
        }
    }
}

void __fastcall TakeHidden(TComponentClass const*, const System::NativeInt) {}

void __fastcall TakeNonActiveX(TComponentClass const*, const System::NativeInt, TActiveXRegType) {}

void __fastcall TakeActions(const System::UnicodeString, TBasicActionClass const*, const System::NativeInt, TComponentClass) {}

/// The names of the pages and some values are resources, which a C++Builder in another language translates. The
/// packages themselves have the English ones.
HMODULE LoadUntranslated(const wchar_t* name)
{
    const auto module = reinterpret_cast<HMODULE>(LoadPackage(System::UnicodeString(name) + L"370.bpl")); // C++Builder 13
    for (auto loaded = LibModuleList; loaded; loaded = loaded->Next) {
        loaded->ResInstance = loaded->Instance;
    }
    ResStringCleanupCache();
    return module;
}

/// Calls the procedure Register of each unit in a package, as the IDE does.
void RegisterUnits(HMODULE module)
{
    const auto base = reinterpret_cast<const BYTE*>(module);
    const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const DWORD at = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
    if (!at) {
        return;
    }
    const auto exports = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(base + at);
    const auto names = reinterpret_cast<const DWORD*>(base + exports->AddressOfNames);
    std::vector<std::string> found;
    for (DWORD i = 0; i < exports->NumberOfNames; ++i) {
        const std::string name = reinterpret_cast<const char*>(base + names[i]);
        const std::string end = "@Register$qqrv";
        if (name.size() > end.size() && name.compare(name.size() - end.size(), end.size(), end) == 0) {
            found.push_back(name);
        }
    }
    // Again for each package, as some of them set these themselves when they are loaded.
    RegisterComponentsProc = TakeComponents;
    RegisterNoIconProc     = TakeHidden;
    RegisterNonActiveXProc = TakeNonActiveX;
    RegisterActionsProc    = TakeActions;
    for (const std::string& name : found) {
        try {
            reinterpret_cast<void(__fastcall*)()>(GetProcAddress(module, name.c_str()))();
        } catch (const System::Sysutils::Exception& error) { // most need the IDE for something else
            fprintf(stderr, "%s: %ls\n", name.c_str(), error.Message.c_str());
        } catch (...) {
            fprintf(stderr, "%s: unknown error\n", name.c_str());
        }
    }
}

struct Access : TControl { // the members are protected
    static bool TakesControls(TControl* control)
    {
        return static_cast<Access*>(control)->ControlStyle.Contains(csAcceptsControls);
    }
};

struct DesignAccess : TComponent {
    static void Design(TComponent* component) { static_cast<DesignAccess*>(component)->SetDesigning(true, true); }
};

/// What a component that was just put on a form stores.
std::vector<std::string> Stored(TComponent* component)
{
    const std::unique_ptr<TMemoryStream> binary(new TMemoryStream);
    const std::unique_ptr<TStringStream> text(new TStringStream);
    binary->WriteComponent(component);
    binary->Position = 0;
    ObjectBinaryToText(binary.get(), text.get());
    std::istringstream lines(Narrow(text->DataString));
    std::vector<std::string> result;
    std::string line;
    bool first = true;
    while (std::getline(lines, line)) {
        while (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line == "end" || line.rfind("  object ", 0) == 0) { // its parts are made again
            break;
        }
        if (!std::exchange(first, false)) {
            result.push_back(line);
        }
    }
    return result;
}

std::map<std::string, std::string> headers;

const std::string& Header(const std::string& root, const std::string& unit)
{
    const auto added = headers.insert({unit, {}});
    if (added.second) {
        for (const char* folder : {"rtl", "vcl"}) {
            std::ifstream file(root + "\\include\\windows\\" + folder + "\\" + unit + ".hpp", std::ios::binary);
            if (file) {
                std::ostringstream text;
                text << file.rdbuf();
                added.first->second = text.str();
                break;
            }
        }
    }
    return added.first->second;
}

/// The names as C++Builder writes them into a unit: without namespaces, except for those of the RTL that
/// Windows has for something else.
std::string Simple(std::string text)
{
    text = std::regex_replace(text, std::regex(R"(/\*.*?\*/)"), "");
    text = std::regex_replace(text, std::regex(R"(\bSystem::Word\b)"), "WORD");
    text = std::regex_replace(text, std::regex(R"(\b(?!System::(?:WideChar|LongInt|Byte|NativeInt|NativeUInt|ShortInt|Currency|Variant|TDateTime)\b)(?:[A-Z]\w*::)+(?=\w))"), "");
    text = std::regex_replace(text, std::regex(R"(\s*([*&]+)\s*)"), " $1");
    text = std::regex_replace(text, std::regex(R"(\* &)"), "*&");
    return std::regex_replace(std::regex_replace(text, std::regex(R"(\s+)"), " "), std::regex(R"(^ | $)"), "");
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc != 4) {
        fprintf(stderr, "VclPalette <folder of C++Builder> <VclCatalog.txt> <file>\n");
        return 1;
    }
    Application->Initialize();
    const System::UnicodeString root = ExcludeTrailingPathDelimiter(argv[1]);
    for (const wchar_t* name :
         {L"rtl", L"dbrtl", L"vcl", L"vclx", L"vcldb", L"vclimg", L"vclie", L"vclactnband", L"vclsmp", L"vcltouch",
          L"vclwinx", L"vclshlctrls", L"vcledge", L"xmlrtl", L"bindengine", L"bindcomp", L"bindcompvcl", L"dsnap",
          L"dsnapcon", L"DbxCommonDriver", L"dbexpress", L"dbxcds", L"adortl", L"inet", L"inetdb", L"soaprtl",
          L"IndySystem", L"IndyCore", L"IndyProtocols", L"IndyIPCommon", L"IndyIPClient", L"IndyIPServer",
          L"DataSnapCommon", L"DataSnapClient", L"RESTComponents", L"FireDACCommon", L"FireDAC", L"vclFireDAC",
          L"tethering", L"CloudService", L"bcbsmp", L"vcldsnap", L"vclribbon", L"vclwinxnav", L"Skia.Package.RTL",
          L"Skia.Package.VCL"}) {
        try {
            LoadUntranslated(name);
        } catch (const System::Sysutils::Exception& error) {
            fprintf(stderr, "%ls\n", error.Message.c_str());
        }
    }

    // Only what the catalog knows.
    std::set<std::string> known;
    std::set<std::string> events;
    {
        std::ifstream catalog(argv[2]);
        std::string line;
        while (std::getline(catalog, line)) {
            std::istringstream fields(line);
            std::string what, name;
            fields >> what >> name;
            if (what == "class") {
                known.insert(name);
            } else if (what == "event") {
                events.insert(name);
            }
        }
    }

    // Before the design-time packages, which bring classes of the IDE with the same names, such as a TMaskEdit.
    System::Rtti::TRttiContext context = System::Rtti::TRttiContext::Create();
    std::map<std::string, PTypeInfo> components;
    std::map<std::string, std::vector<std::string>> eventUnits;
    const auto types = context.GetTypes();
    for (int i = 0; i < types.Length; ++i) {
        const PTypeInfo type = types[i]->Handle;
        const std::string name = Narrow(types[i]->Name);
        if (types[i]->TypeKind == tkClass) {
            TMetaClass* const meta = GetTypeData(type)->ClassType;
            if (known.count(name) && meta->InheritsFrom(__classid(TComponent))) {
                PTypeInfo& kept = components[name];
                // Some names are there twice, such as TOleServer in System.Win.OleServers and in Vcl.OleServer.
                if (!kept || Narrow(GetTypeData(kept)->ClassType->UnitName()).rfind("System.", 0) != 0) {
                    kept = type;
                }
            }
        } else if (types[i]->TypeKind == tkMethod && events.count(name) && types[i]->IsPublicType) {
            const std::string full = Narrow(types[i]->QualifiedName);
            const std::string unit = full.substr(0, full.size() - name.size() - 1); // the name may have a class in it
            if (unit.rfind("FMX.", 0) != 0) {
                eventUnits[name].push_back(unit);
            }
        }
    }

    for (const wchar_t* name :
         {L"dclstd", L"dclwinx", L"dcl31w", L"dclvcldb", L"dclxml", L"dclbindcomp",
          L"dclbindcompvcl", L"dclact", L"dclsmp", L"dclbcbsmp", L"dcltouch", L"dcledge", L"dclie", L"dclshare",
          L"dclado", L"dclmid", L"dclmcn", L"dcldsnapxml", L"dclnet", L"dclnetdb", L"dclsoap", L"dclsoapmidas",
          L"dclsoapserver", L"dclsockets", L"dclRESTComponents", L"dclRESTBackendComponents", L"dcltethering",
          L"dclCloudService", L"dclFireDAC", L"dclVclFireDAC", L"dclIPIndyImpl", L"dclIndyCore", L"dclIndyProtocols",
          L"dclribbon", L"dclwinxnav", L"Skia.Package.VCL.Designtime"}) {
        try {
            RegisterUnits(LoadUntranslated(name));
        } catch (const System::Sysutils::Exception& error) {
            fprintf(stderr, "%ls: %ls\n", name, error.Message.c_str());
        }
    }

    // These register themselves in the IDE only. The first line is from Property Editors\\DBReg.pas; for the others
    // there is no source, so that their place on these pages is an assumption.
    const auto add = [](const char* page, std::initializer_list<const char*> classes) {
        if (std::find(pages.begin(), pages.end(), page) == pages.end()) {
            pages.push_back(page);
        }
        onPage[page].insert(onPage[page].begin(), classes.begin(), classes.end());
    };
    add("Data Access", {"TDataSource"});
    add("dbExpress", {"TSQLConnection", "TSQLDataSet", "TSQLQuery", "TSQLStoredProc", "TSQLTable", "TSQLServerMethod",
                      "TSQLMonitor", "TSimpleDataSet"});
    const auto append = [](const char* page, std::initializer_list<const char*> classes) {
        onPage[page].insert(onPage[page].end(), classes.begin(), classes.end());
    };
    append("Additional", {"TActionManager", "TActionMainMenuBar", "TActionToolBar", "TXPColorMap", "TStandardColorMap",
                          "TTwilightColorMap", "TCustomizeDlg"});

    FILE* const file = _wfopen(argv[3], L"wb");
    if (!file) {
        return 1;
    }
    std::set<std::string> shown;
    // The first ones in the order of the IDE, the others as they were registered.
    const std::vector<std::string> order{"Standard", "Additional", "Win32", "System", "Win 3.1", "Dialogs",
                                         "Data Access", "Data Controls", "dbExpress", "Xml", "LiveBindings"};
    std::stable_sort(pages.begin(), pages.end(), [&order](const std::string& a, const std::string& b) {
        return std::find(order.begin(), order.end(), a) < std::find(order.begin(), order.end(), b);
    });
    for (const std::string& page : pages) {
        std::vector<std::string> list = onPage[page];
        list.erase(std::remove_if(list.begin(), list.end(), [&](const std::string& c) { return !known.count(c); }), list.end());
        if (list.empty()) {
            continue;
        }
        fprintf(file, "page %s\n", page.c_str());
        for (const std::string& type : list) {
            fprintf(file, " %s\n", type.c_str());
            shown.insert(type);
        }
    }

    for (const auto& entry : components) {
        const std::string& name = entry.first;
        TMetaClass* const meta = GetTypeData(entry.second)->ClassType;
        const std::string unit = Narrow(meta->UnitName());
        std::string kind = !meta->InheritsFrom(__classid(TControl))     ? "component"
                           : !meta->InheritsFrom(__classid(TWinControl)) ? "graphic"
                                                                         : "window";
        std::vector<std::string> lines;
        const bool custom = name.rfind("TCustom", 0) == 0; // which may be abstract
        // It fails halfway, and then the controls after it are not visible.
        const bool harmful = name == "TRibbonStyleMainPopupMenu";
        if (!custom && !harmful && !meta->InheritsFrom(__classid(TCustomForm)) && !meta->InheritsFrom(__classid(TDataModule))) {
            try {
                // Not freed: some of them do not survive that outside of a real form.
                TForm* const form = new TForm(static_cast<TComponent*>(nullptr), 0);
                form->Font->Name = L"Segoe UI";
                form->Font->Height = -12;
                form->SetBounds(0, 0, 640, 480);
                DesignAccess::Design(form);
                TComponent* component = nullptr;
                Application->CreateForm(meta, &component);
                if (component->Owner) {
                    component->Owner->RemoveComponent(component);
                }
                form->InsertComponent(component);
                if (const auto control = dynamic_cast<TControl*>(component)) {
                    if (kind == "window" && Access::TakesControls(control)) {
                        kind = "container";
                    }
                    if (shown.count(name)) {
                        control->Parent = form;
                    }
                }
                if (shown.count(name)) {
                    component->Name = L"NewName1";
                    lines = Stored(component);
                }
            } catch (const System::Sysutils::Exception& error) {
                fprintf(stderr, "%s: %ls\n", name.c_str(), error.Message.c_str());
            } catch (...) {
                fprintf(stderr, "%s: unknown error\n", name.c_str());
            }
        }
        fprintf(file, "class %s %s %s\n", name.c_str(), unit.c_str(), kind.c_str());
        for (std::string line : lines) {
            if (std::regex_search(line, std::regex(R"(^  (Left|Top|TabOrder|Explicit\w+|Date|Time) = )"))) {
                continue;
            }
            const size_t at = line.find("NewName1");
            if (at != std::string::npos) {
                line.replace(at, 8, "@");
            }
            fprintf(file, "%s\n", line.c_str());
        }
    }

    const std::string folder = Narrow(root);
    for (const auto& event : eventUnits) {
        const std::regex pattern(R"(typedef ([^;\n]*?) ?__fastcall \(__closure \*)" +
                                 event.first.substr(event.first.rfind('.') + 1) + R"(\)\(([^;\n]*)\);)");
        bool found = false;
        for (const std::string& unit : event.second) { // units of the IDE have no header
            std::smatch match;
            if (found || !std::regex_search(Header(folder, unit), match, pattern)) {
                continue;
            }
            found = true;
            std::string result = Simple(match[1].str());
            result.erase(std::remove(result.begin(), result.end(), ' '), result.end());
            std::string parameters = match[2].str() == "void" ? std::string() : Simple(match[2].str());
            const std::string rest = match.suffix().str();
            if (std::regex_search(rest, match, pattern)) { // the other one of #ifndef _WIN64
                const std::string wide = Simple(match[2].str());
                std::string common;
                for (size_t i = 0, k = 0; k < wide.size();) {
                    if (wide.compare(k, 7, "__int64") == 0 && parameters.compare(i, 7, "__int64") != 0) {
                        common += "NativeInt";
                        i += 3; // int
                        k += 7;
                    } else {
                        common += wide[k++];
                        ++i;
                    }
                }
                parameters = common;
            }
            fprintf(file, "event %s %s %s (%s)\n", event.first.c_str(), unit.c_str(), result.c_str(), parameters.c_str());
        }
        if (!found) {
            fprintf(stderr, "%s: not in the header of %s\n", event.first.c_str(), event.second.front().c_str());
        }
    }
    fclose(file);
    fflush(stderr);
    ExitProcess(0); // the packages do not expect to be unloaded in this order
}
