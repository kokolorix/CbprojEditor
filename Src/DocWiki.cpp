#include "DocWiki.h"

#include <shellapi.h>

#include <algorithm>
#include <array>
#include <cwctype>
#include <format>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "BdsLib.h"
#include "CppText.h"
#include "Dfm.h"
#include "FormProperties.h"
#include "Project.h"
#include "TextFile.h"
#include "VclPalette.h"
#include "resource.h"

#pragma comment(lib, "shell32.lib")

namespace docwiki {
namespace {

std::wstring Lower(std::wstring_view text)
{
    std::wstring result(text);
    CharLowerBuffW(result.data(), static_cast<DWORD>(result.size()));
    return result;
}

struct Place {
    std::wstring unit;
    std::wstring name; ///< As it is written there.
};

/// Several units can have a type of the same name. Forms mean the one of the VCL.
int Rank(std::wstring_view unit)
{
    return unit.starts_with(L"Vcl.") ? 0 : unit.starts_with(L"System.") ? 1 : unit.starts_with(L"Data.") ? 2 : 3;
}

/// By the names of the types in lower case.
std::unordered_map<std::wstring, Place> ReadUnits()
{
    std::unordered_map<std::wstring, Place> units;
    const HMODULE module = GetModuleHandleW(nullptr);
    const HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(IDR_VCL_UNITS), RT_RCDATA);
    const HGLOBAL data = resource ? LoadResource(module, resource) : nullptr;
    if (!data) {
        return units;
    }
    const std::string_view text(static_cast<const char*>(LockResource(data)), SizeofResource(module, resource));
    std::wstring unit;
    for (size_t at = 0; at < text.size();) { // "<unit> <type> <type>...", one line for each unit
        const size_t end = std::min(text.find_first_of(" \r\n", at), text.size());
        if (end > at) {
            std::wstring word(text.begin() + static_cast<ptrdiff_t>(at), text.begin() + static_cast<ptrdiff_t>(end));
            if (unit.empty()) {
                unit = std::move(word);
            } else {
                Place& place = units[Lower(word)];
                if (place.unit.empty() || Rank(unit) < Rank(place.unit)) {
                    place = {unit, std::move(word)};
                }
            }
        }
        if (end < text.size() && text[end] == '\n') {
            unit.clear();
        }
        at = end + 1;
    }
    return units;
}

std::wstring Wide(std::string_view text)
{
    return FromUtf8(text);
}

/// The title of the page; empty if the type is unknown.
std::wstring PageOf(std::wstring_view type)
{
    static const std::unordered_map<std::wstring, Place> units = ReadUnits();
    const auto it = units.find(Lower(type.substr(0, type.find(L':')))); // "TActionClientItem:csButton"
    if (it != units.end()) {
        return it->second.unit + L"." + it->second.name;
    }
    const vcl::Creation* component = vcl::FindCreation(type); // such as those of the ribbon, which not each C++Builder has
    return component ? Wide(component->unit) + L"." + component->className : std::wstring();
}

Topic Search(Wiki wiki, std::wstring_view text)
{
    return {wiki, std::wstring(text), true};
}

/// The word that contains the place or ends there; empty if there is none.
std::pair<size_t, size_t> WordAt(std::string_view text, size_t position)
{
    size_t begin = std::min(position, text.size());
    size_t end   = begin;
    while (begin > 0 && cpp::IsWord(text[begin - 1])) {
        --begin;
    }
    while (end < text.size() && cpp::IsWord(text[end])) {
        ++end;
    }
    return {begin, end};
}

/// Finds out what the words in a unit stand for, without understanding all of C++.
class Code {
public:
    Code(std::string_view text, std::string_view header)
        : text_(cpp::Masked(text)), header_(cpp::Masked(header)), tokens_(cpp::Tokens(text_)),
          headerTokens_(cpp::Tokens(header_))
    {
    }

    Topic At(size_t position, std::string_view word) const
    {
        const std::wstring name = Wide(word);
        const auto token = std::ranges::find_if(tokens_, [position](const cpp::Token& t) { return t.at == position; });
        if (token == tokens_.end()) { // in a comment, a string or a directive
            return Alone(name);
        }
        const auto index = static_cast<size_t>(token - tokens_.begin());
        const std::string_view before = index > 0 ? tokens_[index - 1].text : std::string_view();
        if (index > 1 && (before == "->" || before == ".")) {
            const vcl::Class* owner = vcl::FindClass(TypeOf(index - 2));
            if (owner && owner->Find(name)) {
                return ForProperty(*owner, name);
            }
            if (!owner || tokens_[index - 2].text == "this") { // Form1->Button1
                if (const std::wstring type = Declared(word, index); !type.empty()) {
                    return ForType(type);
                }
            }
            return PageOf(name).empty() || before == "->" ? Search(Wiki::Libraries, name) : ForType(name);
        }
        if (index > 1 && before == "::") {
            const std::wstring scope = Wide(tokens_[index - 2].text);
            const vcl::Class* owner  = vcl::FindClass(scope);
            if (owner && owner->Find(name)) {
                return ForProperty(*owner, name);
            }
            if (!PageOf(scope + L"." + name).empty()) {
                return ForType(scope + L"." + name);
            }
            if (scope == L"std") {
                return Search(Wiki::Studio, L"std::" + name);
            }
        }
        if (PageOf(name).empty()) {
            if (const std::wstring type = Declared(word, index); !type.empty()) {
                return ForType(type);
            }
            if (const vcl::Class* own = vcl::FindClass(OwnBase(index)); own && own->Find(name)) {
                return ForProperty(*own, name);
            }
            if (const std::wstring base = Known(word); !base.empty()) { // a class of its own
                return ForType(base);
            }
        }
        return Alone(name);
    }

    /// A word without anything around it.
    static Topic Alone(const std::wstring& word)
    {
        if (!PageOf(word).empty()) {
            return ForType(word);
        }
        if (const vcl::Type* type = vcl::TypeWithValue(word)) {
            return ForType(type->name);
        }
        // Names of the reference are capitalized, unlike the keywords, the directives and the C library.
        const bool language = word.starts_with(L'_') || std::iswlower(word.front());
        return Search(language ? Wiki::Studio : Wiki::Libraries, word);
    }

private:
    using Tokens = std::vector<cpp::Token>;

    static bool IsName(std::string_view token) { return cpp::IsWord(token.front()) && !(token[0] >= '0' && token[0] <= '9'); }
    static bool IsType(std::string_view token) { return IsName(token) && !PageOf(Wide(token)).empty(); }

    /// The type of what ends with a token; empty if it is unknown.
    std::wstring TypeOf(size_t last) const
    {
        const std::string_view token = tokens_[last].text;
        if (token == ")") {
            return TypeInBrackets(last);
        }
        if (!IsName(token)) {
            return {};
        }
        const std::string_view before = last > 0 ? tokens_[last - 1].text : std::string_view();
        if (last > 1 && (before == "->" || before == ".")) {
            const vcl::Class* owner       = vcl::FindClass(TypeOf(last - 2));
            const vcl::Property* property = owner ? owner->Find(Wide(token)) : nullptr;
            if (property) {
                return property->type->name;
            }
            return Declared(token, last); // this->Button1, Form1->Button1
        }
        if (token == "this" || token == "Self") {
            return OwnBase(last);
        }
        if (std::wstring type = Declared(token, last); !type.empty()) {
            return type;
        }
        const vcl::Class* own         = vcl::FindClass(OwnBase(last));
        const vcl::Property* property = own ? own->Find(Wide(token)) : nullptr;
        return property ? property->type->name : std::wstring();
    }

    /// Of a cast: "dynamic_cast<TButton *>(Sender)" or "((TButton *)Sender)".
    std::wstring TypeInBrackets(size_t close) const
    {
        size_t open = close;
        for (int depth = 0;; --open) {
            depth += tokens_[open].text == ")" ? 1 : tokens_[open].text == "(" ? -1 : 0;
            if (depth == 0) {
                break;
            }
            if (open == 0) {
                return {};
            }
        }
        size_t from = open;
        if (open > 0 && tokens_[open - 1].text == ">") {
            while (from > 0 && tokens_[from].text != "<") {
                --from;
            }
        } else if (open > 0 && IsName(tokens_[open - 1].text)) { // the result of a function
            return {};
        } else if (tokens_[open + 1].text != "(") {
            return open + 2 == close ? TypeOf(open + 1) : std::wstring();
        }
        for (size_t i = from; i < close && tokens_[i].text != ">"; ++i) {
            if (IsType(tokens_[i].text)) {
                return Wide(tokens_[i].text);
            }
        }
        return {};
    }

    /// The type of a variable, from the nearest declaration before a token or else from the header.
    std::wstring Declared(std::string_view name, size_t before) const
    {
        for (const Tokens* tokens : {&tokens_, &headerTokens_}) {
            for (size_t i = tokens == &tokens_ ? before + 1 : tokens->size(); i-- > 0;) {
                if ((*tokens)[i].text == name) {
                    if (std::wstring type = DeclaredAt(*tokens, i); !type.empty()) {
                        return type;
                    }
                }
            }
        }
        return {};
    }

    /// The type itself, or the one that a class of the unit derives from; empty for anything else.
    std::wstring Known(std::string_view type) const
    {
        if (!IsName(type)) {
            return {};
        }
        if (IsType(type)) {
            return Wide(type);
        }
        std::wstring base = BaseOf(headerTokens_, type);
        return base.empty() ? BaseOf(tokens_, type) : base;
    }

    std::wstring DeclaredAt(const Tokens& tokens, size_t name) const
    {
        const std::string_view next = name + 1 < tokens.size() ? tokens[name + 1].text : std::string_view();
        if (next == ":" && name + 2 < tokens.size() && IsType(tokens[name + 2].text)) { // Pascal
            return Known(tokens[name + 2].text);
        }
        if (next.empty() || std::string_view(";,=)({[:").find(next) == std::string_view::npos) {
            return {};
        }
        size_t at = name;
        const auto back = [&tokens, &at](std::initializer_list<std::string_view> skipped) {
            while (at > 0 && std::ranges::find(skipped, tokens[at - 1].text) != skipped.end()) {
                --at;
            }
        };
        back({"*", "&", "const", "__fastcall"});
        while (at > 1 && tokens[at - 1].text == "," && IsName(tokens[at - 2].text)) { // TEdit *Edit1, *Edit2;
            at -= 2;
            back({"*", "&"});
        }
        if (at == 0) {
            return {};
        }
        const std::string_view type = tokens[at - 1].text;
        if (type == ">" && at > 1) { // std::unique_ptr<TStringList>
            back({">", "*", "const"});
            return at > 0 && IsName(tokens[at - 1].text) ? Known(tokens[at - 1].text) : std::wstring();
        }
        if (type == "auto" && next == "=" && name + 3 < tokens.size() && tokens[name + 2].text == "new") {
            return Known(tokens[name + 3].text);
        }
        return Known(type);
    }

    /// The class of the VCL that the class derives from whose method contains the token.
    std::wstring OwnBase(size_t token) const
    {
        for (size_t i = token; i >= 3; --i) {
            if (tokens_[i].text != "(" || !IsName(tokens_[i - 1].text) || tokens_[i - 2].text != "::" ||
                !IsName(tokens_[i - 3].text)) {
                continue;
            }
            if (std::wstring base = Known(tokens_[i - 3].text); !base.empty()) {
                return base;
            }
        }
        return {};
    }

    /// From "class TForm1 : public TForm".
    static std::wstring BaseOf(const Tokens& tokens, std::string_view name)
    {
        for (size_t i = 1; i + 2 < tokens.size(); ++i) {
            if (tokens[i].text != name || tokens[i + 1].text != ":") {
                continue;
            }
            for (size_t base = i + 2; base < tokens.size() && tokens[base].text != "{" && tokens[base].text != ","; ++base) {
                if (IsType(tokens[base].text)) {
                    return Wide(tokens[base].text);
                }
            }
        }
        return {};
    }

    std::string text_;
    std::string header_;
    Tokens tokens_;
    Tokens headerTokens_;
};

bool Contains(const dfm::Span& span, size_t position)
{
    return position >= span.begin && position < span.end;
}

/// For a place in an object or an item.
Topic InOwner(const dfm::Owner& owner, const vcl::Class* type, const std::wstring& className, size_t position)
{
    for (const dfm::Property& property : owner.properties) {
        if (position < property.nameSpan.begin || position > property.value.span.end) {
            continue;
        }
        for (const dfm::Item& item : property.value.items) {
            const vcl::Class* itemType = Contains(item.span, position) ? form::ItemClass(type, property.name, item) : nullptr;
            if (itemType) {
                return InOwner(item, itemType, itemType->name, position);
            }
        }
        if (type) {
            return ForProperty(*type, property.name);
        }
    }
    return ForType(type ? type->name : className);
}

Topic InObject(const dfm::Object& object, bool root, size_t position)
{
    for (const auto& child : object.children) {
        if (Contains(child->span, position)) {
            return InObject(*child, false, position);
        }
    }
    const vcl::Class* type = vcl::FindClass(object.className);
    if (!type && root) { // a class of its own, of which the text does not tell more
        const bool form = object.Find(L"Caption") || object.Find(L"ClientWidth") || object.Find(L"BorderStyle");
        type = vcl::FindClass(form ? L"TForm" : object.Find(L"TabOrder") ? L"TFrame" : L"TDataModule");
    } else if (!type) {
        type = vcl::GuessClass(object.className, object.Find(L"Width") && object.Find(L"Height"));
    }
    return InOwner(object, type, object.className, position);
}

/// Such as "Florence"; empty if it is not known.
std::wstring Release()
{
    // "...\Studio\37.0\lib"
    const std::wstring version = BdsLibFolder().parent_path().filename().wstring();
    constexpr std::array<std::pair<std::wstring_view, std::wstring_view>, 8> kReleases{{{L"37.0", L"Florence"},
                                                                                       {L"23.0", L"Athens"},
                                                                                       {L"22.0", L"Alexandria"},
                                                                                       {L"21.0", L"Sydney"},
                                                                                       {L"20.0", L"Rio"},
                                                                                       {L"19.0", L"Tokyo"},
                                                                                       {L"18.0", L"Berlin"},
                                                                                       {L"17.0", L"Seattle"}}};
    const auto it = std::ranges::find(kReleases, std::wstring_view(version), [](const auto& release) { return release.first; });
    return it != kReleases.end() ? std::wstring(it->second) : std::wstring();
}

std::wstring Encoded(std::wstring_view text)
{
    std::wstring result;
    for (const char c : ToUtf8(text)) {
        const bool plain = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                           std::string_view("-_.").find(c) != std::string_view::npos;
        result += plain ? std::wstring(1, static_cast<wchar_t>(c)) : std::format(L"%{:02X}", static_cast<unsigned char>(c));
    }
    return result;
}

} // namespace

Topic ForType(std::wstring_view name)
{
    std::wstring page = PageOf(name);
    return page.empty() ? Search(Wiki::Libraries, name) : Topic{Wiki::Libraries, std::move(page)};
}

Topic ForProperty(const vcl::Class& type, std::wstring_view path)
{
    Topic topic = ForType(type.name);
    const vcl::Class* owner = &type;
    while (owner) {
        const size_t dot = path.find(L'.');
        const vcl::Property* property = owner->Find(path.substr(0, dot));
        if (!property || !property->owner || PageOf(property->owner->name).empty()) {
            break;
        }
        topic = {Wiki::Libraries, PageOf(property->owner->name) + L"." + property->name};
        if (dot == std::wstring_view::npos) {
            break;
        }
        path.remove_prefix(dot + 1);
        owner = property->type->type;
    }
    return topic;
}

Topic ForOption(std::wstring_view name)
{
    for (const auto& [prefix, page] : {std::pair{L"BCC_", L"C++_Compiler"},
                                       {L"ILINK_", L"C++_Linker"},
                                       {L"DCC_", L"Delphi_Compiler"}}) {
        if (name.starts_with(prefix)) {
            return {Wiki::Studio, page};
        }
    }
    return {Wiki::Studio, L"Setting_Project_Options"};
}

Topic ForCode(std::string_view text, size_t position, std::string_view header)
{
    const auto [begin, end] = WordAt(text, position);
    return begin == end ? Topic{} : Code(text, header).At(begin, text.substr(begin, end - begin));
}

Topic ForForm(std::string_view text, size_t position)
{
    try {
        const std::unique_ptr<dfm::Object> root = dfm::Parse(text);
        return InObject(*root, true, position);
    } catch (const xml::Error&) { // while it is being typed
        return ForWord(text, position);
    }
}

Topic ForWord(std::string_view text, size_t position)
{
    const auto [begin, end] = WordAt(text, position);
    return begin == end ? Topic{} : Code::Alone(Wide(text.substr(begin, end - begin)));
}

std::wstring Url(const Topic& topic)
{
    const std::wstring release = Release();
    const std::wstring wiki = std::wstring(L"https://docwiki.embarcadero.com/") +
                              (topic.wiki == Wiki::Libraries ? L"Libraries/" : L"RADStudio/") +
                              (release.empty() ? L"" : release + L"/");
    if (topic.search) {
        return wiki + L"e/index.php?title=Special:Search&go=Go&search=" + Encoded(topic.name);
    }
    return wiki + L"en/" + (topic.name.empty() ? L"Main_Page" : Encoded(topic.name));
}

bool Open(HWND window, const Topic& topic)
{
    return reinterpret_cast<INT_PTR>(ShellExecuteW(window, L"open", Url(topic).c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

} // namespace docwiki
