#include "MsBuild.h"

#include <windows.h>

#include <algorithm>
#include <cwchar>
#include <cwctype>

#include "BdsLib.h"
#include "Project.h"

namespace fs = std::filesystem;

namespace msbuild {
namespace {

constexpr std::wstring_view kSpace = L" \t\r\n";

std::wstring_view Trimmed(std::wstring_view text)
{
    const size_t begin = text.find_first_not_of(kSpace);
    return begin == std::wstring_view::npos ? std::wstring_view()
                                            : text.substr(begin, text.find_last_not_of(kSpace) - begin + 1);
}

/// Replaces "%3B" by the character.
std::wstring Unescape(std::wstring text)
{
    for (size_t at = 0; (at = text.find(L'%', at)) != std::wstring::npos; ++at) {
        if (at + 2 < text.size() && std::iswxdigit(text[at + 1]) && std::iswxdigit(text[at + 2])) {
            const wchar_t code[]{text[at + 1], text[at + 2], L'\0'};
            text.replace(at, 3, 1, static_cast<wchar_t>(std::wcstol(code, nullptr, 16)));
        }
    }
    return text;
}

/// The end of a reference that begins with "$(", which is after its parenthesis, or npos.
size_t EndOfReference(std::wstring_view text, size_t begin)
{
    size_t depth = 0;
    for (size_t i = begin + 1; i < text.size(); ++i) {
        if (text[i] == L'(') {
            ++depth;
        } else if (text[i] == L')' && --depth == 0) {
            return i + 1;
        }
    }
    return std::wstring_view::npos;
}

std::optional<double> Number(const std::wstring& text)
{
    const std::wstring trimmed(Trimmed(text));
    if (trimmed.empty()) {
        return std::nullopt;
    }
    wchar_t* end = nullptr;
    const double value = std::wcstod(trimmed.c_str(), &end);
    return *end == L'\0' ? std::optional(value) : std::nullopt;
}

std::optional<bool> Boolean(std::wstring_view text)
{
    text = Trimmed(text);
    if (text.starts_with(L'!')) {
        const std::optional<bool> value = Boolean(text.substr(1));
        return value ? std::optional(!*value) : std::nullopt;
    }
    for (const wchar_t* yes : {L"true", L"on", L"yes"}) {
        if (EqualNoCase(text, yes)) {
            return true;
        }
    }
    for (const wchar_t* no : {L"false", L"off", L"no"}) {
        if (EqualNoCase(text, no)) {
            return false;
        }
    }
    return std::nullopt;
}

bool Equal(const std::wstring& a, const std::wstring& b)
{
    if (const auto x = Number(a), y = Number(b); x && y) {
        return *x == *y;
    }
    if (const auto x = Boolean(a), y = Boolean(b); x && y) {
        return *x == *y;
    }
    return EqualNoCase(a, b);
}

} // namespace

bool LessNoCase::operator()(std::wstring_view a, std::wstring_view b) const
{
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) ==
           CSTR_LESS_THAN;
}

std::shared_ptr<const xml::Node> Files::Get(const fs::path& file)
{
    std::shared_ptr<Entry> entry;
    {
        const std::lock_guard lock(mutex_);
        std::shared_ptr<Entry>& known = files_[file.native()];
        if (!known) {
            known = std::make_shared<Entry>();
        }
        entry = known;
    }
    std::call_once(entry->once, [&] { // others that want the same file wait, but not those with another one
        try {
            entry->root = std::make_shared<const xml::Node>(xml::Load(file, xml::Space::Keep));
        } catch (const xml::Error&) {
            // As it is missing for all.
        }
    });
    return entry->root;
}

std::wstring Item::Metadata(std::wstring_view name) const
{
    const auto it = metadata.find(name);
    return it != metadata.end() ? it->second : std::wstring();
}

/// Reads a condition such as "'$(A)'!='' And (Exists('b') Or !$(C))".
class Evaluation::Condition {
public:
    Condition(const Evaluation& evaluation, std::wstring_view text) : evaluation_(evaluation), text_(text) {}

    bool Evaluate() { return Or(); }

private:
    void SkipSpace() { at_ = std::min(text_.find_first_not_of(kSpace, at_), text_.size()); }

    bool Take(std::wstring_view token)
    {
        SkipSpace();
        if (!text_.substr(at_).starts_with(token)) {
            return false;
        }
        at_ += token.size();
        return true;
    }

    bool TakeWord(std::wstring_view word)
    {
        SkipSpace();
        const size_t end = at_ + word.size();
        if (!EqualNoCase(text_.substr(at_, word.size()), word) || (end < text_.size() && std::iswalnum(text_[end]))) {
            return false;
        }
        at_ = end;
        return true;
    }

    // Both sides are always read, so that the position is right.
    bool Or()
    {
        bool result = And();
        while (TakeWord(L"or")) {
            result = And() || result;
        }
        return result;
    }

    bool And()
    {
        bool result = Unary();
        while (TakeWord(L"and")) {
            result = Unary() && result;
        }
        return result;
    }

    bool Unary()
    {
        if (Take(L"!")) {
            return !Unary();
        }
        if (Take(L"(")) {
            const bool result = Or();
            Take(L")");
            return result;
        }
        if (TakeWord(L"Exists")) {
            return evaluation_.Exists(Argument());
        }
        if (TakeWord(L"HasTrailingSlash")) {
            const std::wstring path = Argument();
            return path.ends_with(L'\\') || path.ends_with(L'/');
        }
        const std::wstring left = Operand();
        if (Take(L"==")) {
            return Equal(left, Operand());
        }
        if (Take(L"!=")) {
            return !Equal(left, Operand());
        }
        for (const wchar_t* comparison : {L"<=", L">=", L"<", L">"}) {
            if (Take(comparison)) {
                const auto a = Number(left);
                const auto b = Number(Operand());
                const bool orEqual = comparison[1] != L'\0';
                return a && b && ((orEqual && *a == *b) || (comparison[0] == L'<' ? *a < *b : *a > *b));
            }
        }
        return Boolean(left).value_or(false);
    }

    std::wstring Argument()
    {
        Take(L"(");
        std::wstring argument = Operand();
        Take(L")");
        return argument;
    }

    std::wstring Operand()
    {
        SkipSpace();
        const size_t begin = at_;
        size_t end = begin;
        if (begin < text_.size() && text_[begin] == L'\'') {
            end = std::min(text_.find(L'\'', begin + 1), text_.size());
            at_ = std::min(end + 1, text_.size());
            return Unescape(evaluation_.ExpandEscaped(text_.substr(begin + 1, end - begin - 1)));
        }
        if (text_.substr(begin).starts_with(L"$(")) {
            end = std::min(EndOfReference(text_, begin), text_.size());
        } else {
            while (end < text_.size() && (std::iswalnum(text_[end]) || text_[end] == L'.' || text_[end] == L'_')) {
                ++end;
            }
            end = std::max(end, std::min(begin + 1, text_.size())); // whatever it is, go on after it
        }
        at_ = end;
        return Unescape(evaluation_.ExpandEscaped(text_.substr(begin, end - begin)));
    }

    const Evaluation& evaluation_;
    std::wstring_view text_;
    size_t at_ = 0;
};

Evaluation::Evaluation(Files& files, const fs::path& project, Values globals, bool items)
    : project_(project), globals_(std::move(globals))
{
    EvaluateFile(files, project);
    file_ = project;
    if (items) { // they see the last value of each property
        for (const xml::Node* group : itemGroups_) {
            EvaluateItems(*group);
        }
    }
}

std::wstring Evaluation::Lookup(std::wstring_view name) const
{
    if (const auto global = globals_.find(name); global != globals_.end()) {
        return global->second;
    }
    if (const auto property = properties_.find(name); property != properties_.end()) {
        return property->second;
    }
    if (name.size() > 7 && EqualNoCase(name.substr(0, 7), L"MSBuild")) {
        const bool thisFile = name.size() >= 15 && EqualNoCase(name.substr(7, 8), L"ThisFile");
        const fs::path& file = thisFile ? file_ : project_;
        const std::wstring_view part = name.substr(thisFile ? 15 : 7);
        if (EqualNoCase(part, thisFile ? L"Name" : L"ProjectName")) {
            return file.stem().wstring();
        }
        if (EqualNoCase(part, thisFile ? L"" : L"ProjectFile")) {
            return file.filename().wstring();
        }
        if (EqualNoCase(part, thisFile ? L"Extension" : L"ProjectExtension")) {
            return file.extension().wstring();
        }
        if (EqualNoCase(part, thisFile ? L"FullPath" : L"ProjectFullPath")) {
            return file.wstring();
        }
        if (EqualNoCase(part, thisFile ? L"Directory" : L"ProjectDirectory")) {
            return file.parent_path().wstring() + (thisFile ? L"\\" : L"");
        }
    }
    return EnvironmentVariable(std::wstring(name).c_str());
}

std::wstring Evaluation::ExpandEscaped(std::wstring_view text) const
{
    std::wstring result;
    for (size_t position = 0;;) {
        const size_t begin = text.find(L"$(", position);
        const size_t end   = begin == std::wstring_view::npos ? begin : EndOfReference(text, begin);
        if (end == std::wstring_view::npos) {
            result += text.substr(position);
            return result;
        }
        result += text.substr(position, begin - position);
        const std::wstring_view name = Trimmed(text.substr(begin + 2, end - begin - 3));
        if (name.find_first_of(L"[].:(") == std::wstring_view::npos) {
            result += Lookup(name);
        }
        position = end;
    }
}

std::wstring Evaluation::Expand(std::wstring_view text) const
{
    return Unescape(ExpandEscaped(text));
}

std::wstring Evaluation::Property(std::wstring_view name) const
{
    return Unescape(Lookup(name));
}

std::vector<Item> Evaluation::Items(std::wstring_view type) const
{
    std::vector<Item> result;
    std::ranges::copy_if(items_, std::back_inserter(result),
                         [type](const Item& item) { return EqualNoCase(item.type, type); });
    return result;
}

bool Evaluation::Holds(const xml::Node& node) const
{
    const std::wstring_view condition = Trimmed(node.Attribute(L"Condition"));
    return condition.empty() || Condition(*this, condition).Evaluate();
}

bool Evaluation::Exists(const std::wstring& path) const
{
    std::error_code error;
    return !path.empty() && fs::exists(project_.parent_path() / path, error);
}

void Evaluation::EvaluateFile(Files& files, const fs::path& file)
{
    const std::shared_ptr<const xml::Node> root = files.Get(file);
    if (!root || std::ranges::find(imported_, root) != imported_.end()) { // MSBuild imports a file only once
        return;
    }
    imported_.push_back(root);
    const fs::path importing = std::exchange(file_, file);
    EvaluateChildren(files, *root);
    file_ = importing;
}

void Evaluation::EvaluateChildren(Files& files, const xml::Node& parent)
{
    for (const xml::Node& node : parent.children) {
        if (node.name == L"Choose") {
            for (const xml::Node& branch : node.children) {
                if (branch.name == L"Otherwise" || (branch.name == L"When" && Holds(branch))) {
                    EvaluateChildren(files, branch);
                    break;
                }
            }
        } else if (node.name == L"PropertyGroup" && Holds(node)) {
            for (const xml::Node& property : node.children) {
                if (!globals_.contains(property.name) && Holds(property)) {
                    properties_.insert_or_assign(property.name, ExpandEscaped(property.text));
                }
            }
        } else if (node.name == L"ItemGroup") {
            itemGroups_.push_back(&node);
        } else if (node.name == L"ImportGroup" && Holds(node)) {
            EvaluateChildren(files, node);
        } else if (node.name == L"Import" && Holds(node)) {
            const std::wstring path = Expand(node.Attribute(L"Project"));
            if (!path.empty()) {
                EvaluateFile(files, (file_.parent_path() / path).lexically_normal());
            }
        }
    }
}

void Evaluation::EvaluateItems(const xml::Node& group)
{
    if (!Holds(group)) {
        return;
    }
    for (const xml::Node& node : group.children) {
        if (!Holds(node)) {
            continue;
        }
        Item item{node.name, {}, {}};
        for (const xml::Node& metadata : node.children) {
            if (Holds(metadata)) {
                item.metadata.insert_or_assign(metadata.name, Expand(metadata.text));
            }
        }
        for (const std::wstring& include : SplitList(ExpandEscaped(node.Attribute(L"Include")))) {
            item.include = Unescape(include);
            items_.push_back(item);
        }
    }
}

std::vector<std::wstring> SplitList(std::wstring_view text, wchar_t separator)
{
    std::vector<std::wstring> result;
    for (size_t begin = 0; begin < text.size();) {
        const size_t end = std::min(text.find(separator, begin), text.size());
        if (const std::wstring_view entry = Trimmed(text.substr(begin, end - begin)); !entry.empty()) {
            result.emplace_back(entry);
        }
        begin = end + 1;
    }
    return result;
}

} // namespace msbuild
