// The properties of Delphi objects, such as those of the VCL, from the type information that is in the program itself. What is
// in the .pdb files knows only the fields.

#include "DebugValues.h"

#include <dbghelp.h>
#include <oleauto.h>

#include <algorithm>
#include <cwctype>
#include <format>
#include <utility>

namespace {

/// TTypeKind of System.TypInfo.
enum TypeKind : BYTE {
    kInteger = 1, kChar = 2, kEnumeration = 3, kFloat = 4, kShortString = 5, kSet = 6, kClass = 7, kMethod = 8, kWideChar = 9,
    kAnsiString = 10, kWideString = 11, kInterface = 15, kInt64 = 16, kDynamicArray = 17, kUnicodeString = 18, kClassRef = 19,
    kPointer = 20, kProcedure = 21,
};

constexpr ULONG64 kSlotMask    = 0xFF00000000000000; // of the getter of a property
constexpr ULONG64 kSlotField   = 0xFF00000000000000; // the rest is the offset of a field
constexpr ULONG64 kSlotVirtual = 0xFE00000000000000; // or that in the table of virtual methods
constexpr int kNoIndex         = static_cast<int>(0x80000000);
constexpr int kMaxAncestors    = 50;
constexpr int kMaxProperties   = 2000; // of one class
constexpr ULONG64 kPropertySize = 42;  // TPropInfo up to its name

long long Extended(unsigned long long value, size_t size)
{
    const unsigned long long sign = 1ull << (size * 8 - 1);
    return size >= 8 ? static_cast<long long>(value) : static_cast<long long>((value ^ sign) - sign);
}

} // namespace

namespace debug {

/// The functions of Delphi have their names in the way of the linker, such as "_ZN3Vcl5Forms12TApplication3RunEv".
std::wstring FunctionName(std::wstring name)
{
    size_t at = name.starts_with(L"_ZN") ? 3 : name.starts_with(L"ZN") ? 2 : name.npos;
    if (at == name.npos) {
        return name;
    }
    std::wstring result;
    while (at < name.size() && std::iswdigit(name[at])) {
        size_t size = 0;
        while (at < name.size() && std::iswdigit(name[at])) {
            size = std::min(size * 10 + static_cast<size_t>(name[at++] - L'0'), name.size());
        }
        const std::wstring part = name.substr(at, size);
        at += part.size();
        result += (result.empty() ? L"" : L"::") + part;
    }
    return result.empty() ? name : result;
}

std::wstring Values::SymbolName(ULONG64 address) const
{
    const HMODULE library = GetModuleHandleW(L"dbghelp.dll");
    static const auto find = library ? reinterpret_cast<decltype(&SymFromAddrW)>(
                                           reinterpret_cast<void*>(GetProcAddress(library, "SymFromAddrW")))
                                     : nullptr;
    alignas(SYMBOL_INFOW) BYTE buffer[sizeof(SYMBOL_INFOW) + 2 * MAX_SYM_NAME]{};
    auto* symbol         = reinterpret_cast<SYMBOL_INFOW*>(buffer);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFOW);
    symbol->MaxNameLen   = MAX_SYM_NAME;
    DWORD64 distance     = 0;
    if (!find || !find(process_, address, &distance, symbol) || distance != 0) { // the name of another function would mislead
        return std::format(L"0x{:x}", address);
    }
    return FunctionName(symbol->Name);
}

/// Of the address of a ShortString; empty if it is none that is a name.
std::wstring Values::DelphiName(ULONG64 address) const
{
    const BYTE length = address < 0x10000 ? BYTE{0} : At<BYTE>(address).value_or(0);
    std::string text(length, '\0');
    if (length == 0 || read_(address + 1, text.data(), length) != length ||
        !std::ranges::all_of(text, [](char c) { return static_cast<unsigned char>(c) > ' '; })) {
        return {};
    }
    std::wstring wide(length, L'\0');
    wide.resize(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), length, wide.data(), length)));
    return wide;
}

/// TTypeData follows the name.
ULONG64 Values::DelphiTypeData(ULONG64 info) const
{
    return info + 2 + At<BYTE>(info + 1).value_or(0);
}

/// Of a property; nothing if that is not one. The length that it takes in the list is known then.
std::optional<Member> Values::DelphiProperty(ULONG64 object, ULONG64 property) const
{
    const std::wstring name = DelphiName(property + kPropertySize);
    const ULONG64 type      = At<ULONG64>(property).value_or(0);
    const ULONG64 info      = type < 0x10000 ? 0 : At<ULONG64>(type).value_or(0);
    if (name.empty() || info < 0x10000 || DelphiName(info + 1).empty()) {
        return std::nullopt;
    }
    const ULONG64 getter = At<ULONG64>(property + 8).value_or(0);
    const int index      = At<int>(property + 32).value_or(kNoIndex);
    Object value{.kind = Object::Kind::Delphi, .info = info};
    if (getter == 0) { // it can only be written
        value.kind = Object::Kind::Getter;
    } else if ((getter & kSlotMask) == kSlotField) {
        value.address = object + (getter & ~kSlotMask);
    } else {
        value.kind    = Object::Kind::Getter;
        value.address = object;
        value.code    = getter;
        if ((getter & kSlotMask) == kSlotVirtual) {
            const ULONG64 table = At<ULONG64>(object).value_or(0);
            value.code = At<ULONG64>(table + (getter & ~kSlotMask)).value_or(0);
        }
        if (index != kNoIndex) {
            value.index = index;
        }
    }
    return Member{name, std::move(value)};
}

/// Also those of the ancestors, sorted by name.
std::vector<Member> Values::DelphiProperties(ULONG64 object) const
{
    std::vector<Member> members;
    const auto add = [&](ULONG64 property) {
        std::optional<Member> member = DelphiProperty(object, property);
        if (!member) {
            return false;
        }
        const bool readable = member->object.kind != Object::Kind::Getter || member->object.code != 0;
        // A descendant can have changed it.
        if (readable && std::ranges::find(members, member->name, &Member::name) == members.end()) {
            members.push_back(std::move(*member));
        }
        return true;
    };
    ULONG64 info = DelphiClassInfo(object);
    for (int i = 0; i < kMaxAncestors && info >= 0x10000 && At<BYTE>(info) == kClass; ++i) {
        const ULONG64 data = DelphiTypeData(info);
        ULONG64 at = data + 18 + 1 + At<BYTE>(data + 18).value_or(0); // after the class, the parent, a number and the unit
        const int published = At<WORD>(at).value_or(0);
        at += 2;
        bool good = published <= kMaxProperties;
        for (int k = 0; k < published && good; ++k) {
            good = add(at);
            at += kPropertySize + 1 + At<BYTE>(at + kPropertySize).value_or(0);
        }
        // Then the public ones, if the class has the information about them.
        const int all = good ? At<WORD>(at).value_or(0) : 0;
        at += 2;
        for (int k = 0; k < all && all <= kMaxProperties; ++k) {
            const ULONG64 property = At<ULONG64>(at + 1).value_or(0);
            if (At<BYTE>(at).value_or(0xFF) > 3 || property < 0x10000 || !add(property)) {
                break;
            }
            at += 9 + std::max<WORD>(2, At<WORD>(at + 9).value_or(2)); // with its attributes
        }
        const ULONG64 parent = At<ULONG64>(data + 8).value_or(0);
        info = parent < 0x10000 ? 0 : At<ULONG64>(parent).value_or(0);
    }
    std::ranges::sort(members, [](const Member& a, const Member& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    return members;
}

std::optional<size_t> Values::DelphiSize(ULONG64 info) const
{
    constexpr size_t kOrdinal[]{1, 1, 2, 2, 4, 4};
    const BYTE order = At<BYTE>(DelphiTypeData(info)).value_or(0xFF);
    switch (At<BYTE>(info).value_or(0)) {
    case kInteger:
    case kChar:
    case kEnumeration:
    case kWideChar:
        return order < 6 ? std::optional(kOrdinal[order]) : std::nullopt;
    case kSet:
        return order < 6 ? std::optional(kOrdinal[order]) : (order & 0x80) ? std::optional<size_t>(order & 0x7F) : std::nullopt;
    case kFloat:
        return order == 0 ? 4 : 8;
    case kMethod:
        return 16;
    case kClass:
    case kAnsiString:
    case kWideString:
    case kInterface:
    case kInt64:
    case kDynamicArray:
    case kUnicodeString:
    case kClassRef:
    case kPointer:
    case kProcedure:
        return 8;
    default:
        return std::nullopt;
    }
}

Values::ResultPlace Values::DelphiResultPlace(ULONG64 info) const
{
    switch (At<BYTE>(info).value_or(0)) {
    case kFloat:
        return At<BYTE>(DelphiTypeData(info)).value_or(0) < 3 ? ResultPlace::Xmm : ResultPlace::Rax; // the others are integers
    case kAnsiString:
    case kWideString:
    case kUnicodeString:
    case kInterface:
    case kDynamicArray:
    case kMethod:
        return ResultPlace::Memory;
    case kSet: {
        const size_t size = DelphiSize(info).value_or(0);
        return size == 1 || size == 2 || size == 4 || size == 8 ? ResultPlace::Rax : ResultPlace::None;
    }
    default:
        return DelphiSize(info) ? ResultPlace::Rax : ResultPlace::None;
    }
}

/// Of an enumeration.
std::wstring Values::DelphiEnumerator(ULONG64 info, long long value) const
{
    const ULONG64 data = DelphiTypeData(info);
    const ULONG64 base = At<ULONG64>(data + 9).value_or(0);
    const ULONG64 whole = base < 0x10000 ? 0 : At<ULONG64>(base).value_or(0);
    if (whole >= 0x10000 && whole != info) { // it is a part of another one, which has the names
        return At<BYTE>(whole) == kEnumeration ? DelphiEnumerator(whole, value) : std::wstring();
    }
    const int least = At<int>(data + 1).value_or(0);
    const int most  = At<int>(data + 5).value_or(-1);
    if (least < 0) { // such as ByteBool
        return value == 0 ? L"False" : L"True";
    }
    if (value < least || value > most || most - least > 1000) {
        return {};
    }
    ULONG64 name = data + 17;
    for (long long i = least; i < value; ++i) {
        name += 1 + At<BYTE>(name).value_or(0);
    }
    return DelphiName(name);
}

Description Values::DescribeDelphi(const Object& object) const
{
    Description result;
    if (object.kind == Object::Kind::Properties) {
        return {L"{" + DelphiClass(object.address) + L"}", L"", true};
    }
    const ULONG64 info = object.info;
    const ULONG64 data = DelphiTypeData(info);
    const BYTE kind    = At<BYTE>(info).value_or(0);
    result.type        = DelphiName(info + 1);
    if (object.kind == Object::Kind::Getter) {
        result.value      = L"<expand to call " + SymbolName(object.code) + L">";
        result.expandable = object.code != 0 && DelphiResultPlace(info) != ResultPlace::None;
        if (!result.expandable) {
            result.value = L"<not available>";
        }
        return result;
    }
    const size_t size = DelphiSize(info).value_or(0);
    unsigned long long bits = 0;
    if (size > 0 && !Read(object, 0, &bits, std::min<size_t>(size, 8))) {
        result.value = L"<cannot be read>";
        return result;
    }
    const BYTE order = At<BYTE>(data).value_or(0);
    const std::wstring address = bits == 0 ? L"nullptr" : std::format(L"0x{:x}", bits);
    switch (kind) {
    case kInteger: {
        const bool hasSign = order == 0 || order == 2 || order == 4;
        result.value = std::to_wstring(hasSign ? Extended(bits, size) : static_cast<long long>(bits));
        if (result.type == L"TColor") {
            result.value += std::format(L" (0x{:08x})", bits);
        }
        break;
    }
    case kChar:
    case kWideChar:
        result.value = bits >= 0x20 && bits != 0x7F && (size > 1 || bits < 0x7F)
                           ? std::format(L"{} '{}'", bits, static_cast<wchar_t>(bits)) : std::to_wstring(bits);
        break;
    case kEnumeration: {
        const std::wstring name = DelphiEnumerator(info, static_cast<long long>(bits));
        result.value = name.empty() ? std::to_wstring(bits) : name == L"True" ? L"true" : name == L"False" ? L"false"
                                                                                        : std::format(L"{} ({})", name, bits);
        break;
    }
    case kFloat:
        if (size == 4) {
            result.value = std::format(L"{}", Get<float>(object).value_or(0));
        } else if (order == 4) { // Currency
            result.value = std::format(L"{}", static_cast<double>(static_cast<long long>(bits)) / 10000);
        } else if (order == 3) { // Comp
            result.value = std::to_wstring(static_cast<long long>(bits));
        } else {
            const double number = Get<double>(object).value_or(0);
            SYSTEMTIME time{};
            result.value = std::format(L"{}", number);
            if ((result.type == L"TDateTime" || result.type == L"TDate" || result.type == L"TTime") &&
                VariantTimeToSystemTime(number, &time)) {
                result.value += std::format(L" ({:04}-{:02}-{:02} {:02}:{:02}:{:02})", time.wYear, time.wMonth, time.wDay, time.wHour,
                                            time.wMinute, time.wSecond);
            }
        }
        break;
    case kInt64:
        result.value = std::to_wstring(static_cast<long long>(bits));
        break;
    case kShortString: {
        const BYTE length = Get<BYTE>(object).value_or(0);
        result.value = object.address == 0 ? L"?" : length == 0 ? L"\"\"" : Text(object.address + 1, 1, length, CP_ACP);
        break;
    }
    case kAnsiString:
        result.value = bits == 0 ? L"\"\"" : Text(bits, 1, static_cast<size_t>(std::max(0, At<int>(bits - 4).value_or(0))),
                                                  At<WORD>(bits - 12).value_or(CP_ACP));
        break;
    case kUnicodeString:
        result.value = bits == 0 ? L"L\"\"" : Text(bits, 2, static_cast<size_t>(std::max(0, At<int>(bits - 4).value_or(0))), 0);
        break;
    case kWideString:
        result.value = bits == 0 ? L"L\"\"" : Text(bits, 2, At<DWORD>(bits - 4).value_or(0) / 2, 0);
        break;
    case kClass:
        result.value      = bits == 0 ? address : address + L" {" + DelphiClass(bits) + L"}";
        result.expandable = bits != 0;
        break;
    case kMethod:
    case kProcedure:
        result.value = bits == 0 ? address : SymbolName(bits);
        break;
    case kDynamicArray:
        result.value = std::format(L"{{size={}}}", bits == 0 ? 0 : At<long long>(bits - 8).value_or(0));
        break;
    case kSet: {
        const ULONG64 pointer = At<ULONG64>(data + 1).value_or(0);
        const ULONG64 element = pointer < 0x10000 ? 0 : At<ULONG64>(pointer).value_or(0);
        const int least       = element == 0 ? 0 : At<int>(DelphiTypeData(element) + 1).value_or(0);
        std::vector<BYTE> bytes(size);
        if (!Read(object, 0, bytes.data(), size)) {
            break;
        }
        for (size_t i = 0; i < 8 * size; ++i) {
            if (bytes[i / 8] >> (i % 8) & 1) {
                const long long value   = static_cast<long long>(i) + least / 8 * 8;
                const std::wstring name = element != 0 && At<BYTE>(element) == kEnumeration ? DelphiEnumerator(element, value) : L"";
                result.value += (result.value.empty() ? L"" : L", ") + (name.empty() ? std::to_wstring(value) : name);
            }
        }
        result.value = L"{" + result.value + L"}";
        break;
    }
    default:
        result.value = size == 8 ? address : L"{...}";
        break;
    }
    return result;
}

/// The object whose properties are in this one; 0 if there is none.
ULONG64 Values::DelphiTarget(const Object& object) const
{
    if (object.kind == Object::Kind::Properties) {
        return object.address;
    }
    if (object.kind == Object::Kind::Delphi && At<BYTE>(object.info) == kClass) {
        return Get<ULONG64>(object).value_or(0);
    }
    return 0;
}

std::optional<long long> Values::DelphiInteger(const Object& object) const
{
    const BYTE kind = At<BYTE>(object.info).value_or(0);
    const std::optional<size_t> size = DelphiSize(object.info);
    unsigned long long bits = 0;
    if (object.kind != Object::Kind::Delphi || !size || *size > 8 || kind == kFloat || !Read(object, 0, &bits, *size)) {
        return std::nullopt;
    }
    const BYTE order   = At<BYTE>(DelphiTypeData(object.info)).value_or(0);
    const bool hasSign = kind == kInteger && (order == 0 || order == 2 || order == 4);
    return hasSign ? Extended(bits, *size) : static_cast<long long>(bits);
}

} // namespace debug
