#include "ProjectUses.h"

#include <algorithm>
#include <execution>
#include <mutex>
#include <set>

#include "CppText.h"
#include "Project.h"
#include "Unit.h"

namespace code {
namespace {

enum class Kind { Code, Form, Other };

Kind KindOf(const std::filesystem::path& path)
{
    const std::wstring extension = path.extension().native();
    for (const wchar_t* code : {L".cpp", L".h", L".hpp", L".c", L".cc", L".cxx", L".hxx", L".inc"}) {
        if (EqualNoCase(extension, code)) {
            return Kind::Code;
        }
    }
    return EqualNoCase(extension, L".dfm") ? Kind::Form : Kind::Other;
}

/// The classes in a text with one of their base classes: "class TOrder : public TBase".
std::vector<std::pair<std::string, std::string>> BasesIn(std::string_view text)
{
    std::vector<std::pair<std::string, std::string>> result;
    const std::string masked = cpp::Masked(text);
    const std::vector<cpp::Token> tokens = cpp::Tokens(masked);
    for (size_t i = 0; i + 3 < tokens.size(); ++i) {
        if (tokens[i].text != "class" && tokens[i].text != "struct") {
            continue;
        }
        std::string_view name;
        size_t at = i + 1;
        while (at < tokens.size() && cpp::IsWord(tokens[at].text.front())) {
            name = tokens[at].text == "final" ? name : tokens[at].text;
            ++at;
        }
        if (at >= tokens.size() || tokens[at].text != ":") {
            continue;
        }
        for (; at < tokens.size() && tokens[at].text != "{" && tokens[at].text != ";"; ++at) {
            if (cpp::IsWord(tokens[at].text.front())) {
                result.emplace_back(name, tokens[at].text);
            }
        }
    }
    return result;
}

Use LineAt(std::string_view text, size_t at)
{
    const size_t start = at == 0 ? 0 : text.rfind('\n', at - 1) + 1; // npos + 1 is 0
    const size_t begin = std::min(text.find_first_not_of(" \t", start), text.size());
    std::string line(text.substr(begin, std::min(text.find('\n', begin), text.size()) - begin));
    line.erase(line.find_last_not_of(" \t\r") + 1);
    return {static_cast<size_t>(std::ranges::count(text.substr(0, start), '\n')), std::move(line)};
}

} // namespace

std::vector<FileUses> FindInFiles(const std::vector<std::filesystem::path>& files, const ReadSource& read,
                                  const std::string& className, const std::string& variable,
                                  const std::vector<std::string>& members)
{
    struct File {
        std::filesystem::path path;
        Kind kind = Kind::Other;
        std::string bytes; ///< Empty if nothing in it matters.
        std::vector<std::pair<std::string, std::string>> bases;
        std::vector<Use> uses;
    };
    std::vector<File> all;
    for (const std::filesystem::path& path : files) {
        if (const Kind kind = KindOf(path); kind != Kind::Other) {
            all.push_back({path, kind});
        }
    }
    const auto hasMember = [&members](const std::string& text) {
        return std::ranges::any_of(members, [&text](const std::string& member) { return HasWord(text, member); });
    };
    std::for_each(std::execution::par, all.begin(), all.end(), [&](File& file) {
        std::string bytes;
        if (!read(file.path, bytes)) {
            return;
        }
        if (file.kind == Kind::Code && EqualNoCase(file.path.extension().native().substr(0, 2), L".h")) {
            file.bases = BasesIn(bytes);
        }
        if (hasMember(bytes)) {
            file.bytes = std::move(bytes);
        }
    });

    std::set<std::string> classes{className};
    for (bool more = true; more;) {
        more = false;
        for (const File& file : all) {
            for (const auto& [name, base] : file.bases) {
                more = (classes.contains(base) && !name.empty() && classes.insert(name).second) || more;
            }
        }
    }

    std::for_each(std::execution::par, all.begin(), all.end(), [&](File& file) {
        if (file.bytes.empty()) {
            return;
        }
        for (const std::string& member : members) {
            if (file.kind == Kind::Code) {
                for (const std::string& name : classes) {
                    const bool known = HasWord(file.bytes, name) || (name == className && HasWord(file.bytes, variable));
                    if (known) {
                        std::ranges::move(FindUses(file.bytes, name, variable, member).sure, std::back_inserter(file.uses));
                    }
                }
                continue;
            }
            const bool derived = classes.contains(unit::ReadForm(file.bytes).className);
            for (const std::string& text : {"inherited " + member + ":", variable + "." + member}) {
                for (size_t at = 0; (derived || text.starts_with(variable)) &&
                                    (at = file.bytes.find(text, at)) != std::string::npos;
                     at += text.size()) {
                    const size_t end = at + text.size();
                    if ((at == 0 || !cpp::IsWord(file.bytes[at - 1])) &&
                        (end == file.bytes.size() || text.back() == ':' || !cpp::IsWord(file.bytes[end]))) {
                        file.uses.push_back(LineAt(file.bytes, at));
                    }
                }
            }
        }
        std::ranges::sort(file.uses, {}, &Use::line);
        const auto same = std::ranges::unique(file.uses, {}, &Use::line);
        file.uses.erase(same.begin(), same.end());
    });
    std::vector<FileUses> result;
    for (File& file : all) {
        if (!file.uses.empty()) {
            result.push_back({std::move(file.path), std::move(file.uses)});
        }
    }
    return result;
}

} // namespace code
