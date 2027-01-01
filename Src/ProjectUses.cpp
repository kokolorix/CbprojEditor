#include "ProjectUses.h"

#include <algorithm>
#include <cctype>
#include <execution>
#include <mutex>
#include <set>

#include "CppText.h"
#include "Project.h"
#include "TextFile.h"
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

struct File {
    std::filesystem::path path;
    Kind kind = Kind::Other;
    std::string bytes; ///< Empty if nothing in it matters.
    std::vector<std::pair<std::string, std::string>> bases;
    std::vector<Use> uses;
};

/// The files with the text of those that have one of the members, and the class with all that derive from it.
std::pair<std::vector<File>, std::set<std::string>> ReadFiles(const std::vector<std::filesystem::path>& files,
                                                              const ReadSource& read, const std::string& className,
                                                              const std::vector<std::string>& members)
{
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
    return {std::move(all), std::move(classes)};
}

/// Whether the text defines one of the classes or a member of it.
bool Defines(const File& file, const std::vector<cpp::Token>& tokens, const std::set<std::string>& classes)
{
    if (std::ranges::any_of(file.bases, [&classes](const auto& pair) { return classes.contains(pair.first); })) {
        return true;
    }
    for (size_t i = 0; i + 1 < tokens.size(); ++i) {
        if (tokens[i + 1].text == "::" && classes.contains(std::string(tokens[i].text))) {
            return true;
        }
    }
    return false;
}

/// Whether a file that knows the class may use a method of it.
bool MayUse(const File& file, const std::string& className, const std::set<std::string>& classes, const std::string& method)
{
    if (file.kind == Kind::Form) {
        const std::string form = unit::ReadForm(file.bytes).className;
        if (form != className && classes.contains(form)) {
            return true;
        }
        for (size_t at = 0; (at = file.bytes.find("." + method, at)) != std::string::npos; ++at) { // Frame1.Button1Click
            const size_t end = at + 1 + method.size();
            if (end == file.bytes.size() || !cpp::IsWord(file.bytes[end])) {
                return true;
            }
        }
        return false;
    }
    if (!HasWordOutsideComments(file.bytes, method)) {
        return false;
    }
    const std::string masked = cpp::Masked(file.bytes);
    const std::vector<cpp::Token> tokens = cpp::Tokens(masked);
    std::set<std::string> derived = classes;
    derived.erase(className);
    if (Defines(file, tokens, derived)) {
        return true;
    }
    for (size_t i = 0; i < tokens.size(); ++i) {
        if (tokens[i].text != method) {
            continue;
        }
        const std::string_view before = i > 1 ? tokens[i - 1].text : std::string_view();
        if (((before == "->" || before == ".") && tokens[i - 2].text != "this") ||
            (before == "::" && classes.contains(std::string(tokens[i - 2].text)))) {
            return true;
        }
    }
    bool other = false; // in a macro or a string
    cpp::ForEachPart(file.bytes, [&](cpp::Part part, std::string_view piece) {
        other = other || ((part == cpp::Part::String || part == cpp::Part::Directive) && HasWord(piece, method));
    });
    return other;
}

} // namespace

std::vector<FileUses> FindInFiles(const std::vector<std::filesystem::path>& files, const ReadSource& read,
                                  const std::string& className, const std::string& variable,
                                  const std::vector<std::string>& members)
{
    auto [all, classes] = ReadFiles(files, read, className, members);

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
            std::vector<std::string> texts{variable + "." + member};
            if (classes.contains(unit::ReadForm(file.bytes).className)) { // "= Button1Click" is that of the ancestor
                texts.insert(texts.end(), {"inherited " + member + ":", "= " + member});
            }
            if (std::ranges::any_of(classes, [&file](const std::string& name) { return HasWord(file.bytes, name); })) {
                texts.push_back("." + member); // Frame1.Button1Click
            }
            for (const std::string& text : texts) {
                for (size_t at = 0; (at = file.bytes.find(text, at)) != std::string::npos; at += text.size()) {
                    const size_t end = at + text.size();
                    if ((at == 0 || !cpp::IsWord(text.front()) || !cpp::IsWord(file.bytes[at - 1])) &&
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

std::vector<FileUses> FindForm(const std::vector<std::filesystem::path>& files,
                               const std::function<bool(const std::filesystem::path& file)>& inProject, const ReadSource& read,
                               const std::wstring& header, const std::string& className, const std::string& variable)
{
    std::vector<FileUses> all(files.size());
    std::ranges::transform(files, all.begin(), [](const std::filesystem::path& file) { return FileUses{file, {}}; });
    const std::string name = ToUtf8(header);
    const auto includes = [&name](const std::string& bytes) {
        bool found = false;
        cpp::ForEachPart(bytes, [&](cpp::Part part, std::string_view piece) {
            found = found || (part == cpp::Part::Directive && piece.find("include") != std::string_view::npos &&
                              !std::ranges::search(piece, name, [](char a, char b) {
                                   return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
                               }).empty());
        });
        return found;
    };
    std::for_each(std::execution::par, all.begin(), all.end(), [&](FileUses& file) {
        const Kind kind = KindOf(file.path);
        std::string bytes;
        if (kind == Kind::Other || !read(file.path, bytes) || (!HasWord(bytes, className) && !HasWord(bytes, variable))) {
            return;
        }
        if (!inProject(file.path)) {
            std::string beside;
            const bool known = includes(bytes) ||
                               (read(std::filesystem::path(file.path).replace_extension(L".h"), beside) && includes(beside));
            if (!known) {
                return;
            }
        }
        if (kind == Kind::Code) {
            file.uses = FindWord(bytes, className);
            std::ranges::move(FindWord(bytes, variable), std::back_inserter(file.uses));
        } else {
            for (size_t at = 0; at < bytes.size();) {
                const size_t end = std::min(bytes.find('\n', at), bytes.size());
                const std::string_view line = std::string_view(bytes).substr(at, end - at);
                const std::string_view plain = line.substr(0, line.find('\'')); // without a text
                if (HasWord(plain, className) || HasWord(plain, variable)) {
                    file.uses.push_back(LineAt(bytes, at));
                }
                at = end + 1;
            }
        }
        std::ranges::sort(file.uses, {}, &Use::line);
        const auto same = std::ranges::unique(file.uses, {}, &Use::line);
        file.uses.erase(same.begin(), same.end());
    });
    std::erase_if(all, [](const FileUses& file) { return file.uses.empty(); });
    return all;
}

std::vector<std::string> FindUsedMethods(const std::vector<std::filesystem::path>& files, const ReadSource& read,
                                         const std::string& className, const std::string& variable,
                                         const std::vector<std::string>& methods)
{
    const auto [all, classes] = ReadFiles(files, read, className, methods);
    std::vector<std::string> used;
    std::mutex mutex;
    std::for_each(std::execution::par, all.begin(), all.end(), [&](const File& file) {
        if (file.bytes.empty() ||
            (!HasWord(file.bytes, variable) &&
             std::ranges::none_of(classes, [&file](const std::string& name) { return HasWord(file.bytes, name); }))) {
            return;
        }
        for (const std::string& method : methods) {
            if (HasWord(file.bytes, method) && MayUse(file, className, classes, method)) {
                const std::lock_guard lock(mutex);
                used.push_back(method);
            }
        }
    });
    std::ranges::sort(used);
    const auto same = std::ranges::unique(used);
    used.erase(same.begin(), same.end());
    return used;
}

} // namespace code
