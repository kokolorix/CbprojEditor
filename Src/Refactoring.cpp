#include "Refactoring.h"

#include <algorithm>
#include <array>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "LineDiff.h"
#include "TextFile.h"

namespace refactoring {

namespace {

namespace fs = std::filesystem;
using symbols::FileSymbols;
using symbols::Symbol;

constexpr size_t kAround = 3;        ///< Lines of the preview before and after a change.
constexpr size_t kMaxAncestors = 200;

std::string_view LastPart(std::string_view name)
{
    const size_t at = name.rfind("::");
    return at == name.npos ? name : name.substr(at + 2);
}

/// As symbols::Subject has it.
std::string KeyOf(const FileSymbols& file, const Symbol& symbol)
{
    return ToUtf8(symbols::KeyOf(file.path)) + '|' + symbol.Label();
}

/// The classes of all files with their bases. Those with the same name count as one, whatever their namespace is.
class Classes {
public:
    Classes(const symbols::Snapshot& snapshot, const symbols::Unsaved& unsaved) : snapshot_(snapshot), unsaved_(unsaved) {}

    /// The class itself and all that it is derived from.
    const std::unordered_set<std::string>& WithBases(const std::string& name)
    {
        const auto [it, added] = known_.try_emplace(name);
        if (added) {
            std::vector<std::string> open{name};
            while (!open.empty() && it->second.size() < kMaxAncestors) {
                const std::string next = std::move(open.back());
                open.pop_back();
                if (it->second.insert(next).second) {
                    AddBases(next, open);
                }
            }
        }
        return it->second;
    }

private:
    void AddBases(const std::string& name, std::vector<std::string>& bases) const
    {
        const auto add = [&bases](std::string_view list) {
            int angles = 0;
            std::string base;
            const auto finish = [&] {
                if (!base.empty()) {
                    bases.emplace_back(LastPart(base));
                }
                base.clear();
            };
            for (const char c : list) {
                angles += c == '<' ? 1 : c == '>' ? -1 : 0;
                if (c == ',' && angles == 0) {
                    finish();
                } else if (c != ' ' && c != '>' && angles == 0) {
                    base += c;
                }
            }
            finish();
        };
        for (const symbols::Snapshot::Entry& entry : snapshot_.Find(name)) {
            if (entry.symbol->kind == Symbol::Kind::Class) {
                add(entry.symbol->bases);
            }
        }
        for (const auto& file : unsaved_) {
            for (const Symbol& symbol : file->symbols) {
                if (symbol.kind == Symbol::Kind::Class && symbol.name == name) {
                    add(symbol.bases);
                }
            }
        }
    }

    const symbols::Snapshot& snapshot_;
    const symbols::Unsaved& unsaved_;
    std::unordered_map<std::string, std::unordered_set<std::string>> known_;
};

/// Whether the declaration with the name at this place says that the method is virtual.
bool SaysVirtual(std::string_view code, size_t at)
{
    const size_t before = code.find_last_of(";{}", at);
    const size_t begin  = before == code.npos ? 0 : before + 1;
    const size_t end    = std::min(code.find_first_of(";{", at), code.size());
    return std::ranges::any_of(cpp::Tokens(code.substr(begin, end - begin)), [](const cpp::Token& token) {
        return token.text == "virtual" || token.text == "override" || token.text == "final" || token.text == "DYNAMIC";
    });
}

} // namespace

Lines::Lines(std::string_view text) : text_(text), begins_{0}
{
    for (size_t at = text.find_first_of("\r\n"); at != text.npos; at = text.find_first_of("\r\n", at)) {
        at += text.substr(at, 2) == "\r\n" ? 2 : 1;
        begins_.push_back(at);
    }
}

size_t Lines::Of(size_t at) const
{
    return static_cast<size_t>(std::ranges::upper_bound(begins_, at) - begins_.begin()) - 1;
}

std::string_view Lines::Text(size_t line) const
{
    std::string_view text = text_.substr(begins_[line], Next(line) - begins_[line]);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
        text.remove_suffix(1);
    }
    return text;
}

std::string LineEndOf(std::string_view text)
{
    const size_t at = text.find_first_of("\r\n");
    return at == text.npos || text.substr(at, 2) == "\r\n" ? "\r\n" : std::string(1, text[at]);
}

std::string WithLineEnds(std::string_view text, std::string_view lineEnd)
{
    std::string result;
    result.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r' || text[i] == '\n') {
            result += lineEnd;
            i += text.substr(i, 2) == "\r\n" ? 1 : 0;
        } else {
            result += text[i];
        }
    }
    return result;
}

const Symbol* FunctionAt(const FileSymbols& file, size_t position)
{
    const Symbol* found = nullptr;
    for (const Symbol& symbol : file.symbols) {
        if (symbol.kind == Symbol::Kind::Function && symbol.begin <= position && position <= symbol.end &&
            (!found || symbol.end - symbol.begin < found->end - found->begin)) {
            found = &symbol;
        }
    }
    return found;
}

void AddOverrides(const symbols::Snapshot& snapshot, const symbols::Unsaved& unsaved, symbols::Subject& subject,
                  const ReadText& read)
{
    if (subject.local || !subject.member || subject.kind != Symbol::Kind::Function) {
        return;
    }
    struct Method {
        const FileSymbols* file;
        const Symbol* symbol;
        std::string owner;
    };
    std::vector<Method> methods; // all with this name
    std::unordered_set<std::wstring> changed;
    const auto add = [&](const FileSymbols& file, const Symbol& symbol) {
        if (symbol.kind == Symbol::Kind::Function && symbol.name == subject.word && !symbol.scope.empty()) {
            methods.push_back({&file, &symbol, std::string(LastPart(symbol.scope))});
        }
    };
    for (const auto& file : unsaved) {
        changed.insert(symbols::KeyOf(file->path));
        for (const Symbol& symbol : file->symbols) {
            add(*file, symbol);
        }
    }
    for (const symbols::Snapshot::Entry& entry : snapshot.Find(subject.word)) {
        if (!changed.contains(symbols::KeyOf(entry.file->path))) {
            add(*entry.file, *entry.symbol);
        }
    }
    const auto own = std::ranges::find_if(methods, [&subject](const Method& method) {
        return subject.keys.contains(KeyOf(*method.file, *method.symbol));
    });
    if (own == methods.end()) {
        return;
    }
    const std::string_view parameters = own->symbol->parameters;
    const std::string owner = own->owner; // removing others ends the iterator
    Classes classes(snapshot, unsaved);
    std::erase_if(methods, [&](const Method& method) { return method.symbol->parameters != parameters; });

    // The bases that declare it, and then everything below them
    std::unordered_set<std::string> roots{owner};
    for (const Method& method : methods) {
        if (classes.WithBases(owner).contains(method.owner)) {
            roots.insert(method.owner);
        }
    }
    std::erase_if(methods, [&](const Method& method) {
        return std::ranges::none_of(classes.WithBases(method.owner),
                                    [&roots](const std::string& base) { return roots.contains(base); });
    });
    const bool isVirtual = std::ranges::any_of(methods, [&read](const Method& method) {
        const std::optional<std::string> text = read(method.file->path);
        return text && method.symbol->at < text->size() && SaysVirtual(symbols::CodeOnly(*text), method.symbol->at);
    });
    if (!isVirtual) { // then the others only have the same name
        return;
    }
    for (const Method& method : methods) {
        if (subject.keys.insert(KeyOf(*method.file, *method.symbol)).second &&
            std::ranges::find(subject.files, method.file->path) == subject.files.end()) {
            subject.files.push_back(method.file->path);
        }
    }
}

std::optional<fs::path> FileBelow(const symbols::Subject& subject, const std::vector<fs::path>& folders)
{
    for (const fs::path& file : subject.files) {
        const std::wstring key = symbols::KeyOf(file);
        if (std::ranges::any_of(folders, [&key](const fs::path& folder) {
                return key.starts_with(symbols::KeyOf(folder) + L'\\');
            })) {
            return file;
        }
    }
    return std::nullopt;
}

std::wstring RenameWarning(const symbols::Snapshot& snapshot, const symbols::Subject& subject, const std::string& name,
                           const ReadText& read)
{
    const std::wstring wide = FromUtf8(name);
    if (subject.local) {
        const std::optional<std::string> text = read(subject.files.front());
        const auto file = text ? symbols::Parse(subject.files.front(), *text) : nullptr;
        const Symbol* function = file ? FunctionAt(*file, *subject.local) : nullptr;
        if (function) {
            const std::string code = symbols::CodeOnly(*text);
            const auto tokens = cpp::Tokens(std::string_view(code).substr(function->begin, function->end - function->begin));
            if (std::ranges::any_of(tokens, [&name](const cpp::Token& token) { return token.text == name; })) {
                return wide + L" is used in this function already.";
            }
        }
        return {};
    }
    std::unordered_set<std::string_view> scopes;
    for (const fs::path& path : subject.files) {
        if (const symbols::Snapshot::File* file = snapshot.FindFile(path)) {
            for (const Symbol& symbol : file->symbols->symbols) {
                if (subject.keys.contains(KeyOf(*file->symbols, symbol))) {
                    scopes.insert(symbol.scope);
                }
            }
        }
    }
    for (const symbols::Snapshot::Entry& entry : snapshot.Find(name)) {
        if (scopes.contains(entry.symbol->scope)) {
            return L"There is already " + FromUtf8(entry.symbol->Label()) + L" in " +
                   entry.file->path.filename().wstring() + L".";
        }
    }
    return {};
}

std::vector<FileChange> Rename(const symbols::Subject& subject, const std::string& name,
                               const std::vector<ReferenceSearch::File>& files, const ReadText& read)
{
    std::vector<FileChange> changes;
    for (const ReferenceSearch::File& file : files) {
        if (file.references.empty()) {
            continue;
        }
        std::optional<std::string> text = read(file.path);
        if (!text) {
            throw L"Cannot read " + file.path.wstring() + L".";
        }
        std::string after;
        size_t done = 0;
        for (const symbols::Reference& reference : file.references) { // in the order of the text
            if (reference.at < done || text->compare(std::min(reference.at, text->size()), subject.word.size(), subject.word) != 0) {
                throw file.path.filename().wstring() + L" has changed in the meantime.";
            }
            after.append(*text, done, reference.at - done);
            after += name;
            done = reference.at + subject.word.size();
        }
        after.append(*text, done);
        changes.push_back({file.path, std::move(*text), std::move(after)});
    }
    return changes;
}

std::vector<PreviewLine> Preview(const std::vector<FileChange>& changes)
{
    using Kind = PreviewLine::Kind;
    std::vector<PreviewLine> preview;
    for (const FileChange& change : changes) {
        const Lines before(change.before);
        const Lines after(change.after);
        preview.push_back({Kind::File, ToUtf8(change.path.filename().native())});
        size_t shown = 0; // up to here, in the new text
        const std::vector<LineChange> parts = CompareLines(change.before, change.after);
        for (size_t i = 0; i < parts.size(); ++i) {
            const LineChange& part = parts[i];
            const size_t first = std::max(part.after > kAround ? part.after - kAround : 0, shown);
            if (first > shown) {
                preview.push_back({Kind::Gap, {}});
            }
            for (size_t line = first; line < part.after; ++line) {
                preview.push_back({Kind::Same, std::string(after.Text(line))});
            }
            for (size_t line = 0; line < part.beforeCount; ++line) {
                preview.push_back({Kind::Removed, std::string(before.Text(part.before + line))});
            }
            for (size_t line = 0; line < part.afterCount; ++line) {
                preview.push_back({Kind::Added, std::string(after.Text(part.after + line))});
            }
            shown = part.after + part.afterCount;
            const size_t limit = i + 1 < parts.size() ? parts[i + 1].after : after.Count();
            for (const size_t end = std::min(shown + kAround, limit); shown < end; ++shown) {
                preview.push_back({Kind::Same, std::string(after.Text(shown))});
            }
        }
    }
    return preview;
}

} // namespace refactoring
