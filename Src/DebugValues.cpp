#include "DebugValues.h"

#include <dbghelp.h>
#include <oleauto.h>

#include <algorithm>
#include <cwctype>
#include <format>
#include <string_view>
#include <type_traits>
#include <utility>

#pragma comment(lib, "oleaut32.lib")

namespace {

// SymTagEnum and BasicType of cvconst.h, which is only in the DIA SDK
constexpr ULONG kTagData         = 7;
constexpr ULONG kTagUdt          = 11;
constexpr ULONG kTagEnum         = 12;
constexpr ULONG kTagFunctionType = 13;
constexpr ULONG kTagPointer      = 14;
constexpr ULONG kTagArray        = 15;
constexpr ULONG kTagBasic        = 16;
constexpr ULONG kTagTypedef      = 17;
constexpr ULONG kTagBaseClass    = 18;

enum BasicType : ULONG {
    kVoid = 1, kChar = 2, kWChar = 3, kInt = 6, kUInt = 7, kFloat = 8, kBool = 10, kLong = 13, kULong = 14,
    kChar16 = 32, kChar32 = 33, kChar8 = 34,
};

constexpr DWORD kDataIsStatic   = 8; // DataKind; 7 is an ordinary member
constexpr DWORD kDataIsConstant = 9;

constexpr size_t kMaxText     = 512; // characters
constexpr size_t kMaxElements = 200;
constexpr int kMaxDepth       = 8;   // of types in each other

// These functions belong to the dbghelp.dll that the debug engine has loaded.
template <typename F>
F Function(const char* name)
{
    const HMODULE module = GetModuleHandleW(L"dbghelp.dll");
    return module ? reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(module, name))) : nullptr;
}

BOOL TypeInfo(HANDLE process, ULONG64 module, ULONG type, int what, void* result)
{
    static const auto function = Function<decltype(&SymGetTypeInfo)>("SymGetTypeInfo");
    return function && function(process, module, type, static_cast<IMAGEHLP_SYMBOL_TYPE_INFO>(what), result);
}

bool IsText(ULONG basic, size_t size)
{
    return basic == kChar || basic == kWChar || basic == kChar16 || basic == kChar8 || (basic == kChar32 && size == 4);
}

std::wstring Quoted(const std::wstring& text, size_t unit)
{
    std::wstring result = unit == 1 ? L"\"" : L"L\"";
    for (const wchar_t c : text) {
        switch (c) {
        case L'\r': result += L"\\r"; break;
        case L'\n': result += L"\\n"; break;
        case L'\t': result += L"\\t"; break;
        case L'"': result += L"\\\""; break;
        case L'\0': result += L"\\0"; break;
        default: result += c < L' ' ? L'\xFFFD' : c; break;
        }
    }
    return result + L'"';
}

std::wstring Hex(ULONG64 address)
{
    return std::format(L"0x{:x}", address);
}

/// Without the inline namespaces of the standard library.
std::wstring Plain(std::wstring name)
{
    for (const std::wstring_view inner : {L"__1::", L"__cxx11::", L"__ndk1::"}) {
        for (size_t at = name.find(inner); at != name.npos; at = name.find(inner, at)) {
            name.erase(at, inner.size());
        }
    }
    return name;
}

/// The strings of the standard library by their usual names.
std::wstring Short(std::wstring name)
{
    constexpr std::pair<std::wstring_view, std::wstring_view> kNames[]{
        {L"std::basic_string<char, std::char_traits<char>, std::allocator<char>>", L"std::string"},
        {L"std::basic_string<char,std::char_traits<char>,std::allocator<char> >", L"std::string"},
        {L"std::basic_string<wchar_t, std::char_traits<wchar_t>, std::allocator<wchar_t>>", L"std::wstring"},
        {L"std::basic_string<wchar_t,std::char_traits<wchar_t>,std::allocator<wchar_t> >", L"std::wstring"},
    };
    for (const auto& [whole, usual] : kNames) {
        for (size_t at = name.find(whole); at != name.npos; at = name.find(whole, at)) {
            name.replace(at, whole.size(), usual);
        }
    }
    return name;
}

long long Extended(unsigned long long value, ULONG bits)
{
    const unsigned long long sign = 1ull << (bits - 1);
    return bits >= 64 ? static_cast<long long>(value) : static_cast<long long>((value ^ sign) - sign);
}

} // namespace

namespace debug {

void Values::Attach(HANDLE process, ReadMemory read)
{
    process_ = process;
    read_    = std::move(read);
}

// --- Types ---

template <typename T>
std::optional<T> Values::Info(ULONG64 module, ULONG type, int what) const
{
    T value{};
    return TypeInfo(process_, module, type, what, &value) ? std::optional(value) : std::nullopt;
}

std::wstring Values::Name(ULONG64 module, ULONG type) const
{
    wchar_t* name = nullptr;
    if (!TypeInfo(process_, module, type, TI_GET_SYMNAME, &name) || !name) {
        return {};
    }
    std::wstring result(name);
    LocalFree(name);
    return result;
}

std::vector<ULONG> Values::ChildIds(ULONG64 module, ULONG type) const
{
    const DWORD count = Info<DWORD>(module, type, TI_GET_CHILDRENCOUNT).value_or(0);
    if (count == 0 || count > 100000) {
        return {};
    }
    std::vector<ULONG> buffer(2 + count); // TI_FINDCHILDREN_PARAMS
    auto* params  = reinterpret_cast<TI_FINDCHILDREN_PARAMS*>(buffer.data());
    params->Count = count;
    params->Start = 0;
    // It fails if it does not know one of the children, as in the classes of the VCL, but has filled in the others.
    TypeInfo(process_, module, type, TI_FINDCHILDREN, params);
    std::vector<ULONG> children(buffer.begin() + 2, buffer.end());
    std::erase(children, 0u);
    return children;
}

ULONG Values::Tag(const Object& object) const
{
    return Info<DWORD>(object.module, object.type, TI_GET_SYMTAG).value_or(0);
}

Object Values::Resolved(Object object) const
{
    for (int i = 0; i < 2 * kMaxDepth; ++i) {
        const ULONG tag = Tag(object);
        const std::optional<DWORD> below = Info<DWORD>(object.module, object.type, TI_GET_TYPEID);
        if (tag == kTagTypedef && below) {
            object.type = *below;
        } else if (tag == kTagPointer && below && Info<BOOL>(object.module, object.type, TI_GET_IS_REFERENCE).value_or(FALSE)) {
            const std::optional<ULONG64> address = Get<ULONG64>(object);
            if (!address || *address == 0) {
                break;
            }
            object = Object{.module = object.module, .type = *below, .address = *address};
        } else {
            break;
        }
    }
    return object;
}

std::wstring Values::TypeName(ULONG64 module, ULONG type, int depth) const
{
    if (depth > kMaxDepth) {
        return L"...";
    }
    const DWORD below = Info<DWORD>(module, type, TI_GET_TYPEID).value_or(0);
    const auto size   = Info<ULONG64>(module, type, TI_GET_LENGTH).value_or(0);
    switch (Info<DWORD>(module, type, TI_GET_SYMTAG).value_or(0)) {
    case kTagPointer:
        if (Info<DWORD>(module, below, TI_GET_SYMTAG) == kTagFunctionType) {
            return TypeName(module, below, depth + 1) + L" (*)()";
        }
        return TypeName(module, below, depth + 1) + (Info<BOOL>(module, type, TI_GET_IS_REFERENCE).value_or(FALSE) ? L"&" : L"*");
    case kTagFunctionType:
        return TypeName(module, below, depth + 1);
    case kTagArray: { // the outer dimension comes first
        std::wstring dimensions = std::format(L"[{}]", Info<DWORD>(module, type, TI_GET_COUNT).value_or(0));
        DWORD element = below;
        for (int i = 0; i < kMaxDepth && Info<DWORD>(module, element, TI_GET_SYMTAG) == kTagArray; ++i) {
            dimensions += std::format(L"[{}]", Info<DWORD>(module, element, TI_GET_COUNT).value_or(0));
            element = Info<DWORD>(module, element, TI_GET_TYPEID).value_or(0);
        }
        return TypeName(module, element, depth + 1) + dimensions;
    }
    case kTagBasic:
        switch (Info<DWORD>(module, type, TI_GET_BASETYPE).value_or(0)) {
        case kVoid: return L"void";
        case kChar: return L"char";
        case kWChar: return L"wchar_t";
        case kChar8: return L"char8_t";
        case kChar16: return L"char16_t";
        case kChar32: return L"char32_t";
        case kBool: return L"bool";
        case kFloat: return size == 4 ? L"float" : size == 8 ? L"double" : L"long double";
        case kInt: return size == 1 ? L"signed char" : size == 2 ? L"short" : size == 8 ? L"long long" : L"int";
        case kUInt:
            return size == 1   ? L"unsigned char"
                   : size == 2 ? L"unsigned short"
                   : size == 8 ? L"unsigned long long"
                               : L"unsigned int";
        case kLong: return L"long";
        case kULong: return L"unsigned long";
        default: return L"?";
        }
    default:
        return Plain(Name(module, type));
    }
}

size_t Values::Size(const Object& object) const
{
    return static_cast<size_t>(Info<ULONG64>(object.module, object.type, TI_GET_LENGTH).value_or(0));
}

// --- Memory ---

bool Values::Read(const Object& object, size_t offset, void* buffer, size_t size) const
{
    if (!object.bytes.empty()) {
        if (offset + size > object.bytes.size()) {
            return false;
        }
        std::copy_n(object.bytes.data() + offset, size, static_cast<std::byte*>(buffer));
        return true;
    }
    return object.address != 0 && read_ && read_(object.address + offset, buffer, size) == size;
}

template <typename T>
std::optional<T> Values::Get(const Object& object, size_t offset) const
{
    T value{};
    return Read(object, offset, &value, sizeof(value)) ? std::optional(value) : std::nullopt;
}

template <typename T>
std::optional<T> Values::At(ULONG64 address) const
{
    return Get<T>(Object{.address = address});
}

/// Without a length up to the terminator. In quotation marks; empty if it cannot be read.
std::wstring Values::Text(ULONG64 address, size_t unit, std::optional<size_t> length, UINT codePage) const
{
    const size_t wanted = std::min(length.value_or(kMaxText), kMaxText);
    std::string bytes(wanted * unit, '\0');
    // The text may end shortly before memory that is not there.
    size_t read = 0;
    while (read < bytes.size()) {
        constexpr size_t kPage = 0x1000;
        const size_t part = std::min(bytes.size() - read, kPage - static_cast<size_t>((address + read) % kPage));
        const size_t done = read_ ? read_(address + read, bytes.data() + read, part) : 0;
        read += done;
        if (done < part) {
            break;
        }
    }
    if (read < unit && wanted > 0) {
        return {};
    }
    bytes.resize(read / unit * unit);
    bool ended = length && *length <= kMaxText;
    if (!length) {
        for (size_t i = 0; i < bytes.size(); i += unit) {
            if (std::all_of(bytes.begin() + static_cast<ptrdiff_t>(i), bytes.begin() + static_cast<ptrdiff_t>(i + unit),
                            [](char c) { return c == 0; })) {
                bytes.resize(i);
                ended = true;
                break;
            }
        }
    }
    std::wstring text;
    if (unit == 2) {
        text.resize(bytes.size() / 2);
        std::copy_n(bytes.data(), bytes.size(), reinterpret_cast<char*>(text.data()));
    } else if (unit == 4) {
        for (size_t i = 0; i < bytes.size(); i += 4) {
            const auto c = *reinterpret_cast<const char32_t*>(bytes.data() + i);
            if (c >= 0x10000) {
                text += static_cast<wchar_t>(0xD800 + ((c - 0x10000) >> 10));
                text += static_cast<wchar_t>(0xDC00 + ((c - 0x10000) & 0x3FF));
            } else {
                text += static_cast<wchar_t>(c);
            }
        }
    } else if (!bytes.empty()) {
        const auto count = static_cast<int>(bytes.size());
        text.resize(bytes.size());
        int converted = MultiByteToWideChar(codePage, codePage == CP_UTF8 && ended ? MB_ERR_INVALID_CHARS : 0, bytes.data(), count,
                                            text.data(), count);
        if (converted == 0) {
            converted = MultiByteToWideChar(CP_ACP, 0, bytes.data(), count, text.data(), count);
        }
        text.resize(static_cast<size_t>(converted));
    }
    return Quoted(text, unit) + (ended ? L"" : L"...");
}

// --- Values ---

std::optional<long long> Values::Integer(const Object& original) const
{
    if (original.kind != Object::Kind::Typed) {
        return DelphiInteger(original);
    }
    const Object object = Resolved(original);
    const ULONG tag = Tag(object);
    const size_t size = Size(object);
    if ((tag != kTagBasic && tag != kTagEnum && tag != kTagPointer) || size == 0 || size > 8) {
        return std::nullopt;
    }
    const DWORD basic = Info<DWORD>(object.module, object.type, TI_GET_BASETYPE).value_or(kUInt);
    if (basic == kFloat || basic == kVoid) {
        return std::nullopt;
    }
    unsigned long long value = 0;
    if (!Read(object, 0, &value, size)) {
        return std::nullopt;
    }
    ULONG bits = static_cast<ULONG>(size * 8);
    if (object.bitPosition >= 0 && object.bits > 0 && object.bits < 64) {
        value = value >> object.bitPosition & ((1ull << object.bits) - 1);
        bits  = object.bits;
    }
    const bool hasSign = basic == kInt || basic == kLong || (basic == kChar && size == 1);
    return hasSign ? Extended(value, bits) : static_cast<long long>(value);
}

std::wstring Values::Basic(const Object& object) const
{
    const DWORD basic = Info<DWORD>(object.module, object.type, TI_GET_BASETYPE).value_or(0);
    const size_t size = Size(object);
    if (basic == kFloat) {
        if (const auto value = size == 4 ? Get<float>(object) : std::nullopt) {
            return std::format(L"{}", *value);
        }
        if (const auto value = size == 8 ? Get<double>(object) : std::nullopt) {
            return std::format(L"{}", *value);
        }
        return L"?";
    }
    const std::optional<long long> value = Integer(object);
    if (!value) {
        return basic == kVoid ? L"" : L"<cannot be read>";
    }
    if (basic == kBool) {
        return *value == 0 ? L"false" : L"true";
    }
    if (IsText(basic, size) || (basic == kInt && size == 1)) {
        const auto code = static_cast<unsigned long long>(*value) & (size == 1 ? 0xFFull : 0xFFFFull);
        const bool visible = code >= 0x20 && code != 0x7F && (size > 1 || code < 0x7F);
        return visible ? std::format(L"{} '{}'", *value, static_cast<wchar_t>(code)) : std::to_wstring(*value);
    }
    const bool hasSign = basic == kInt || basic == kLong;
    return hasSign ? std::to_wstring(*value) : std::to_wstring(static_cast<unsigned long long>(*value));
}

std::wstring Values::Enumerator(const Object& object) const
{
    Object number = object;
    const std::optional<long long> value = Integer(number);
    if (!value) {
        return L"<cannot be read>";
    }
    const size_t size = std::min<size_t>(std::max<size_t>(Size(object), 1), 8);
    const auto same = [size](long long a, long long b) { // the sign may be another one
        const auto bits = static_cast<ULONG>(size * 8);
        return Extended(static_cast<unsigned long long>(a), bits) == Extended(static_cast<unsigned long long>(b), bits);
    };
    for (const ULONG child : ChildIds(object.module, object.type)) {
        VARIANT variant{};
        VARIANT wide{};
        if (TypeInfo(process_, object.module, child, TI_GET_VALUE, &variant) &&
            SUCCEEDED(VariantChangeType(&wide, &variant, 0, VT_I8)) && same(wide.llVal, *value)) {
            return std::format(L"{} ({})", Name(object.module, child), *value);
        }
    }
    return std::to_wstring(*value);
}

std::wstring Values::Pointer(const Object& object, bool& expandable) const
{
    const std::optional<ULONG64> address = Get<ULONG64>(object);
    if (!address) {
        return L"<cannot be read>";
    }
    if (*address == 0) {
        return L"nullptr";
    }
    const std::wstring number = Hex(*address);
    const DWORD below = Info<DWORD>(object.module, object.type, TI_GET_TYPEID).value_or(0);
    // Not Resolved() with the address of the pointer: a pointer to a reference does not exist.
    const Object target = Resolved(Object{.module = object.module, .type = below, .address = *address});
    const ULONG tag   = Tag(target);
    const DWORD basic = Info<DWORD>(target.module, target.type, TI_GET_BASETYPE).value_or(0);
    const size_t size = Size(target);
    if (tag == kTagFunctionType || tag == 0 || (tag == kTagBasic && basic == kVoid)) {
        return number;
    }
    if (!At<std::byte>(*address)) {
        return number + L" <cannot be read>";
    }
    expandable = true;
    if (tag == kTagBasic && IsText(basic, size)) {
        const std::wstring text = Text(*address, size, std::nullopt, CP_UTF8);
        return text.empty() ? number : number + L" " + text;
    }
    if (tag == kTagUdt) {
        if (const std::wstring name = DelphiClass(*address); !name.empty()) {
            return number + L" {" + name + L"}";
        }
        if (const std::optional<std::wstring> text = StringClass(target, TypeName(target.module, target.type))) {
            return number + L" " + *text;
        }
        return number;
    }
    if (tag == kTagBasic || tag == kTagEnum) {
        return number + L" {" + Describe(target).value + L"}";
    }
    return number;
}

std::optional<std::wstring> Values::StringClass(const Object& object, const std::wstring& name) const
{
    const auto pointer = [&]() { return Get<ULONG64>(object).value_or(0); };
    const auto plain   = [&name](std::wstring_view wanted) { return name == wanted || name == L"System::" + std::wstring(wanted); };
    // Both have the code page at -12 and the length in characters at -4.
    const bool ansi = name.starts_with(L"System::AnsiStringT<") || name.starts_with(L"AnsiStringT<") ||
                      plain(L"AnsiStringBase") || plain(L"AnsiString") || plain(L"UTF8String") || plain(L"RawByteString");
    if (plain(L"UnicodeString") || ansi) {
        const ULONG64 data = pointer();
        if (data == 0) {
            return ansi ? L"\"\"" : L"L\"\"";
        }
        const std::optional<int> length = At<int>(data - 4);
        if (!length || *length < 0) {
            return L"<not initialized>";
        }
        const UINT codePage = ansi ? At<WORD>(data - 12).value_or(CP_ACP) : 0;
        return Text(data, ansi ? 1 : 2, static_cast<size_t>(*length), codePage == 0xFFFF ? CP_ACP : codePage);
    }
    if (plain(L"WideString")) { // a BSTR, with the length in bytes
        const ULONG64 data = pointer();
        return data == 0 ? L"L\"\"" : Text(data, 2, static_cast<size_t>(At<DWORD>(data - 4).value_or(0) / 2), 0);
    }
    if (name.starts_with(L"std::basic_string<") || name == L"std::string" || name == L"std::wstring") {
        // Of libc++: the lowest bit of the first byte tells whether the text is elsewhere.
        const bool wide = name.starts_with(L"std::basic_string<wchar_t") || name.starts_with(L"std::basic_string<char16_t") ||
                          name == L"std::wstring";
        if (Size(object) != 24 || name.starts_with(L"std::basic_string<char32_t")) {
            return std::nullopt;
        }
        const size_t unit = wide ? 2 : 1;
        const std::optional<unsigned char> first = Get<unsigned char>(object);
        if (!first) {
            return L"<cannot be read>";
        }
        if (*first & 1) {
            const std::optional<ULONG64> data = Get<ULONG64>(object, 16);
            const std::optional<ULONG64> size = Get<ULONG64>(object, 8);
            return data && size ? Text(*data, unit, static_cast<size_t>(*size), CP_UTF8) : L"<cannot be read>";
        }
        return object.address != 0 ? std::optional(Text(object.address + unit, unit, *first >> 1, CP_UTF8)) : std::nullopt;
    }
    return std::nullopt;
}

std::optional<Values::Range> Values::Elements(const Object& object, const std::wstring& name) const
{
    const bool vector = name.starts_with(L"std::vector<") && !name.starts_with(L"std::vector<bool");
    const bool array  = name.starts_with(L"System::DynamicArray<") || name.starts_with(L"DynamicArray<");
    if (!vector && !array) {
        return std::nullopt;
    }
    std::vector<Member> members;
    AddMembers(object, members);
    const auto find = [&members](std::initializer_list<const wchar_t*> names) -> const Object* {
        for (const wchar_t* wanted : names) {
            if (const auto found = std::ranges::find(members, wanted, &Member::name); found != members.end()) {
                return &found->object;
            }
        }
        return nullptr;
    };
    const Object* begin = vector ? find({L"__begin_"}) : find({L"FData", L"Data"});
    if (!begin) {
        return std::nullopt;
    }
    Range range;
    const Object pointer = Resolved(*begin);
    range.begin  = Get<ULONG64>(pointer).value_or(0);
    range.module = pointer.module;
    range.type   = Info<DWORD>(pointer.module, pointer.type, TI_GET_TYPEID).value_or(0);
    range.size   = Info<ULONG64>(range.module, range.type, TI_GET_LENGTH).value_or(0);
    if (range.size == 0) {
        return std::nullopt;
    }
    if (vector) {
        const Object* end = find({L"__end_"});
        const ULONG64 last = end ? Get<ULONG64>(Resolved(*end)).value_or(0) : 0;
        if (last < range.begin || (last - range.begin) % range.size != 0) { // not constructed yet
            return std::nullopt;
        }
        range.count = (last - range.begin) / range.size;
    } else {
        const long long length = range.begin == 0 ? 0 : At<long long>(range.begin - 8).value_or(0);
        range.count = length < 0 ? 0 : static_cast<ULONG64>(length);
    }
    return range;
}

/// Of a System::Set, by their names. Nothing for other classes.
std::optional<std::wstring> Values::SetElements(const Object& object, const std::wstring& name) const
{
    constexpr std::wstring_view kSet = L"System::Set<";
    const size_t size  = Size(object);
    const size_t comma = name.find(L',');
    if (!name.starts_with(kSet) || comma == name.npos || size == 0 || size > 32) {
        return std::nullopt;
    }
    std::wstring element = name.substr(kSet.size(), comma - kSet.size());
    if (element.starts_with(L"enum ")) {
        element.erase(0, 5);
    }
    // The least element is the next parameter, such as "(System::Classes::TComponentStateItem)0".
    const size_t digits = name.find_first_of(L"0123456789", name.find(L')', comma) == name.npos ? comma : name.find(L')', comma));
    const long long least = digits == name.npos ? 0 : std::wcstoll(name.c_str() + digits, nullptr, 10) / 8 * 8;
    std::vector<BYTE> bytes(size);
    if (!Read(object, 0, bytes.data(), size)) {
        return std::nullopt;
    }
    const HMODULE library = GetModuleHandleW(L"dbghelp.dll");
    static const auto find = library ? reinterpret_cast<decltype(&SymGetTypeFromNameW)>(
                                           reinterpret_cast<void*>(GetProcAddress(library, "SymGetTypeFromNameW")))
                                     : nullptr;
    alignas(SYMBOL_INFOW) BYTE buffer[sizeof(SYMBOL_INFOW) + 2 * MAX_SYM_NAME]{};
    auto* symbol         = reinterpret_cast<SYMBOL_INFOW*>(buffer);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFOW);
    symbol->MaxNameLen   = MAX_SYM_NAME;
    std::vector<std::pair<long long, std::wstring>> names;
    if (find && find(process_, object.module, element.c_str(), symbol)) {
        for (const ULONG child : ChildIds(object.module, symbol->TypeIndex)) {
            VARIANT variant{};
            VARIANT wide{};
            if (TypeInfo(process_, object.module, child, TI_GET_VALUE, &variant) &&
                SUCCEEDED(VariantChangeType(&wide, &variant, 0, VT_I8))) {
                names.emplace_back(wide.llVal, Name(object.module, child));
            }
        }
    }
    std::wstring text;
    for (size_t i = 0; i < 8 * size; ++i) {
        if (bytes[i / 8] >> (i % 8) & 1) {
            const long long value = static_cast<long long>(i) + least;
            const auto found = std::ranges::find(names, value, &std::pair<long long, std::wstring>::first);
            text += (text.empty() ? L"" : L", ") + (found == names.end() ? std::to_wstring(value) : found->second);
        }
    }
    return L"{" + text + L"}";
}

/// The first members that have no others inside.
std::wstring Values::Summary(const Object& object) const
{
    constexpr size_t kMost = 3;
    std::vector<Member> members;
    AddMembers(object, members);
    std::wstring text;
    size_t shown = 0;
    for (const Member& member : members) {
        const Object inner = Resolved(member.object);
        const ULONG tag = Tag(inner);
        std::wstring value;
        if (tag == kTagBasic) {
            value = Basic(inner);
        } else if (tag == kTagEnum) {
            value = Enumerator(inner);
        } else if (tag == kTagUdt) {
            value = StringClass(inner, TypeName(inner.module, inner.type)).value_or(L"");
        }
        if (value.empty()) {
            continue;
        }
        if (shown == kMost) {
            return L"{" + text + L" ...}";
        }
        text += (shown++ > 0 ? L", " : L"") + member.name + L"=" + value;
    }
    return shown == 0 ? L"{...}" : L"{" + text + (shown < members.size() ? L" ...}" : L"}");
}

Description Values::Describe(const Object& original) const
{
    if (original.kind != Object::Kind::Typed) {
        return DescribeDelphi(original);
    }
    Description result;
    result.type = Short(TypeName(original.module, original.type));
    const Object object = Resolved(original);
    switch (Tag(object)) {
    case kTagBasic:
        result.value = Basic(object);
        break;
    case kTagEnum:
        result.value = Enumerator(object);
        break;
    case kTagPointer:
        result.value = Pointer(object, result.expandable);
        break;
    case kTagArray: {
        const Object element = Resolved({.module = object.module,
                                         .type = Info<DWORD>(object.module, object.type, TI_GET_TYPEID).value_or(0),
                                         .address = object.address});
        const DWORD basic = Info<DWORD>(element.module, element.type, TI_GET_BASETYPE).value_or(0);
        const size_t size = Size(element);
        result.expandable = true;
        if (Tag(element) == kTagBasic && IsText(basic, size) && object.address != 0 && size > 0) {
            const size_t count = Size(object) / size;
            // Up to the terminator, but not beyond the array.
            result.value = Text(object.address, size, std::nullopt, CP_UTF8);
            if (result.value.ends_with(L"...") && count < kMaxText) {
                result.value = Text(object.address, size, count, CP_UTF8);
            }
        } else {
            result.value = L"{...}";
        }
        break;
    }
    case kTagUdt: {
        const std::wstring name = TypeName(object.module, object.type);
        std::byte first{};
        if (!Read(object, 0, &first, 1)) {
            result.value = L"<cannot be read>";
        } else if (const std::optional<std::wstring> text = StringClass(object, name)) {
            result.value = *text;
        } else if (const std::optional<std::wstring> elements = SetElements(object, name)) {
            result.value = *elements;
        } else if (const std::optional<Range> range = Elements(object, name)) {
            result.value      = std::format(L"{{size={}}}", range->count);
            result.expandable = range->count > 0;
        } else {
            result.value      = Summary(object);
            result.expandable = true;
        }
        break;
    }
    default:
        result.value = L"?";
        break;
    }
    return result;
}

// --- What is inside ---

/// Those of the base classes come first, without a level of their own.
void Values::AddMembers(const Object& object, std::vector<Member>& members) const
{
    for (const ULONG child : ChildIds(object.module, object.type)) {
        const DWORD tag  = Info<DWORD>(object.module, child, TI_GET_SYMTAG).value_or(0);
        const DWORD type = Info<DWORD>(object.module, child, TI_GET_TYPEID).value_or(0);
        if ((tag != kTagData && tag != kTagBaseClass) || type == 0) {
            continue;
        }
        const DWORD kind = Info<DWORD>(object.module, child, TI_GET_DATAKIND).value_or(0);
        if (tag == kTagData && (kind == kDataIsStatic || kind == kDataIsConstant)) {
            continue;
        }
        const std::optional<DWORD> offset = Info<DWORD>(object.module, child, TI_GET_OFFSET);
        if (!offset) { // such as a virtual base class
            continue;
        }
        Object inner{.module = object.module, .type = type};
        if (object.bytes.empty()) {
            inner.address = object.address + *offset;
        } else if (*offset < object.bytes.size()) {
            inner.bytes.assign(object.bytes.begin() + static_cast<ptrdiff_t>(*offset), object.bytes.end());
        }
        if (tag == kTagBaseClass) {
            if (members.size() < 5000) {
                AddMembers(inner, members);
            }
            continue;
        }
        if (const std::optional<DWORD> position = Info<DWORD>(object.module, child, TI_GET_BITPOSITION)) {
            const auto bits = Info<ULONG64>(object.module, child, TI_GET_LENGTH).value_or(0);
            if (bits > 0) {
                inner.bitPosition = static_cast<int>(*position);
                inner.bits        = static_cast<ULONG>(bits);
            }
        }
        std::wstring name = Name(object.module, child);
        if (name.empty()) { // an anonymous struct or union
            AddMembers(Resolved(inner), members);
        } else if (!name.starts_with(L"_vptr") && !name.starts_with(L"__vfptr")) {
            members.push_back({std::move(name), std::move(inner)});
        }
    }
}

std::optional<Object> Values::Dereference(const Object& original) const
{
    if (original.kind != Object::Kind::Typed) {
        return std::nullopt;
    }
    const Object object = Resolved(original);
    const ULONG tag = Tag(object);
    const std::optional<DWORD> below = Info<DWORD>(object.module, object.type, TI_GET_TYPEID);
    if ((tag != kTagPointer && tag != kTagArray) || !below) {
        return std::nullopt;
    }
    const std::optional<ULONG64> address = tag == kTagArray ? std::optional(object.address) : Get<ULONG64>(object);
    return address && *address != 0 ? std::optional(Object{.module = object.module, .type = *below, .address = *address})
                                    : std::nullopt;
}

std::optional<Object> Values::Element(const Object& original, long long index) const
{
    if (original.kind != Object::Kind::Typed) {
        return std::nullopt;
    }
    const Object object = Resolved(original);
    if (Tag(object) == kTagUdt) {
        const std::optional<Range> range = Elements(object, TypeName(object.module, object.type));
        if (!range || index < 0 || static_cast<ULONG64>(index) >= range->count) {
            return std::nullopt;
        }
        return Object{.module = range->module, .type = range->type, .address = range->begin + static_cast<ULONG64>(index) * range->size};
    }
    std::optional<Object> element = Dereference(object);
    if (!element) {
        return std::nullopt;
    }
    const size_t size = Size(*element);
    if (size == 0 || (Tag(object) == kTagArray && (index < 0 || static_cast<size_t>(index) >= Size(object) / size))) {
        return std::nullopt;
    }
    element->address += static_cast<ULONG64>(index * static_cast<long long>(size));
    return element;
}

std::optional<Object> Values::Find(const Object& original, const std::wstring& name) const
{
    const auto property = [this, &name](ULONG64 address) -> std::optional<Object> {
        const std::vector<Member> properties = DelphiProperties(address);
        const auto found = std::ranges::find(properties, name, &Member::name);
        return found == properties.end() ? std::nullopt : std::optional(found->object);
    };
    if (original.kind != Object::Kind::Typed) {
        return property(DelphiTarget(original));
    }
    Object object = Resolved(original);
    if (Tag(object) == kTagPointer) {
        const std::optional<Object> target = Dereference(object);
        if (!target) {
            return std::nullopt;
        }
        object = Resolved(*target);
    }
    if (Tag(object) != kTagUdt) {
        return std::nullopt;
    }
    std::vector<Member> members;
    AddMembers(object, members);
    // That of the class itself hides the one of a base class.
    const auto found = std::find_if(members.rbegin(), members.rend(), [&name](const Member& member) { return member.name == name; });
    return found != members.rend() ? std::optional(found->object) : property(object.address);
}

std::optional<Object> Values::Instance(const Object& original) const
{
    if (original.kind != Object::Kind::Typed) {
        return std::nullopt;
    }
    Object object = Resolved(original);
    if (Tag(object) == kTagPointer) {
        const std::optional<Object> target = Dereference(object);
        if (!target) {
            return std::nullopt;
        }
        object = Resolved(*target);
    }
    return Tag(object) == kTagUdt ? std::optional(std::move(object)) : std::nullopt;
}

std::vector<Member> Values::Classes(const Object& instance) const
{
    std::vector<Member> classes{{TypeName(instance.module, instance.type), instance}};
    for (size_t i = 0; i < classes.size() && classes.size() < 100; ++i) {
        const Object object = classes[i].object;
        for (const ULONG child : ChildIds(object.module, object.type)) {
            const DWORD type   = Info<DWORD>(object.module, child, TI_GET_TYPEID).value_or(0);
            const auto offset = Info<DWORD>(object.module, child, TI_GET_OFFSET);
            if (Info<DWORD>(object.module, child, TI_GET_SYMTAG) != kTagBaseClass || type == 0 || !offset || object.address == 0) {
                continue;
            }
            classes.push_back({TypeName(object.module, type),
                               Object{.module = object.module, .type = type, .address = object.address + *offset}});
        }
    }
    return classes;
}

std::vector<Member> Values::Children(const Object& original) const
{
    if (original.kind != Object::Kind::Typed) {
        return DelphiProperties(DelphiTarget(original));
    }
    Object object = Resolved(original);
    std::vector<Member> children;
    if (Tag(object) == kTagPointer) {
        const std::optional<Object> target = Dereference(object);
        if (!target) {
            return {};
        }
        const Object inner = Resolved(*target);
        if (Tag(inner) != kTagUdt || StringClass(inner, TypeName(inner.module, inner.type))) {
            return {{L"*", *target}};
        }
        object = inner;
    }
    const ULONG tag = Tag(object);
    std::optional<ULONG64> count;
    if (tag == kTagArray) {
        const Object element{.module = object.module, .type = Info<DWORD>(object.module, object.type, TI_GET_TYPEID).value_or(0)};
        const size_t size = Size(element);
        count = size > 0 ? Size(object) / size : 0;
    } else if (tag == kTagUdt) {
        if (const std::optional<Range> range = Elements(object, TypeName(object.module, object.type))) {
            count = range->count;
        }
    }
    if (count) {
        for (ULONG64 i = 0; i < std::min<ULONG64>(*count, kMaxElements); ++i) {
            if (std::optional<Object> element = Element(object, static_cast<long long>(i))) {
                children.push_back({std::format(L"[{}]", i), std::move(*element)});
            }
        }
        return children;
    }
    if (tag == kTagUdt) {
        if (DelphiClassInfo(object.address) >= 0x10000) {
            children.push_back({L"Properties", Object{.address = object.address, .kind = Object::Kind::Properties}});
        }
        AddMembers(object, children);
    }
    return children;
}

// --- Exceptions ---

/// An object of Delphi begins with the address of its class, which has a pointer to itself at a negative offset. The name is
/// eight pointers after that. The offset depends on the version, so it is looked for.
ULONG64 Values::DelphiClassInfo(ULONG64 object) const
{
    const ULONG64 self = DelphiSelf(object);
    return self == 0 ? 0 : At<ULONG64>(self + 32).value_or(0);
}

std::wstring Values::DelphiClass(ULONG64 object) const
{
    const ULONG64 self = DelphiSelf(object);
    return self == 0 ? std::wstring() : DelphiName(At<ULONG64>(self + 64).value_or(0));
}

/// Where the class has the pointer to itself; 0 if the object is none of Delphi.
ULONG64 Values::DelphiSelf(ULONG64 object) const
{
    const ULONG64 type = object == 0 ? 0 : At<ULONG64>(object).value_or(0);
    for (const ULONG64 offset : {176u, 200u, 184u, 192u, 208u}) {
        if (type >= 0x10000 && At<ULONG64>(type - offset) == type) {
            return type - offset;
        }
    }
    return 0;
}

/// The message is the first field.
std::wstring Values::DelphiMessage(ULONG64 exception) const
{
    const std::wstring name = DelphiClass(exception);
    const ULONG64 data = name.empty() ? 0 : At<ULONG64>(exception + 8).value_or(0);
    const int length   = data == 0 ? 0 : At<int>(data - 4).value_or(0);
    return length > 0 ? Text(data, 2, static_cast<size_t>(length), 0).substr(1) : std::wstring();
}

std::wstring Values::CppException(ULONG64 header) const
{
    // The header for the unwinder is at the end of __cxa_exception, whose size depends on the version. In it is the
    // std::type_info, which has the name of the type after its virtual table.
    for (ULONG64 offset = 8; offset <= 160; offset += 8) {
        const ULONG64 info = At<ULONG64>(header - offset).value_or(0);
        const ULONG64 name = info < 0x10000 ? 0 : At<ULONG64>(info + 8).value_or(0);
        if (name < 0x10000 || At<ULONG64>(info).value_or(0) < 0x10000) {
            continue;
        }
        std::string text(200, '\0');
        size_t length = 0;
        while (length < text.size() && read_(name + length, &text[length], 1) == 1 && text[length] > ' ' && text[length] < 0x7F) {
            ++length;
        }
        if (length == 0 || length == text.size() || text[length] != '\0') {
            continue;
        }
        text.resize(length);
        if (const char first = text.front(); !(first == 'N' || first == 'S' || first == 'P' || (first >= '0' && first <= '9') ||
                                                (length == 1 && first >= 'a' && first <= 'z'))) {
            continue;
        }
        static const auto undecorated = [](const std::string& mangled) { // the names of simple types and in namespaces
            if (mangled.size() == 1) {
                constexpr std::pair<char, const wchar_t*> kSimple[]{{'i', L"int"}, {'j', L"unsigned int"}, {'b', L"bool"},
                                                                    {'c', L"char"}, {'d', L"double"}, {'f', L"float"},
                                                                    {'l', L"long"}, {'x', L"long long"}};
                const auto found = std::ranges::find(kSimple, mangled[0], &std::pair<char, const wchar_t*>::first);
                return found == std::end(kSimple) ? std::wstring() : std::wstring(found->second);
            }
            std::wstring result;
            size_t at = mangled[0] == 'N' ? 1 : 0;
            if (mangled.compare(at, 2, "St") == 0) {
                result = L"std";
                at += 2;
            }
            while (at < mangled.size() && mangled[at] >= '0' && mangled[at] <= '9') {
                size_t size = 0;
                while (at < mangled.size() && mangled[at] >= '0' && mangled[at] <= '9') {
                    size = std::min<size_t>(size * 10 + static_cast<size_t>(mangled[at++] - '0'), mangled.size());
                }
                const std::string part = mangled.substr(at, size);
                at += part.size();
                result += (result.empty() ? L"" : L"::") + std::wstring(part.begin(), part.end());
            }
            return result;
        };
        size_t pointers = 0; // "PKc" is const char*
        std::string pointee = text;
        while (pointee.size() > 1 && (pointee.front() == 'P' || pointee.front() == 'K')) {
            pointers += pointee.front() == 'P' ? 1 : 0;
            pointee.erase(0, 1);
        }
        std::wstring result = undecorated(pointee);
        if (result.empty()) {
            result.assign(text.begin(), text.end());
        } else {
            result.append(pointers, L'*');
        }
        result = Plain(result);
        // These have a pointer to their text after the virtual table. The object follows the header, which has 64 bytes.
        for (const wchar_t* known : {L"runtime_error", L"logic_error", L"out_of_range", L"invalid_argument", L"length_error",
                                     L"domain_error", L"range_error", L"overflow_error", L"underflow_error", L"system_error"}) {
            if (result == L"std::" + std::wstring(known)) {
                if (const ULONG64 message = At<ULONG64>(header + 64 + 8).value_or(0); message != 0) {
                    result += L": " + Text(message, 1, std::nullopt, CP_UTF8);
                }
                break;
            }
        }
        return result;
    }
    return {};
}

} // namespace debug
