#include "VclPalette.h"

#include <windows.h>

#include <algorithm>
#include <map>
#include <set>

#include "TextFile.h"
#include "resource.h"

namespace vcl {
namespace {

/// Classes have ASCII names, and case does not matter in a form.
struct Less {
    using is_transparent = void;
    bool operator()(std::wstring_view a, std::wstring_view b) const
    {
        return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) ==
               CSTR_LESS_THAN;
    }
};

struct Data {
    std::map<std::wstring, Creation, Less> creations;
    std::map<std::wstring, Signature, Less> signatures;
    std::map<std::wstring, ItemCreation, Less> items;
    std::set<std::wstring, Less> elsewhere; ///< Class and property with a space between them.
    std::vector<PalettePage> pages;
    std::vector<ActionCategory> actions;

    Data();
};

/// The next word, without it in the rest.
std::string_view Take(std::string_view& rest)
{
    const size_t end = std::min(rest.find(' '), rest.size());
    const std::string_view word = rest.substr(0, end);
    rest.remove_prefix(std::min(end + 1, rest.size()));
    return word;
}

Data::Data()
{
    const HMODULE module = GetModuleHandleW(nullptr);
    const HRSRC place = FindResourceW(module, MAKEINTRESOURCEW(IDR_VCL_PALETTE), RT_RCDATA);
    const HGLOBAL data = place ? LoadResource(module, place) : nullptr;
    if (!data) {
        return;
    }
    const std::string_view text(static_cast<const char*>(LockResource(data)), SizeofResource(module, place));
    std::vector<std::vector<std::wstring>> names; // of the pages, as their classes come later
    std::vector<std::vector<std::pair<std::wstring, std::wstring>>> actionNames;
    std::vector<std::string>* stored = nullptr;
    bool inActions = false;
    for (size_t begin = 0; begin < text.size();) {
        const size_t end = std::min(text.find('\n', begin), text.size());
        std::string_view line = text.substr(begin, end - begin);
        begin = end + 1;
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        if (line.starts_with(' ')) {
            if (stored) {
                stored->emplace_back(line);
            } else if (inActions) {
                line.remove_prefix(1);
                const std::wstring name = FromUtf8(Take(line));
                actionNames.back().emplace_back(name, FromUtf8(line));
            } else if (!names.empty()) {
                names.back().push_back(FromUtf8(line.substr(1)));
            }
            continue;
        }
        const std::string_view what = Take(line);
        if (what == "page") {
            pages.push_back({FromUtf8(line), {}});
            names.emplace_back();
        } else if (what == "class") {
            const std::wstring name = FromUtf8(Take(line));
            Creation& creation = creations[name];
            stored = &creation.stored;
            creation.className = name;
            creation.unit = Take(line);
            creation.role = line == "component" ? Role::Component : line == "graphic" ? Role::Graphic : Role::Window;
            creation.container = line == "container";
        } else if (what == "actions") {
            actions.push_back({FromUtf8(line), {}});
            actionNames.emplace_back();
            inActions = true;
        } else if (what == "item") {
            ItemCreation& creation = items[FromUtf8(Take(line))];
            stored = &creation.stored;
            creation.className = FromUtf8(line);
        } else if (what == "elsewhere") {
            elsewhere.insert(FromUtf8(line));
        } else if (what == "event") {
            Signature& signature = signatures[FromUtf8(Take(line))];
            signature.unit   = Take(line);
            signature.result = Take(line);
            signature.parameters = line.size() > 2 ? line.substr(1, line.size() - 2) : std::string_view();
        }
    }
    for (size_t i = 0; i < pages.size(); ++i) {
        for (const std::wstring& name : names[i]) {
            if (const auto it = creations.find(name); it != creations.end()) {
                pages[i].classes.push_back(&it->second);
            }
        }
    }
    for (size_t i = 0; i < actions.size(); ++i) {
        for (const auto& [name, base] : actionNames[i]) {
            if (const auto it = creations.find(name); it != creations.end()) {
                actions[i].actions.push_back({&it->second, base});
            }
        }
    }
}

const Data& All()
{
    static const Data data;
    return data;
}

} // namespace

const Creation* FindCreation(std::wstring_view className)
{
    const auto it = All().creations.find(className);
    return it != All().creations.end() ? &it->second : nullptr;
}

const ItemCreation* FindItemCreation(std::wstring_view collectionClass)
{
    const auto it = All().items.find(collectionClass);
    return it != All().items.end() ? &it->second : nullptr;
}

bool IsStoredByName(std::wstring_view className, std::wstring_view property)
{
    return !All().elsewhere.contains(std::wstring(className) + L" " + std::wstring(property));
}

const std::vector<ActionCategory>& StandardActions()
{
    return All().actions;
}

const std::vector<PalettePage>& PalettePages()
{
    return All().pages;
}

const Signature* FindSignature(std::wstring_view eventType)
{
    const auto it = All().signatures.find(eventType);
    return it != All().signatures.end() ? &it->second : nullptr;
}

std::vector<const Signature*> Signatures()
{
    std::vector<const Signature*> result;
    for (const auto& [type, signature] : All().signatures) {
        result.push_back(&signature);
    }
    return result;
}

} // namespace vcl
