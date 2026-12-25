// Writes Res/VclCatalog.txt: the published properties of the components of C++Builder, which the form
// designer needs for the properties that a form does not set. All of it comes from the run-time type
// information of the runtime packages.
//
// This is a program for C++Builder, not a part of CbprojEditor. With the bin folder of C++Builder in the PATH:
//
//   bcc32x -tC -tR -tU -tV VclCatalog.cpp rtl.bpi vcl.bpi
//   VclCatalog ..\Res\VclCatalog.txt ..\Res\VclUnits.txt
//
// The lines of the file, whose fields are separated by spaces:
//
//   enum    <type> <first value> <names...>
//   set     <type> <type of its elements>
//   int     <type> <minimum> <maximum>
//   float, char, string, variant, other  <type>
//   event   <type> <types of the parameters...> [=<type of the result>]
//   items   <collection> <class of its items>
//   class   <name> <base class or ->
//   class   TActionClientItem:<command style> TActionClientItem   with the class of its CommandProperties then
//   <space><place> <property> <type> [<default> | ro]   what the class adds to its base class or changes
//
// The place is where C++Builder writes the property, relative to the others.
//
// Res/VclUnits.txt has the units of all public types, also of those that are not published, for the online
// help. It has a line for each unit:
//
//   <unit> <types...>

#include <vcl.h>
#include <System.Rtti.hpp>
#include <System.SysUtils.hpp>
#include <System.TypInfo.hpp>

#include <algorithm>
#include <map>
#include <set>
#include <stdio.h>
#include <string>
#include <vector>

using namespace System::Typinfo;

namespace {

const int kNoDefault = static_cast<int>(0x80000000);

struct Published {
    std::string name; // empty for a place without a property
    std::string type;
    std::string standard;
    PTypeInfo info;
};

struct Enumeration {
    int first;
    std::vector<std::string> names;
};

std::map<std::string, Enumeration> enumerations;
std::map<std::string, std::string> sets;
std::map<std::string, std::string> items;
std::map<std::string, PTypeInfo> classes;

std::string Narrow(const System::UnicodeString& text)
{
    return AnsiString(text).c_str();
}

std::string NameOf(PTypeInfo type)
{
    return Narrow(GetTypeName(type));
}

bool IsClass(PTypeInfo type, TMetaClass* base)
{
    return type && type->Kind == tkClass && GetTypeData(type)->ClassType->InheritsFrom(base);
}

bool HasOrdinalDefault(PTypeInfo type)
{
    return type->Kind == tkInteger || type->Kind == tkEnumeration || type->Kind == tkSet || type->Kind == tkChar ||
           type->Kind == tkWChar;
}

/// Those of the base classes as well, each at its place.
std::vector<Published> PropertiesOf(PTypeInfo type)
{
    const int count = GetTypeData(type)->PropCount;
    std::vector<Published> result(count);
    if (count == 0) {
        return result;
    }
    std::vector<PPropInfo> list(count);
    GetPropInfos(type, reinterpret_cast<PPropList>(list.data()));
    for (int i = 0; i < count; ++i) {
        const PPropInfo property = list[i];
        if (!property || !property->PropType || !*property->PropType) {
            continue;
        }
        const PTypeInfo info = *property->PropType;
        std::string standard;
        if (!property->SetProc) {
            standard = "ro";
        } else if (property->Default != kNoDefault && HasOrdinalDefault(info)) {
            standard = std::to_string(static_cast<int>(property->Default));
        }
        result[i] = {Narrow(GetPropName(property)), NameOf(info), standard, info};
    }
    return result;
}

void AddEnumeration(PTypeInfo type)
{
    const std::string name = NameOf(type);
    const PTypeData data = GetTypeData(type);
    if (enumerations.count(name) || static_cast<long long>(data->MaxValue) - data->MinValue > 400) {
        return;
    }
    Enumeration& enumeration = enumerations[name];
    enumeration.first = data->MinValue;
    for (int i = data->MinValue; i <= data->MaxValue; ++i) {
        enumeration.names.push_back(Narrow(GetEnumName(type, i)));
    }
}

/// With its base classes and all that its properties need.
void AddClass(PTypeInfo type)
{
    if (!classes.insert({NameOf(type), type}).second) {
        return;
    }
    if (GetTypeData(type)->ParentInfo) {
        AddClass(*GetTypeData(type)->ParentInfo);
    }
    for (const Published& property : PropertiesOf(type)) {
        if (!property.info) {
            continue;
        }
        if (property.info->Kind == tkEnumeration) {
            AddEnumeration(property.info);
        } else if (property.info->Kind == tkSet) {
            PTypeInfo* const element = GetTypeData(property.info)->CompType;
            if (element && (*element)->Kind == tkEnumeration) {
                AddEnumeration(*element);
                sets[property.type] = NameOf(*element);
            }
        } else if (IsClass(property.info, __classid(TPersistent))) {
            AddClass(property.info);
        }
    }
}

/// Only an object knows the class of the items in its collections, so this creates the component.
void AddItemClasses(PTypeInfo type)
{
    std::vector<Published> collections;
    for (const Published& property : PropertiesOf(type)) {
        if (IsClass(property.info, __classid(TCollection)) && !items.count(property.type)) {
            collections.push_back(property);
        }
    }
    if (collections.empty() || NameOf(type).rfind("TCustom", 0) == 0) { // which may be abstract
        return;
    }
    TComponent* component = nullptr;
    try {
        Application->CreateForm(GetTypeData(type)->ClassType, &component); // any component will do
    } catch (...) {
        return;
    }
    for (const Published& property : collections) {
        try {
            const auto collection =
                dynamic_cast<TCollection*>(GetObjectProp(component, System::UnicodeString(property.name.c_str())));
            if (!collection) {
                continue;
            }
            if (const auto item = static_cast<PTypeInfo>(collection->ItemClass->ClassInfo())) {
                items[property.type] = NameOf(item);
                AddClass(item);
            }
        } catch (...) {
        }
    }
}

/// The class of the command properties of an item in an action bar for each of its command styles, as
/// Vcl.ActnMan.pas creates them. With csCustom, the program chooses the class.
const std::pair<const char*, const char*> kCommandProperties[] = {
    {"csButton", "TButtonProperties"},     {"csMenu", "TMenuProperties"},         {"csSeparator", "TTextProperties"},
    {"csText", "TTextProperties"},         {"csGallery", "TGalleryProperties"},   {"csComboBox", "TComboBoxProperties"},
    {"csCheckBox", "TCheckBoxProperties"}, {"csRadioButton", "TCheckBoxProperties"}, {"csControl", "TControlProperties"}};

/// Of the unit Vcl.ActnMan. No property and no new component leads to these.
void AddActionBarClasses(System::Rtti::TRttiContext& context)
{
    const auto add = [&context](const std::string& name) {
        const auto type = context.FindType(System::UnicodeString(("Vcl.ActnMan." + name).c_str()));
        if (!type) {
            fprintf(stderr, "%s: not found\n", name.c_str());
            return false;
        }
        AddClass(type->Handle);
        return true;
    };
    if (add("TActionClientItem")) {
        items["TActionClients"] = "TActionClientItem";
    }
    for (const auto& style : kCommandProperties) {
        add(style.second);
    }
}

void WriteCommandProperties(FILE* file)
{
    const auto item = classes.find("TActionClientItem");
    if (item == classes.end()) {
        return;
    }
    const std::vector<Published> properties = PropertiesOf(item->second);
    const auto found = std::find_if(properties.begin(), properties.end(),
                                    [](const Published& property) { return property.name == "CommandProperties"; });
    if (found == properties.end()) {
        fprintf(stderr, "TActionClientItem: no CommandProperties\n");
        return;
    }
    for (const auto& style : kCommandProperties) {
        if (classes.count(style.second)) {
            fprintf(file, "class TActionClientItem:%s TActionClientItem\n %d CommandProperties %s\n", style.first,
                    static_cast<int>(found - properties.begin()), style.second);
        }
    }
}

void WriteType(FILE* file, System::Rtti::TRttiContext& context, const std::string& name, PTypeInfo type)
{
    const char* const text = name.c_str();
    switch (type->Kind) {
    case tkInteger: {
        long long low  = GetTypeData(type)->MinValue;
        long long high = GetTypeData(type)->MaxValue;
        if (low > high) { // unsigned
            low  = static_cast<unsigned>(low);
            high = static_cast<unsigned>(high);
        }
        fprintf(file, "int %s %lld %lld\n", text, low, high);
        break;
    }
    case tkInt64:
        fprintf(file, "int %s -9223372036854775808 9223372036854775807\n", text);
        break;
    case tkFloat:
        fprintf(file, "float %s\n", text);
        break;
    case tkChar:
    case tkWChar:
        fprintf(file, "char %s\n", text);
        break;
    case tkString:
    case tkLString:
    case tkWString:
    case tkUString:
        fprintf(file, "string %s\n", text);
        break;
    case tkVariant:
        fprintf(file, "variant %s\n", text);
        break;
    case tkMethod: {
        fprintf(file, "event %s", text);
        if (const auto method = dynamic_cast<System::Rtti::TRttiMethodType*>(context.GetType(type))) {
            const auto parameters = method->GetParameters();
            for (int i = 0; i < parameters.Length; ++i) {
                const auto parameter = parameters[i]->ParamType;
                fprintf(file, " %s", parameter ? Narrow(parameter->Name).c_str() : "?");
            }
            if (method->ReturnType) {
                fprintf(file, " =%s", Narrow(method->ReturnType->Name).c_str());
            }
        }
        fprintf(file, "\n");
        break;
    }
    default:
        fprintf(file, "other %s\n", text);
        break;
    }
}

/// After its base class.
void WriteClass(FILE* file, std::set<std::string>& written, PTypeInfo type)
{
    if (!written.insert(NameOf(type)).second) {
        return;
    }
    std::vector<Published> base;
    std::string baseName = "-";
    if (GetTypeData(type)->ParentInfo) {
        const PTypeInfo parent = *GetTypeData(type)->ParentInfo;
        WriteClass(file, written, parent);
        base     = PropertiesOf(parent);
        baseName = NameOf(parent);
    }
    fprintf(file, "class %s %s\n", NameOf(type).c_str(), baseName.c_str());
    const std::vector<Published> properties = PropertiesOf(type);
    for (size_t i = 0; i < properties.size(); ++i) {
        const Published& own = properties[i];
        if (own.name.empty() || (i < base.size() && base[i].name == own.name && base[i].type == own.type &&
                                 base[i].standard == own.standard)) {
            continue;
        }
        fprintf(file, " %d %s %s%s%s\n", static_cast<int>(i), own.name.c_str(), own.type.c_str(),
                own.standard.empty() ? "" : " ", own.standard.c_str());
    }
}

/// Types in others have their name in front, such as "TCustomButton.TButtonStyle".
bool WriteUnits(const wchar_t* path, System::Rtti::TRttiContext& context)
{
    std::map<std::string, std::set<std::string>> units;
    const auto types = context.GetTypes();
    for (int i = 0; i < types.Length; ++i) {
        if (!types[i]->IsPublicType) {
            continue;
        }
        const std::string full = Narrow(types[i]->QualifiedName); // "Vcl.StdCtrls.TCustomButton.TButtonStyle"
        const std::string name = NameOf(types[i]->Handle);
        if (name.empty() || full.size() < name.size() + 2 || full.find_first_of("<>, :@") != std::string::npos ||
            full.compare(full.size() - name.size(), name.size(), name) != 0) { // generic ones
            continue;
        }
        units[full.substr(0, full.size() - name.size() - 1)].insert(name);
    }
    FILE* const file = _wfopen(path, L"wb");
    if (!file) {
        return false;
    }
    for (const auto& unit : units) {
        fprintf(file, "%s", unit.first.c_str());
        for (const std::string& name : unit.second) {
            fprintf(file, " %s", name.c_str());
        }
        fprintf(file, "\n");
    }
    fclose(file);
    return true;
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc != 3) {
        fprintf(stderr, "VclCatalog <file> <file for the units>\n");
        return 1;
    }
    Application->Initialize();
    for (const wchar_t* name :
         {L"rtl", L"dbrtl", L"vcl", L"vclx", L"vcldb", L"vclimg", L"vclie", L"vclactnband", L"vclsmp", L"vcltouch",
          L"vclwinx", L"vclshlctrls", L"vcledge", L"xmlrtl", L"bindengine", L"bindcomp", L"bindcompvcl", L"dsnap",
          L"dsnapcon", L"DbxCommonDriver", L"dbexpress", L"dbxcds", L"adortl", L"inet", L"inetdb", L"soaprtl",
          L"IndySystem", L"IndyCore", L"IndyProtocols", L"IndyIPCommon", L"IndyIPClient", L"IndyIPServer",
          L"DataSnapCommon", L"DataSnapClient", L"RESTComponents", L"FireDACCommon", L"FireDAC", L"vclFireDAC",
          L"tethering", L"CloudService", L"bcbsmp", L"vcldsnap", L"vclribbon", L"vclwinxnav", L"Skia.Package.RTL",
          L"Skia.Package.VCL"}) {
        try {
            LoadPackage(System::UnicodeString(name) + L"370.bpl"); // the version of C++Builder 13
        } catch (const System::Sysutils::Exception& error) {
            fprintf(stderr, "%ls\n", error.Message.c_str());
        }
    }

    System::Rtti::TRttiContext context = System::Rtti::TRttiContext::Create();
    std::map<std::string, PTypeInfo> components;
    const auto types = context.GetTypes();
    for (int i = 0; i < types.Length; ++i) {
        if (types[i]->TypeKind == tkClass && IsClass(types[i]->Handle, __classid(TComponent))) {
            components[NameOf(types[i]->Handle)] = types[i]->Handle;
        }
    }
    for (const auto& component : components) {
        AddClass(component.second);
    }
    for (const auto& component : components) {
        AddItemClasses(component.second);
    }
    AddActionBarClasses(context);

    FILE* const file = _wfopen(argv[1], L"wb");
    if (!file || !WriteUnits(argv[2], context)) {
        return 1;
    }
    for (const auto& enumeration : enumerations) {
        fprintf(file, "enum %s %d", enumeration.first.c_str(), enumeration.second.first);
        for (const std::string& name : enumeration.second.names) {
            fprintf(file, " %s", name.c_str());
        }
        fprintf(file, "\n");
    }
    for (const auto& set : sets) {
        fprintf(file, "set %s %s\n", set.first.c_str(), set.second.c_str());
    }
    std::map<std::string, PTypeInfo> others;
    for (const auto& known : classes) {
        for (const Published& property : PropertiesOf(known.second)) {
            if (property.info && property.info->Kind != tkClass && property.info->Kind != tkEnumeration &&
                property.info->Kind != tkSet) {
                others[property.type] = property.info;
            }
        }
    }
    for (const auto& other : others) {
        WriteType(file, context, other.first, other.second);
    }
    for (const auto& item : items) {
        fprintf(file, "items %s %s\n", item.first.c_str(), item.second.c_str());
    }
    std::set<std::string> written;
    for (const auto& known : classes) {
        WriteClass(file, written, known.second);
    }
    WriteCommandProperties(file);
    fclose(file);
    TerminateProcess(GetCurrentProcess(), 0); // not all of the components survive their end without a window
    return 0;
}
