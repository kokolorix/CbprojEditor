#include "DfmEdit.h"

#include <algorithm>
#include <functional>
#include <utility>

#include "Project.h"
#include "TextFile.h"

namespace dfm {
namespace {

constexpr size_t kLineLength = 64; // characters of a string on one line, as in the RTL
constexpr std::string_view kStep = "  ";

/// That of the line before the place, or the first one after it.
std::string LineEnd(std::string_view text, size_t at)
{
    size_t end = at == 0 ? std::string_view::npos : text.rfind('\n', at - 1);
    if (end == std::string_view::npos) {
        end = text.find('\n', at);
    }
    return end == std::string_view::npos || (end > 0 && text[end - 1] == '\r') ? "\r\n" : "\n";
}

/// The spaces at the start of the line with the place.
std::string IndentOf(std::string_view text, size_t at)
{
    const size_t line = at == 0 ? 0 : text.rfind('\n', at - 1) + 1; // npos + 1 is 0
    const size_t end  = std::min(text.find_first_not_of(" \t", line), text.size());
    return std::string(text.substr(line, end - line));
}

bool Below(std::wstring_view name, std::wstring_view prefix)
{
    return prefix.ends_with(L'.') ? name.size() > prefix.size() && EqualNoCase(name.substr(0, prefix.size()), prefix)
                                  : EqualNoCase(name, prefix);
}

} // namespace

std::string FormatString(std::wstring_view value, std::string_view indent, std::string_view lineEnd)
{
    if (value.empty()) {
        return "''";
    }
    const std::string newLine = std::string(lineEnd) + std::string(indent) + std::string(kStep);
    std::string result = value.size() > kLineLength ? newLine : "";
    const auto plain = [](wchar_t c) { return c >= L' ' && c != L'\'' && c <= 127; };
    size_t start = 0; // of the line
    for (size_t i = 0; i < value.size();) {
        if (plain(value[i])) {
            result += '\'';
            do {
                result += static_cast<char>(value[i++]);
            } while (i < value.size() && plain(value[i]) && i - start < kLineLength);
            result += '\'';
        } else {
            result += '#' + std::to_string(static_cast<unsigned>(value[i++]));
        }
        if (i - start >= kLineLength && i < value.size()) {
            result += " +" + newLine;
            start = i;
        }
    }
    return result;
}

std::string FormatStrings(const std::vector<std::wstring>& lines, std::string_view indent, std::string_view lineEnd)
{
    const std::string inner = std::string(indent) + std::string(kStep);
    std::string result = "(";
    for (const std::wstring& line : lines) {
        result += std::string(lineEnd) + inner + FormatString(line, inner, lineEnd);
    }
    return result + ")";
}

MakeValue Text(std::string value)
{
    return [value = std::move(value)](std::string_view, std::string_view) { return value; };
}

MakeValue Quoted(std::wstring value)
{
    return [value = std::move(value)](std::string_view indent, std::string_view lineEnd) {
        return FormatString(value, indent, lineEnd);
    };
}

MakeValue Lines(std::vector<std::wstring> lines)
{
    return [lines = std::move(lines)](std::string_view indent, std::string_view lineEnd) {
        return FormatStrings(lines, indent, lineEnd);
    };
}

std::string SetProperty(const std::string& text, const Owner& owner, std::wstring_view name, const MakeValue& value,
                        const Order& order)
{
    if (const Property* present = owner.Find(name)) {
        const Span& span = present->value.span;
        const std::string made = value(IndentOf(text, present->nameSpan.begin), LineEnd(text, span.begin));
        size_t begin = span.begin;
        if (text[begin - 1] == '\n' || text[begin - 1] == ' ' || text[begin - 1] == '\t') { // a long string has its own lines
            begin = text.find('=', present->nameSpan.end) + 1;
        }
        return text.substr(0, begin) + " " + made + text.substr(span.end);
    }
    const std::optional<int> place = order ? order(name) : std::nullopt;
    // Before the first one that comes later; if there is none, after the last one that comes earlier.
    size_t before = owner.properties.size();
    if (place) {
        size_t after = 0;
        for (size_t i = 0; i < owner.properties.size(); ++i) {
            const std::optional<int> other = order(owner.properties[i].name);
            if (other && *other > *place) {
                before = i;
                break;
            }
            if (other) {
                after = i + 1;
            }
        }
        before = before == owner.properties.size() ? after : before;
    }
    const size_t at = before == 0 ? owner.headerEnd : owner.properties[before - 1].value.span.end;
    const std::string lineEnd = LineEnd(text, at);
    const std::string indent  = owner.properties.empty() ? IndentOf(text, owner.span.begin) + std::string(kStep)
                                                         : IndentOf(text, owner.properties.front().nameSpan.begin);
    return text.substr(0, at) + lineEnd + indent + ToUtf8(name) + " = " + value(indent, lineEnd) + text.substr(at);
}

namespace {

/// With the lines if nothing else is on them.
Span WithLines(std::string_view text, Span span)
{
    const size_t line = span.begin == 0 ? 0 : text.find_last_not_of(" \t", span.begin - 1) + 1;
    const size_t rest = std::min(text.find_first_not_of(" \t", span.end), text.size());
    if ((line == 0 || text[line - 1] == '\n') && (rest == text.size() || text[rest] == '\r' || text[rest] == '\n')) {
        span = {line, rest};
        span.end += span.end < text.size() && text[span.end] == '\r';
        span.end += span.end < text.size() && text[span.end] == '\n';
    }
    return span;
}

/// Collects the places of the properties that name a method. Returns whether nothing is left of the owner.
bool FindMethods(const Owner& owner, const std::vector<std::wstring>& methods, std::vector<Span>& spans)
{
    size_t gone = 0;
    for (const Property& property : owner.properties) {
        const Value& value = property.value;
        if (value.kind == Value::Kind::Name &&
            std::ranges::any_of(methods, [&value](const std::wstring& method) { return EqualNoCase(value.text, method); })) {
            spans.push_back({property.nameSpan.begin, value.span.end});
            ++gone;
        }
        for (const Item& item : value.items) {
            FindMethods(item, methods, spans);
        }
    }
    return gone == owner.properties.size();
}

/// Likewise with the components in it. Returns whether something was found and nothing is left.
bool FindMethodsBelow(const Object& object, const std::vector<std::wstring>& methods, std::vector<Span>& spans)
{
    const size_t before = spans.size();
    bool empty = FindMethods(object, methods, spans);
    for (const auto& child : object.children) {
        const size_t first = spans.size();
        if (FindMethodsBelow(*child, methods, spans) && child->kind == Object::Kind::Inherited && !child->index) {
            spans.resize(first);
            spans.push_back(child->span);
        } else {
            empty = false;
        }
    }
    return empty && spans.size() > before;
}

} // namespace

std::string RemoveMethods(const std::string& text, const Object& root, const std::vector<std::string>& methods)
{
    std::vector<std::wstring> names;
    for (const std::string& method : methods) {
        names.push_back(FromUtf8(method));
    }
    std::vector<Span> spans;
    FindMethodsBelow(root, names, spans);
    std::ranges::sort(spans, std::greater(), &Span::begin);
    std::string result = text;
    for (const Span& span : spans) {
        const Span lines = WithLines(text, span);
        result.erase(lines.begin, lines.end - lines.begin);
    }
    return result;
}

std::string RemoveProperty(const std::string& text, const Owner& owner, std::wstring_view name)
{
    std::string result = text;
    for (auto property = owner.properties.rbegin(); property != owner.properties.rend(); ++property) {
        if (!Below(property->name, name)) {
            continue;
        }
        const Span lines = WithLines(text, {property->nameSpan.begin, property->value.span.end});
        result.erase(lines.begin, lines.end - lines.begin);
    }
    return result;
}

std::string AddInherited(const std::string& text, const Object& parent, const Object* before,
                         const std::vector<std::pair<std::wstring, std::wstring>>& components)
{
    // Behind what is in front of it.
    size_t at = parent.properties.empty() ? parent.headerEnd : parent.properties.back().value.span.end;
    for (const std::unique_ptr<Object>& child : parent.children) {
        if (child.get() == before) {
            break;
        }
        at = child->span.end;
    }
    const std::string lineEnd = LineEnd(text, at);
    std::string indent = IndentOf(text, parent.span.begin);
    std::string added;
    std::string ends;
    for (const auto& [name, className] : components) {
        indent += kStep;
        added += lineEnd + indent + "inherited " + ToUtf8(name) + ": " + ToUtf8(className);
        ends = lineEnd + indent + "end" + ends;
    }
    return text.substr(0, at) + added + ends + text.substr(at);
}

} // namespace dfm
