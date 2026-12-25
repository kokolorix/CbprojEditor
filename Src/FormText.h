#pragma once

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>

#include "FormModel.h"

/// Pieces of the text of a form, for what puts them together anew.
namespace form {

constexpr std::string_view kStep = "  "; ///< One level.

inline std::string LineEndOf(std::string_view text)
{
    const size_t end = text.find('\n');
    return end == std::string_view::npos || (end > 0 && text[end - 1] == '\r') ? "\r\n" : "\n";
}

inline size_t LineStart(std::string_view text, size_t at)
{
    return at == 0 ? 0 : text.rfind('\n', at - 1) + 1; // npos + 1 is 0
}

inline std::string IndentOf(std::string_view text, size_t at)
{
    const size_t start = LineStart(text, at);
    const size_t end   = std::min(text.find_first_not_of(" \t", start), text.size());
    return std::string(text.substr(start, std::min(end, at) - start));
}

/// Whole lines if nothing else is on them.
inline dfm::Span Lines(std::string_view text, dfm::Span span)
{
    const size_t start = LineStart(text, span.begin);
    const size_t rest  = std::min(text.find_first_not_of(" \t", span.end), text.size());
    if (text.find_first_not_of(" \t", start) != span.begin || (rest < text.size() && text[rest] != '\r' && text[rest] != '\n')) {
        return span;
    }
    const size_t end = text.find('\n', rest);
    return {start, end == std::string_view::npos ? text.size() : end + 1};
}

/// The text of an object or a value with another indentation and other line ends, without the first indentation.
inline std::string Reindent(std::string_view piece, std::string_view from, std::string_view to, std::string_view lineEnd)
{
    std::string result;
    for (size_t at = 0; at <= piece.size();) {
        const size_t end = std::min(piece.find('\n', at), piece.size());
        std::string_view line = piece.substr(at, end - at);
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        if (at > 0) {
            result += lineEnd;
            if (line.starts_with(from)) {
                line.remove_prefix(from.size());
            } else {
                line.remove_prefix(std::min({line.find_first_not_of(" \t"), line.size(), from.size()}));
            }
            result += line.empty() ? "" : to;
        }
        result += line;
        at = end + 1;
    }
    return result;
}

/// Of a component of an ancestor: the text of the file that a layer is from.
inline const std::string& TextOf(const Model& model, const dfm::Object& layer)
{
    const auto contains = [&layer](const dfm::Object& object, const auto& self) -> bool {
        return &object == &layer || std::ranges::any_of(object.children, [&self](const auto& child) { return self(*child, self); });
    };
    for (const std::shared_ptr<Document>& document : model.ancestors) {
        if (contains(*document->root, contains)) {
            return document->file.text;
        }
    }
    return model.document->file.text;
}

} // namespace form
