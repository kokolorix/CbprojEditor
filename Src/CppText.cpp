#include "CppText.h"

#include <algorithm>

#include "TextFile.h"
#include "Xml.h"

namespace cpp {
namespace {

bool IsDigit(char c)
{
    return c >= '0' && c <= '9';
}

} // namespace

bool IsWord(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || IsDigit(c) || c == '_' ||
           static_cast<unsigned char>(c) >= 0x80;
}

void ForEachPart(std::string_view text, const std::function<void(Part, std::string_view)>& take)
{
    size_t start = 0;
    size_t at = 0;
    Part part = Part::Code;
    bool lineStart = true;
    const auto flush = [&](size_t end) {
        if (end > start) {
            take(part, text.substr(start, end - start));
        }
        start = end;
    };
    const auto pass = [&](Part other, size_t end) {
        const Part before = part;
        flush(at);
        part = other;
        at = std::min(end, text.size());
        flush(at);
        part = before;
    };
    while (at < text.size()) {
        const char c = text[at];
        const std::string_view rest = text.substr(at);
        if (rest.starts_with("//")) {
            size_t end = at;
            do { // a backslash at the end continues it
                end = text.find('\n', end + 1);
            } while (end != std::string_view::npos &&
                     (text[end - 1] == '\\' || (text[end - 1] == '\r' && text[end - 2] == '\\')));
            pass(Part::Comment, end);
        } else if (rest.starts_with("/*")) {
            const size_t end = text.find("*/", at + 2);
            pass(Part::Comment, end == std::string_view::npos ? end : end + 2);
        } else if (c == '\n') {
            const bool continued = at > 0 && (text[at - 1] == '\\' || (at > 1 && text[at - 1] == '\r' && text[at - 2] == '\\'));
            ++at;
            if (part == Part::Directive && !continued) {
                flush(at);
                part = Part::Code;
            }
            lineStart = true;
        } else if (c == '#' && lineStart && part == Part::Code) {
            flush(at);
            part = Part::Directive;
            ++at;
        } else if (part == Part::Directive) {
            // An apostrophe in #error is no character.
            const size_t end = c == '"' ? text.find_first_of("\"\n", at + 1) : at;
            at = end == std::string_view::npos ? text.size() : text[end] == '\n' ? end : end + 1;
        } else if (c == '"' && at > 0 && text[at - 1] == 'R' &&
                   (at < 2 || !IsWord(text[at - 2]) || std::string_view("uUL8").find(text[at - 2]) != std::string_view::npos)) {
            const size_t open = text.find('(', at);
            const std::string close = open == std::string_view::npos
                                          ? std::string()
                                          : ")" + std::string(text.substr(at + 1, open - at - 1)) + "\"";
            const size_t end = close.empty() ? close.npos : text.find(close, open);
            pass(Part::String, end == std::string_view::npos ? end : end + close.size());
        } else if (c == '"' || (c == '\'' && !(at > 0 && IsDigit(text[at - 1])))) {
            size_t end = at + 1;
            while (end < text.size() && text[end] != c && text[end] != '\n') {
                end += text[end] == '\\' ? 2 : 1;
            }
            pass(Part::String, end + 1);
            lineStart = false;
        } else {
            lineStart = lineStart && (c == ' ' || c == '\t' || c == '\r');
            ++at;
        }
    }
    flush(at);
}

std::string Masked(std::string_view text)
{
    std::string code;
    code.reserve(text.size());
    ForEachPart(text, [&code](Part part, std::string_view piece) {
        if (part == Part::Code) {
            code += piece;
            return;
        }
        for (const char c : piece) {
            code += c == '\n' || c == '\r' ? c : ' ';
        }
    });
    return code;
}

std::vector<Token> Tokens(std::string_view code)
{
    std::vector<Token> tokens;
    for (size_t at = 0; at < code.size();) {
        if (static_cast<unsigned char>(code[at]) <= ' ') {
            ++at;
            continue;
        }
        size_t end = at;
        while (end < code.size() && IsWord(code[end])) {
            ++end;
        }
        if (end == at) {
            const std::string_view two = code.substr(at, 2);
            end += two == "::" || two == "->" ? 2 : 1;
        }
        tokens.push_back({code.substr(at, end - at), at});
        at = end;
    }
    return tokens;
}

UINT CodePageOf(std::string_view bytes)
{
    const bool ascii = std::ranges::none_of(bytes, [](char c) { return static_cast<unsigned char>(c) >= 0x80; });
    return !ascii && IsUtf8(bytes) ? CP_UTF8 : GetACP();
}

std::string Encode(const std::wstring& text, UINT codePage)
{
    if (codePage == CP_UTF8) {
        return ToUtf8(text);
    }
    const int length = static_cast<int>(text.size());
    BOOL lost = FALSE;
    std::string result(static_cast<size_t>(WideCharToMultiByte(codePage, WC_NO_BEST_FIT_CHARS, text.data(), length,
                                                               nullptr, 0, nullptr, &lost)),
                       '\0');
    if (lost) {
        throw xml::Error(L"\"" + text + L"\" has characters that the encoding of the source files does not have.");
    }
    WideCharToMultiByte(codePage, 0, text.data(), length, result.data(), static_cast<int>(result.size()), nullptr,
                        nullptr);
    return result;
}

std::wstring Decode(std::string_view text, UINT codePage)
{
    const int length = static_cast<int>(text.size());
    std::wstring result(static_cast<size_t>(MultiByteToWideChar(codePage, 0, text.data(), length, nullptr, 0)), L'\0');
    MultiByteToWideChar(codePage, 0, text.data(), length, result.data(), static_cast<int>(result.size()));
    return result;
}

void CheckEditable(const std::filesystem::path& file, std::string_view bytes)
{
    if (bytes.starts_with("\xFF\xFE") || bytes.starts_with("\xFE\xFF")) {
        throw xml::Error(file.wstring() + L" is in UTF-16, which cannot be changed.");
    }
}

} // namespace cpp
