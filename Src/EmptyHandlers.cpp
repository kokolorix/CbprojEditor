#include "EmptyHandlers.h"

#include <algorithm>
#include <memory>
#include <set>
#include <string_view>

#include "CppText.h"
#include "Dfm.h"
#include "DfmEdit.h"
#include "TextFile.h"
#include "UnitCode.h"
#include "VclPalette.h"

namespace handlers {
namespace {

std::string Lower(std::string text)
{
    std::ranges::transform(text, text.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return text;
}

/// The types of the parameters without their names, namespaces and "const", so that they can be compared.
std::string Types(std::string_view parameters)
{
    const std::vector<cpp::Token> tokens = cpp::Tokens(parameters);
    std::string result;
    std::vector<std::string_view> type;
    const auto finish = [&] {
        const auto words = std::ranges::count_if(type, [](std::string_view t) { return cpp::IsWord(t.front()); });
        if (words > 1 && cpp::IsWord(type.back().front())) {
            type.pop_back(); // the name
        }
        for (const std::string_view token : type) {
            result += token == "String" ? "UnicodeString" : token == "Char" ? "WideChar" : token;
            result += ' ';
        }
        result += ',';
        type.clear();
    };
    int depth = 0;
    for (size_t i = 0; i < tokens.size(); ++i) {
        const std::string_view token = tokens[i].text;
        depth += token == "<" || token == "(" ? 1 : token == ">" || token == ")" ? -1 : 0;
        if (token == "," && depth == 0) {
            finish();
        } else if (token != "const" && token != "::" && !(i + 1 < tokens.size() && tokens[i + 1].text == "::")) {
            type.push_back(token);
        }
    }
    finish();
    return result;
}

bool IsEvent(const code::EmptyMethod& method)
{
    static const std::set<std::string> known = [] {
        std::set<std::string> result;
        for (const vcl::Signature* signature : vcl::Signatures()) {
            result.insert(signature->result + ' ' + Types(signature->parameters));
        }
        return result;
    }();
    return known.contains(method.result + ' ' + Types(method.parameters));
}

} // namespace

std::vector<std::string> RemoveEmpty(Unit& unit, const std::string* saved, const FindUsed& findUsed)
{
    if (dfm::IsBinary(unit.form)) {
        return {};
    }
    const TextFile form = DecodeTextFile(unit.form);
    if (!form.error.empty() || EncodeTextFile(form.text, form) != unit.form) {
        return {};
    }
    const std::unique_ptr<dfm::Object> root = dfm::Parse(form.text);
    const std::string className = ToUtf8(root->className);

    std::vector<std::string> names;
    for (const code::EmptyMethod& method : code::FindEmptyMethods(unit.header, unit.source, className)) {
        // The event of a component of someone else is known only by its use.
        const std::vector<std::string> one{method.name};
        const std::string without = dfm::RemoveMethods(form.text, *root, one);
        const bool other = code::HasWord(Lower(without), Lower(method.name)); // not a property of its own
        if (!other && (without != form.text || IsEvent(method))) {
            names.push_back(method.name);
        }
    }
    if (names.empty()) {
        return {};
    }
    const std::vector<std::string> used = findUsed(className, ToUtf8(root->name), names);
    std::erase_if(names, [&used](const std::string& name) { return std::ranges::find(used, name) != used.end(); });
    if (names.empty()) {
        return {};
    }
    Unit result{EncodeTextFile(dfm::RemoveMethods(form.text, *root, names), form), unit.header, unit.source};
    for (const std::string& name : names) {
        result.header = code::RemoveDeclaration(result.header, className, name);
        result.source = code::RemoveBody(result.source, className, name, saved && !code::HasWord(*saved, name) ? saved : nullptr);
    }
    unit = std::move(result);
    return names;
}

} // namespace handlers
