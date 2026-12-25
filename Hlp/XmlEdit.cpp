#include "XmlEdit.h"

#include <algorithm>
#include <cstdlib>
#include <optional>

#include "TextFile.h"

namespace xml {
namespace {

constexpr std::string_view kCdataBegin = "<![CDATA[";
constexpr std::string_view kCdataEnd   = "]]>";
constexpr std::string_view kSpace      = " \t\r\n";

std::string Escape(std::string_view value)
{
    std::string result;
    for (const char c : value) {
        switch (c) {
        case '&': result += "&amp;"; break;
        case '<': result += "&lt;"; break;
        case '>': result += "&gt;"; break;
        case '"': result += "&quot;"; break; // C++Builder does this in texts as well
        default:  result += c; break;
        }
    }
    return result;
}

/// The line break used from the place on, or before it if there is none.
std::string LineBreak(std::string_view text, size_t from)
{
    size_t at = text.find('\n', from);
    if (at == std::string_view::npos) {
        at = text.rfind('\n');
    }
    if (at == std::string_view::npos) {
        return "\r\n";
    }
    return at > 0 && text[at - 1] == '\r' ? "\r\n" : "\n";
}

std::string WithLineBreaks(std::string_view value, std::string_view lineBreak)
{
    std::string result;
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '\r' || value[i] == '\n') {
            result += lineBreak;
            i += value[i] == '\r' && i + 1 < value.size() && value[i + 1] == '\n';
        } else {
            result += value[i];
        }
    }
    return result;
}

/// The characters before the place on its line if all of them are spaces or tabs.
std::string_view Indent(std::string_view text, size_t at, bool& alone)
{
    const size_t begin = at == 0 ? 0 : text.find_last_not_of(" \t", at - 1) + 1; // npos + 1 is 0
    alone = begin == 0 || text[begin - 1] == '\n';
    return alone ? text.substr(begin, at - begin) : std::string_view();
}

/// One level of indentation: what a line has more than the one above it.
std::string IndentStep(std::string_view text)
{
    size_t previous = 0;
    for (size_t at = text.find('\n'); at != std::string_view::npos; at = text.find('\n', at + 1)) {
        const size_t end = text.find_first_not_of(" \t", at + 1);
        if (end == std::string_view::npos || text[end] != '<') {
            continue;
        }
        const size_t width = end - at - 1;
        if (width > previous) {
            return std::string(text.substr(at + 1 + previous, width - previous));
        }
        previous = width;
    }
    return "    ";
}

struct Layout {
    std::string lineBreak;
    std::string indent; ///< Of the new element.
    std::string step;
};

std::string Render(const NewElement& element, const Layout& layout)
{
    const std::string name = ToUtf8(element.name);
    std::string result = '<' + name;
    for (const auto& [key, value] : element.attributes) {
        result += ' ' + ToUtf8(key) + "=\"" + Escape(ToUtf8(value)) + '"';
    }
    if (!element.children.empty()) {
        Layout inner = layout;
        inner.indent += layout.step;
        result += '>';
        for (const NewElement& child : element.children) {
            result += inner.lineBreak + inner.indent + Render(child, inner);
        }
        return result + layout.lineBreak + layout.indent + "</" + name + '>';
    }
    if (element.text.empty()) {
        return result + "/>";
    }
    std::string value = ToUtf8(element.text);
    if (element.cdata) {
        for (size_t at = value.find(kCdataEnd); at != std::string::npos; at = value.find(kCdataEnd, at)) {
            value.replace(at, kCdataEnd.size(), "]]]]><![CDATA[>"); // its end goes into the next section
            at += std::string_view("]]]]><![CDATA[>").size();
        }
        value = std::string(kCdataBegin) + value + std::string(kCdataEnd);
    } else {
        value = Escape(value);
    }
    return result + '>' + WithLineBreaks(value, layout.lineBreak) + "</" + name + '>';
}

Layout LayoutOf(std::string_view text, const Node& neighbor)
{
    bool alone = false;
    const std::string_view indent = Indent(text, neighbor.extent.begin, alone);
    return {LineBreak(text, neighbor.extent.end), std::string(indent), IndentStep(text)};
}

/// The characters of a text as the file writes them.
struct Raw {
    std::string value; ///< UTF-8, with \n as line break.
    struct Place {
        size_t begin; ///< In the file.
        size_t end;
        bool cdata;
    };
    std::vector<Place> places; ///< For each byte of the value.
};

Raw Decode(std::string_view text, size_t begin, size_t end)
{
    Raw raw;
    bool cdata = false;
    const auto add = [&raw, &cdata](std::string_view value, size_t from, size_t to) {
        for (const char c : value) {
            raw.value += c;
            raw.places.push_back({from, to, cdata});
        }
    };
    for (size_t i = begin; i < end;) {
        const std::string_view rest = text.substr(i, end - i);
        if (cdata && rest.starts_with(kCdataEnd)) {
            cdata = false;
            i += kCdataEnd.size();
        } else if (!cdata && rest.starts_with(kCdataBegin)) {
            cdata = true;
            i += kCdataBegin.size();
        } else if (!cdata && rest.starts_with("<!--")) {
            i = std::min(text.find("-->", i + 4), end - 3) + 3;
        } else if (!cdata && rest.starts_with("<?")) {
            i = std::min(text.find("?>", i), end - 2) + 2;
        } else if (rest.front() == '\r') {
            const size_t length = rest.starts_with("\r\n") ? 2 : 1;
            add("\n", i, i + length);
            i += length;
        } else if (!cdata && rest.front() == '&') {
            const size_t length = std::min(rest.find(';'), rest.size() - 1) + 1;
            const std::string name(rest.substr(1, length - 2));
            std::string value;
            if (name.starts_with('#')) {
                const bool hex = name.size() > 1 && name[1] == 'x';
                const unsigned long code = std::strtoul(name.c_str() + (hex ? 2 : 1), nullptr, hex ? 16 : 10);
                std::wstring wide;
                if (code >= 0x10000) {
                    wide += static_cast<wchar_t>(0xD7C0 + (code >> 10));
                    wide += static_cast<wchar_t>(0xDC00 + (code & 0x3FF));
                } else {
                    wide += static_cast<wchar_t>(code);
                }
                value = ToUtf8(wide);
            } else {
                value = name == "amp" ? "&" : name == "lt" ? "<" : name == "gt" ? ">" : name == "quot" ? "\"" : "'";
            }
            add(value, i, i + length);
            i += length;
        } else {
            add(rest.substr(0, 1), i, i + 1);
            ++i;
        }
    }
    return raw;
}

bool IsContinuation(char c)
{
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

/// The attribute with its quotes: from the space before its name to the closing quote.
struct AttributePlace {
    size_t begin;
    size_t value;
    size_t end; ///< Of the value; the quote is there.
};

std::optional<AttributePlace> FindAttribute(std::string_view text, const Node& node, std::wstring_view attribute)
{
    const std::string wanted = ToUtf8(attribute);
    size_t at = text.find_first_of(" \t\r\n/>", node.extent.begin);
    while (at < node.extent.content) {
        const size_t name = text.find_first_not_of(kSpace, at);
        const size_t nameEnd = text.find_first_of(" \t\r\n=/>", name);
        const size_t quote = text.find_first_of("\"'", nameEnd);
        if (name >= node.extent.content || quote >= node.extent.content) {
            break;
        }
        const size_t end = text.find(text[quote], quote + 1);
        if (text.substr(name, nameEnd - name) == wanted) {
            return AttributePlace{at, quote + 1, end};
        }
        at = end + 1;
    }
    return std::nullopt;
}

} // namespace

std::string Apply(std::string_view text, std::vector<Change> changes)
{
    std::ranges::stable_sort(changes, {}, &Change::begin);
    std::string result;
    size_t at = 0;
    for (const Change& change : changes) {
        if (change.begin < at || change.end < change.begin || change.end > text.size()) {
            throw Error(L"The changes overlap.");
        }
        result += text.substr(at, change.begin - at);
        result += change.text;
        at = change.end;
    }
    result += text.substr(at);
    return result;
}

Change SetText(std::string_view text, const Node& node, std::wstring_view value)
{
    const Extent& extent = node.extent;
    const std::string wanted = WithLineBreaks(ToUtf8(value), "\n");
    const std::string_view tag = text.substr(extent.begin, extent.content - extent.begin);
    const std::string_view name = tag.substr(1, tag.find_first_of(" \t\r\n/>") - 1);
    const std::string lineBreak = LineBreak(text, extent.begin);

    if (extent.contentEnd == extent.end) { // <Name/>
        if (wanted.empty()) {
            return {extent.end, extent.end, {}};
        }
        const size_t slash = extent.content - 2;
        const size_t space = text.find_last_not_of(kSpace, slash - 1) + 1;
        return {space, extent.end,
                '>' + WithLineBreaks(Escape(wanted), lineBreak) + "</" + std::string(name) + '>'};
    }
    if (wanted.empty()) { // as C++Builder writes it
        return {extent.content - 1, extent.end, "/>"};
    }

    const Raw raw = Decode(text, extent.content, extent.contentEnd);
    // The space around the value does not belong to it, see Node::text.
    const size_t first = std::min(raw.value.find_first_not_of(kSpace), raw.value.size());
    const size_t last  = first == raw.value.size() ? first : raw.value.find_last_not_of(kSpace) + 1;
    const std::string_view old = std::string_view(raw.value).substr(first, last - first);
    if (old.empty()) {
        return {extent.content, extent.contentEnd, WithLineBreaks(Escape(wanted), lineBreak)};
    }

    const size_t shorter = std::min(old.size(), wanted.size());
    size_t prefix = 0;
    while (prefix < shorter && old[prefix] == wanted[prefix]) {
        ++prefix;
    }
    while (prefix > 0 && ((prefix < old.size() && IsContinuation(old[prefix])) ||
                          (prefix < wanted.size() && IsContinuation(wanted[prefix])))) {
        --prefix;
    }
    size_t suffix = 0;
    while (suffix < shorter - prefix && old[old.size() - 1 - suffix] == wanted[wanted.size() - 1 - suffix]) {
        ++suffix;
    }
    while (suffix > 0 && (IsContinuation(old[old.size() - suffix]) ||
                          IsContinuation(wanted[wanted.size() - suffix]))) {
        --suffix;
    }

    const std::string_view middle = std::string_view(wanted).substr(prefix, wanted.size() - prefix - suffix);
    const size_t from = first + prefix;
    const size_t to   = last - suffix;
    size_t begin = 0;
    size_t end   = 0;
    bool cdata   = false;
    if (from < to) {
        begin = raw.places[from].begin;
        end   = raw.places[to - 1].end;
        cdata = raw.places[from].cdata;
    } else {
        const Raw::Place& neighbor = raw.places[from > first ? from - 1 : from];
        begin = end = from > first ? neighbor.end : neighbor.begin;
        cdata = neighbor.cdata;
    }
    // A line break within the value is written like those it has already.
    const auto broken = std::ranges::find(raw.value, '\n');
    std::string valueBreak = lineBreak;
    if (broken != raw.value.end()) {
        const Raw::Place& place = raw.places[static_cast<size_t>(broken - raw.value.begin())];
        const std::string_view written = text.substr(place.begin, place.end - place.begin);
        valueBreak = written.starts_with('&') ? lineBreak : std::string(written);
    }

    const std::string_view replaced = text.substr(begin, end - begin);
    const bool mixed = replaced.find('<') != std::string_view::npos && !cdata;
    if (mixed || replaced.find(kCdataEnd) != std::string_view::npos ||
        (cdata && wanted.find(kCdataEnd) != std::string::npos)) {
        return {extent.content, extent.contentEnd, WithLineBreaks(Escape(wanted), valueBreak)};
    }
    return {begin, end, WithLineBreaks(cdata ? std::string(middle) : Escape(middle), valueBreak)};
}

Change Replace(std::string_view text, const Node& node, const NewElement& element)
{
    return {node.extent.begin, node.extent.end, Render(element, LayoutOf(text, node))};
}

Change SetAttribute(std::string_view text, const Node& node, std::wstring_view attribute, std::wstring_view value)
{
    std::string written = Escape(ToUtf8(value));
    const std::optional<AttributePlace> place = FindAttribute(text, node, attribute);
    if (!place) {
        const size_t close = node.extent.content - (text[node.extent.content - 2] == '/' ? 2 : 1);
        const size_t end = text.find_last_not_of(kSpace, close - 1) + 1;
        return {end, end, ' ' + ToUtf8(attribute) + "=\"" + written + '"'};
    }
    if (text[place->end] == '\'') {
        for (size_t at = written.find('\''); at != std::string::npos; at = written.find('\'', at)) {
            written.replace(at, 1, "&apos;");
        }
    }
    return {place->value, place->end, std::move(written)};
}

Change RemoveAttribute(std::string_view text, const Node& node, std::wstring_view attribute)
{
    const std::optional<AttributePlace> place = FindAttribute(text, node, attribute);
    return place ? Change{place->begin, place->end + 1, {}} : Change{node.extent.end, node.extent.end, {}};
}

Change Remove(std::string_view text, const Node& node)
{
    bool alone = false;
    const std::string_view indent = Indent(text, node.extent.begin, alone);
    const size_t next = std::min(text.find_first_not_of(" \t", node.extent.end), text.size());
    const std::string_view rest = text.substr(next);
    const size_t lineBreak = rest.starts_with("\r\n") ? 2 : rest.starts_with('\n') ? 1 : 0;
    if (!alone || lineBreak == 0) {
        return {node.extent.begin, node.extent.end, {}};
    }
    return {node.extent.begin - indent.size(), next + lineBreak, {}};
}

Change InsertAfter(std::string_view text, const Node& neighbor, const NewElement& element)
{
    const Layout layout = LayoutOf(text, neighbor);
    return {neighbor.extent.end, neighbor.extent.end, layout.lineBreak + layout.indent + Render(element, layout)};
}

Change InsertBefore(std::string_view text, const Node& neighbor, const NewElement& element)
{
    const Layout layout = LayoutOf(text, neighbor);
    return {neighbor.extent.begin, neighbor.extent.begin, Render(element, layout) + layout.lineBreak + layout.indent};
}

Change Append(std::string_view text, const Node& parent, const NewElement& element)
{
    if (!parent.children.empty()) {
        return InsertAfter(text, parent.children.back(), element);
    }
    const Layout outer = LayoutOf(text, parent);
    Layout inner = outer;
    inner.indent += outer.step;
    std::string content = inner.lineBreak + inner.indent + Render(element, inner) + outer.lineBreak + outer.indent;
    const Extent& extent = parent.extent;
    if (extent.contentEnd == extent.end) { // <Name/>
        const std::string_view tag = text.substr(extent.begin, extent.content - extent.begin);
        const std::string name(tag.substr(1, tag.find_first_of(" \t\r\n/>") - 1));
        const size_t space = text.find_last_not_of(kSpace, extent.content - 3) + 1;
        return {space, extent.end, '>' + content + "</" + name + '>'};
    }
    // Behind what is there, such as a comment.
    const size_t end = text.find_last_not_of(kSpace, extent.contentEnd - 1) + 1;
    return {std::max(end, extent.content), extent.contentEnd, std::move(content)};
}

} // namespace xml
