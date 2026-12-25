#include "VclPalette.h"

#include <windows.h>

#include <algorithm>
#include <map>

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
    std::vector<PalettePage> pages;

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
    Creation* current = nullptr;
    for (size_t begin = 0; begin < text.size();) {
        const size_t end = std::min(text.find('\n', begin), text.size());
        std::string_view line = text.substr(begin, end - begin);
        begin = end + 1;
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        if (line.starts_with(' ')) {
            if (current) {
                current->stored.emplace_back(line);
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
            current = &creations[name];
            current->className = name;
            current->unit = Take(line);
            current->role = line == "component" ? Role::Component : line == "graphic" ? Role::Graphic : Role::Window;
            current->container = line == "container";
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
