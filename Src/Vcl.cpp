#include "Vcl.h"

#include <algorithm>
#include <cwctype>
#include <deque>
#include <format>
#include <unordered_map>

#include "Project.h"
#include "TextFile.h"
#include "resource.h"

namespace vcl {
namespace {

std::wstring Lower(std::wstring_view text)
{
    std::wstring result(text);
    CharLowerBuffW(result.data(), static_cast<DWORD>(result.size()));
    return result;
}

struct Catalog {
    std::deque<Type> types; ///< Deques, as they are referred to.
    std::deque<Class> classes;
    std::unordered_map<std::wstring, Type*> typeOf; ///< By the names in lower case.
    std::unordered_map<std::wstring, Class*> classOf;

    Catalog();

    Type& TypeNamed(const std::wstring& name)
    {
        Type*& type = typeOf[Lower(name)];
        if (!type) {
            type = &types.emplace_back();
            type->name = name;
        }
        return *type;
    }
};

long long Number(const std::wstring& text)
{
    return std::wcstoll(text.c_str(), nullptr, 10);
}

std::string_view Resource()
{
    const HMODULE module = GetModuleHandleW(nullptr);
    const HRSRC place = FindResourceW(module, MAKEINTRESOURCEW(IDR_VCL_CATALOG), RT_RCDATA);
    const HGLOBAL data = place ? LoadResource(module, place) : nullptr;
    return data ? std::string_view(static_cast<const char*>(LockResource(data)), SizeofResource(module, place))
                : std::string_view();
}

Catalog::Catalog()
{
    const std::string_view text = Resource();
    Class* current = nullptr;
    std::vector<std::wstring> fields;
    std::vector<std::pair<std::wstring, std::wstring>> items;
    for (size_t begin = 0; begin < text.size();) {
        const size_t end = std::min(text.find('\n', begin), text.size());
        std::string_view line = text.substr(begin, end - begin);
        begin = end + 1;
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        const bool property = line.starts_with(' ');
        fields.clear();
        for (size_t at = property ? 1 : 0; at < line.size();) {
            const size_t stop = std::min(line.find(' ', at), line.size());
            fields.emplace_back(line.begin() + static_cast<ptrdiff_t>(at), line.begin() + static_cast<ptrdiff_t>(stop));
            at = stop + 1;
        }
        if (fields.size() < 2) {
            continue;
        }
        if (property) {
            if (!current || fields.size() < 3) {
                continue;
            }
            Property added;
            added.place = static_cast<int>(Number(fields[0]));
            added.name  = fields[1];
            added.type  = &TypeNamed(fields[2]);
            added.owner = current;
            if (fields.size() > 3) {
                added.readOnly = fields[3] == L"ro";
                if (!added.readOnly) {
                    added.standard = Number(fields[3]);
                }
            }
            auto at = std::ranges::lower_bound(current->properties, added.place, {}, &Property::place);
            if (at != current->properties.end() && at->place == added.place) {
                *at = std::move(added);
            } else {
                current->properties.insert(at, std::move(added));
            }
            continue;
        }
        const std::wstring& what = fields[0];
        if (what == L"class") {
            current = &classes.emplace_back();
            current->name = fields[1];
            classOf[Lower(fields[1])] = current;
            if (fields.size() > 2) {
                if (const auto base = classOf.find(Lower(fields[2])); base != classOf.end()) {
                    current->base       = base->second;
                    current->properties = base->second->properties;
                }
            }
            Type& type = TypeNamed(fields[1]);
            type.kind = Type::Kind::Class;
            type.type = current;
            continue;
        }
        if (what == L"items") {
            items.emplace_back(fields[1], fields.size() > 2 ? fields[2] : L"");
            continue;
        }
        Type& type = TypeNamed(fields[1]);
        if (what == L"enum") {
            type.kind    = Type::Kind::Enumeration;
            type.minimum = fields.size() > 2 ? Number(fields[2]) : 0;
            type.names.assign(fields.begin() + std::min<ptrdiff_t>(3, std::ssize(fields)), fields.end());
            type.maximum = type.minimum + std::ssize(type.names) - 1;
        } else if (what == L"set") {
            type.kind    = Type::Kind::Set;
            type.element = fields.size() > 2 ? &TypeNamed(fields[2]) : nullptr;
        } else if (what == L"int") {
            type.kind    = Type::Kind::Integer;
            type.minimum = fields.size() > 3 ? Number(fields[2]) : LLONG_MIN;
            type.maximum = fields.size() > 3 ? Number(fields[3]) : LLONG_MAX;
        } else if (what == L"event") {
            type.kind = Type::Kind::Event;
            type.names.assign(fields.begin() + 2, fields.end());
            if (!type.names.empty() && type.names.back().starts_with(L'=')) {
                type.result = type.names.back().substr(1);
                type.names.pop_back();
            }
        } else {
            type.kind = what == L"float"     ? Type::Kind::Float
                        : what == L"string"  ? Type::Kind::String
                        : what == L"char"    ? Type::Kind::Char
                        : what == L"variant" ? Type::Kind::Variant
                                             : Type::Kind::Other;
        }
    }
    for (const auto& [collection, item] : items) {
        const auto owner = classOf.find(Lower(collection));
        const auto type  = classOf.find(Lower(item));
        if (owner != classOf.end() && type != classOf.end()) {
            owner->second->item = type->second;
        }
    }
    for (Type& type : types) { // interfaces and classes that are not persistent have only a name
        if (type.kind == Type::Kind::Class && !type.type) {
            type.kind = Type::Kind::Other;
        }
    }
}

const Catalog& All()
{
    static const Catalog catalog;
    return catalog;
}

constexpr unsigned kSystem = 0xFF000000;

COLORREF ToColor(unsigned value)
{
    // The style services of the VCL have more flags in the highest byte; the rest is the color.
    return (value & kSystem) == kSystem ? GetSysColor(static_cast<int>(value & 0xFF)) : value & 0x00FFFFFF;
}

} // namespace

const Property* Class::Find(std::wstring_view property) const
{
    const auto it =
        std::ranges::find_if(properties, [property](const Property& p) { return EqualNoCase(p.name, property); });
    return it != properties.end() ? &*it : nullptr;
}

bool Class::Is(std::wstring_view ancestor) const
{
    for (const Class* type = this; type; type = type->base) {
        if (EqualNoCase(type->name, ancestor)) {
            return true;
        }
    }
    return false;
}

const Class* FindClass(std::wstring_view name)
{
    const auto it = All().classOf.find(Lower(name));
    return it != All().classOf.end() ? it->second : nullptr;
}

const Class* GuessClass(std::wstring_view name, bool control)
{
    const auto fits = [control](const Class* type) {
        return type && type->Is(L"TComponent") && type->Is(L"TControl") == control && !type->Is(L"TCustomForm");
    };
    // The words at the end of the name, the longest match first; then those that are followed by others.
    for (size_t end = name.size(); end > 2;) {
        for (size_t at = name.starts_with(L'T') ? 1 : 0; at + 2 < end; ++at) {
            if (std::iswupper(name[at])) {
                if (const Class* type = FindClass(L"T" + std::wstring(name.substr(at, end - at))); fits(type)) {
                    return type;
                }
            }
        }
        do { // drop the last word
            --end;
        } while (end > 2 && !std::iswupper(name[end]));
        if (control && Lower(name.substr(0, end)).ends_with(L"grid")) {
            return FindClass(L"TStringGrid");
        }
    }
    if (control) {
        const std::wstring lower = Lower(name);
        for (const auto& [part, type] : {std::pair{L"grid", L"TStringGrid"},
                                         {L"label", L"TLabel"},
                                         {L"combo", L"TComboBox"},
                                         {L"checkbox", L"TCheckBox"},
                                         {L"memo", L"TMemo"},
                                         {L"edit", L"TEdit"},
                                         {L"panel", L"TPanel"},
                                         {L"button", L"TButton"}}) {
            if (lower.find(part) != std::wstring::npos) {
                return FindClass(type);
            }
        }
    }
    return nullptr;
}

const Property* FindPath(const Class& type, std::wstring_view path)
{
    const Class* owner = &type;
    for (;;) {
        const size_t dot = path.find(L'.');
        const Property* property = owner->Find(path.substr(0, dot));
        if (!property || dot == std::wstring_view::npos) {
            return property;
        }
        owner = property->type->type;
        if (!owner) {
            return nullptr;
        }
        path.remove_prefix(dot + 1);
    }
}

std::optional<int> PlaceOf(const Class& type, std::wstring_view path)
{
    constexpr int kInner = 1000; // more than any class has
    const size_t dot = path.find(L'.');
    const Property* property = type.Find(path.substr(0, dot));
    if (!property) {
        return std::nullopt;
    }
    int inner = 0;
    if (dot != std::wstring_view::npos) {
        const Class* owner = property->type->type;
        const Property* below = owner ? owner->Find(path.substr(dot + 1, path.find(L'.', dot + 1) - dot - 1)) : nullptr;
        inner = below ? below->place : kInner - 1; // what is not published comes last
    }
    return property->place * kInner + inner;
}

const Type* TypeWithValue(std::wstring_view name)
{
    const auto in = [name](const auto& names) {
        return std::ranges::any_of(names, [name](const auto& entry) { return EqualNoCase(entry.first, name); });
    };
    const wchar_t* const special = in(ColorNames()) ? L"TColor" : in(CursorNames()) ? L"TCursor" : nullptr;
    for (const Type& type : All().types) {
        if (special ? type.name == special
                    : type.kind == Type::Kind::Enumeration && type.name != L"Boolean" &&
                          std::ranges::any_of(type.names, [name](const std::wstring& n) { return EqualNoCase(n, name); })) {
            return &type;
        }
    }
    return nullptr;
}

std::wstring ToText(const Type& type, long long value)
{
    const auto named = [value](const auto& names) -> std::wstring {
        const auto it = std::ranges::find_if(names, [value](const auto& entry) {
            return static_cast<int>(entry.second) == static_cast<int>(value);
        });
        return it != names.end() ? it->first : std::to_wstring(value);
    };
    switch (type.kind) {
    case Type::Kind::Enumeration:
        if (value >= type.minimum && value - type.minimum < std::ssize(type.names)) {
            return type.names[static_cast<size_t>(value - type.minimum)];
        }
        break;
    case Type::Kind::Set: {
        std::wstring text;
        for (size_t i = 0; type.element && i < type.element->names.size() && i < 32; ++i) {
            if (value >> i & 1) {
                text += (text.empty() ? L"" : L", ") + type.element->names[i];
            }
        }
        return L"[" + text + L"]";
    }
    case Type::Kind::Integer:
        if (type.name == L"TColor") {
            const std::wstring text = named(ColorNames());
            return text.front() == L'c' ? text : std::format(L"${:08X}", static_cast<unsigned>(value));
        }
        if (type.name == L"TCursor") {
            return named(CursorNames());
        }
        if (type.name == L"TFontCharset") {
            return named(CharsetNames());
        }
        break;
    default:
        break;
    }
    return std::to_wstring(value);
}

std::optional<COLORREF> ParseColor(std::wstring_view text)
{
    for (const auto& [name, value] : ColorNames()) {
        if (EqualNoCase(name, text)) {
            return ToColor(value);
        }
    }
    const bool hex = text.starts_with(L'$');
    const std::wstring digits(text.substr(hex ? 1 : 0));
    wchar_t* end = nullptr;
    const long long value = std::wcstoll(digits.c_str(), &end, hex ? 16 : 10);
    if (digits.empty() || *end) {
        return std::nullopt;
    }
    return ToColor(static_cast<unsigned>(value));
}

const std::vector<std::pair<std::wstring, unsigned>>& ColorNames()
{
    static const std::vector<std::pair<std::wstring, unsigned>> names{
        {L"clBlack", 0x000000}, {L"clMaroon", 0x000080}, {L"clGreen", 0x008000}, {L"clOlive", 0x008080},
        {L"clNavy", 0x800000}, {L"clPurple", 0x800080}, {L"clTeal", 0x808000}, {L"clGray", 0x808080},
        {L"clSilver", 0xC0C0C0}, {L"clRed", 0x0000FF}, {L"clLime", 0x00FF00}, {L"clYellow", 0x00FFFF},
        {L"clBlue", 0xFF0000}, {L"clFuchsia", 0xFF00FF}, {L"clAqua", 0xFFFF00}, {L"clWhite", 0xFFFFFF},
        {L"clMoneyGreen", 0xC0DCC0}, {L"clSkyBlue", 0xF0CAA6}, {L"clCream", 0xF0FBFF}, {L"clMedGray", 0xA4A0A0},
        {L"clNone", 0x1FFFFFFF}, {L"clDefault", 0x20000000},
        {L"clScrollBar", kSystem | COLOR_SCROLLBAR}, {L"clBackground", kSystem | COLOR_BACKGROUND},
        {L"clActiveCaption", kSystem | COLOR_ACTIVECAPTION}, {L"clInactiveCaption", kSystem | COLOR_INACTIVECAPTION},
        {L"clMenu", kSystem | COLOR_MENU}, {L"clWindow", kSystem | COLOR_WINDOW},
        {L"clWindowFrame", kSystem | COLOR_WINDOWFRAME}, {L"clMenuText", kSystem | COLOR_MENUTEXT},
        {L"clWindowText", kSystem | COLOR_WINDOWTEXT}, {L"clCaptionText", kSystem | COLOR_CAPTIONTEXT},
        {L"clActiveBorder", kSystem | COLOR_ACTIVEBORDER}, {L"clInactiveBorder", kSystem | COLOR_INACTIVEBORDER},
        {L"clAppWorkSpace", kSystem | COLOR_APPWORKSPACE}, {L"clHighlight", kSystem | COLOR_HIGHLIGHT},
        {L"clHighlightText", kSystem | COLOR_HIGHLIGHTTEXT}, {L"clBtnFace", kSystem | COLOR_BTNFACE},
        {L"clBtnShadow", kSystem | COLOR_BTNSHADOW}, {L"clGrayText", kSystem | COLOR_GRAYTEXT},
        {L"clBtnText", kSystem | COLOR_BTNTEXT}, {L"clInactiveCaptionText", kSystem | COLOR_INACTIVECAPTIONTEXT},
        {L"clBtnHighlight", kSystem | COLOR_BTNHIGHLIGHT}, {L"cl3DDkShadow", kSystem | COLOR_3DDKSHADOW},
        {L"cl3DLight", kSystem | COLOR_3DLIGHT}, {L"clInfoText", kSystem | COLOR_INFOTEXT},
        {L"clInfoBk", kSystem | COLOR_INFOBK}, {L"clHotLight", kSystem | COLOR_HOTLIGHT},
        {L"clGradientActiveCaption", kSystem | COLOR_GRADIENTACTIVECAPTION},
        {L"clGradientInactiveCaption", kSystem | COLOR_GRADIENTINACTIVECAPTION},
        {L"clMenuHighlight", kSystem | COLOR_MENUHILIGHT}, {L"clMenuBar", kSystem | COLOR_MENUBAR},
    };
    return names;
}

const std::vector<std::pair<std::wstring, int>>& CursorNames()
{
    static const std::vector<std::pair<std::wstring, int>> names{
        {L"crDefault", 0}, {L"crNone", -1}, {L"crArrow", -2}, {L"crCross", -3}, {L"crIBeam", -4}, {L"crSizeNESW", -6},
        {L"crSizeNS", -7}, {L"crSizeNWSE", -8}, {L"crSizeWE", -9}, {L"crUpArrow", -10}, {L"crHourGlass", -11},
        {L"crDrag", -12}, {L"crNoDrop", -13}, {L"crHSplit", -14}, {L"crVSplit", -15}, {L"crMultiDrag", -16},
        {L"crSQLWait", -17}, {L"crNo", -18}, {L"crAppStart", -19}, {L"crHelp", -20}, {L"crHandPoint", -21},
        {L"crSizeAll", -22},
    };
    return names;
}

const std::vector<std::pair<std::wstring, int>>& CharsetNames()
{
    static const std::vector<std::pair<std::wstring, int>> names{
        {L"ANSI_CHARSET", 0}, {L"DEFAULT_CHARSET", 1}, {L"SYMBOL_CHARSET", 2}, {L"MAC_CHARSET", 77},
        {L"SHIFTJIS_CHARSET", 128}, {L"HANGEUL_CHARSET", 129}, {L"JOHAB_CHARSET", 130}, {L"GB2312_CHARSET", 134},
        {L"CHINESEBIG5_CHARSET", 136}, {L"GREEK_CHARSET", 161}, {L"TURKISH_CHARSET", 162},
        {L"VIETNAMESE_CHARSET", 163}, {L"HEBREW_CHARSET", 177}, {L"ARABIC_CHARSET", 178}, {L"BALTIC_CHARSET", 186},
        {L"RUSSIAN_CHARSET", 204}, {L"THAI_CHARSET", 222}, {L"EASTEUROPE_CHARSET", 238}, {L"OEM_CHARSET", 255},
    };
    return names;
}

} // namespace vcl
