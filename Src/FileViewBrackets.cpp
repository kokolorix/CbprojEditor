// The closing brackets and quotes that come by themselves while typing.

#include "FileView.h"

#include <SciLexer.h>

#include <algorithm>
#include <initializer_list>
#include <string>
#include <string_view>

#include "CppText.h"

namespace {

enum class Part { Code, Directive, Comment, String, Other };

/// What a style of the lexer stands for. Strings over several lines are Other: nothing is closed there.
Part PartOf(Language language, sptr_t style)
{
    const auto in = [style](std::initializer_list<int> styles) { return std::ranges::find(styles, style) != styles.end(); };
    switch (language) {
    case Language::Cpp:
        return in({SCE_C_STRING, SCE_C_CHARACTER, SCE_C_STRINGEOL, SCE_C_USERLITERAL, SCE_C_ESCAPESEQUENCE}) ? Part::String
               : in({SCE_C_PREPROCESSOR})                                                                    ? Part::Directive
               : in({SCE_C_COMMENT, SCE_C_COMMENTLINE, SCE_C_COMMENTDOC, SCE_C_COMMENTLINEDOC, SCE_C_COMMENTDOCKEYWORD,
                     SCE_C_COMMENTDOCKEYWORDERROR, SCE_C_PREPROCESSORCOMMENT, SCE_C_PREPROCESSORCOMMENTDOC, SCE_C_TASKMARKER})
                   ? Part::Comment
               : in({SCE_C_STRINGRAW, SCE_C_VERBATIM, SCE_C_TRIPLEVERBATIM, SCE_C_HASHQUOTEDSTRING, SCE_C_REGEX}) ? Part::Other
                                                                                                                  : Part::Code;
    case Language::Pascal: // directives are comments there
        return in({SCE_PAS_STRING, SCE_PAS_STRINGEOL, SCE_PAS_CHARACTER}) ? Part::String
               : in({SCE_PAS_COMMENT, SCE_PAS_COMMENT2, SCE_PAS_COMMENTLINE, SCE_PAS_PREPROCESSOR, SCE_PAS_PREPROCESSOR2})
                   ? Part::Comment
               : in({SCE_PAS_MULTILINESTRING}) ? Part::Other
                                               : Part::Code;
    case Language::PowerShell:
        return in({SCE_POWERSHELL_STRING, SCE_POWERSHELL_CHARACTER}) ? Part::String
               : in({SCE_POWERSHELL_COMMENT, SCE_POWERSHELL_COMMENTSTREAM, SCE_POWERSHELL_COMMENTDOCKEYWORD}) ? Part::Comment
               : in({SCE_POWERSHELL_HERE_STRING, SCE_POWERSHELL_HERE_CHARACTER})                              ? Part::Other
                                                                                                              : Part::Code;
    default:
        return Part::Other;
    }
}

/// What closes the character; 0 if nothing does.
char CloserOf(Language language, char open)
{
    switch (open) {
    case '(':
        return ')';
    case '[':
        return ']';
    case '{': // begins a comment in Pascal
        return language == Language::Pascal ? '\0' : '}';
    case '"':
        return language == Language::Pascal ? '\0' : '"';
    case '\'':
        return '\'';
    default:
        return '\0';
    }
}

bool IsQuote(char c)
{
    return c == '"' || c == '\'';
}

/// Within a string it takes the meaning of the next character; 0 if the language has none.
char EscapeOf(Language language)
{
    return language == Language::Cpp ? '\\' : language == Language::PowerShell ? '`' : '\0';
}

bool IsBlank(std::string_view text)
{
    return text.find_first_not_of(" \t\r\n") == std::string_view::npos;
}

} // namespace

void FileView::SetCloseBrackets(bool close)
{
    closeBrackets_ = close;
    if (!close) {
        pairs_.clear();
    }
}

bool FileView::CanClose() const
{
    return closeBrackets_ && HasText() && !sci_(SCI_GETREADONLY) && !sci_(SCI_GETOVERTYPE) && sci_(SCI_GETSELECTIONS) == 1 &&
           sci_(SCI_GETSELECTIONEMPTY) &&
           (language_ == Language::Cpp || language_ == Language::Pascal || language_ == Language::PowerShell);
}

/// Whether the bracket or the quote that was just typed needs one that closes it.
bool FileView::NeedsCloser(sptr_t typed) const
{
    const auto at    = [this](sptr_t position) { return static_cast<char>(sci_(SCI_GETCHARAT, static_cast<uptr_t>(position))); };
    const char open  = at(typed);
    const char close = CloserOf(language_, open);
    // Not before a word that is there already, which may be what belongs into the brackets.
    if (const char next = at(typed + 1); close == '\0' || std::string_view("\0 \t\r\n)]};,:", 11).find(next) == std::string_view::npos) {
        return false;
    }
    const sptr_t line  = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(typed));
    const sptr_t begin = sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line));
    const sptr_t end   = sci_(SCI_GETLINEENDPOSITION, static_cast<uptr_t>(line));
    if (const sptr_t styled = sci_(SCI_GETENDSTYLED); styled < end) {
        // From the start of a line, as Scintilla does it: within a token the lexers fail.
        const sptr_t from = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(styled));
        sci_(SCI_COLOURISE, static_cast<uptr_t>(sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(from))), end);
    }
    const auto part = [this](sptr_t position) { return PartOf(language_, sci_(SCI_GETSTYLEINDEXAT, static_cast<uptr_t>(position))); };
    const Part here = part(typed);
    if (here == Part::Comment || here == Part::Other || (!IsQuote(open) && here == Part::String)) {
        return false;
    }

    char quote = '\0'; // of the string that the place is in
    for (sptr_t i = begin; i < typed; ++i) {
        if (const Part p = part(i); p != Part::String && p != Part::Directive) {
            quote = '\0';
        } else if (const char c = at(i); quote == '\0') {
            quote = IsQuote(c) ? c : '\0';
        } else if (c == EscapeOf(language_) && c != '\0') {
            ++i;
        } else if (c == quote) {
            quote = '\0';
        }
    }
    if (quote != '\0') {
        return false;
    }

    if (IsQuote(open)) {
        const char before = typed > begin ? at(typed - 1) : ' ';
        if (before == open || (before == '@' && language_ == Language::PowerShell)) { // "" in Pascal, and a string of several lines
            return false;
        }
        sptr_t word = typed;
        while (word > begin && cpp::IsWord(at(word - 1))) {
            --word;
        }
        const std::string prefix = TextOf(word, typed); // not that of a raw string, which ends with a bracket as well
        return prefix.empty() ||
               (language_ == Language::Cpp && (prefix == "L" || prefix == "u" || prefix == "U" || prefix == "u8"));
    }

    // The line may have the closing one already, which was alone until now.
    int depth = 0;
    for (sptr_t i = begin; i < end; ++i) {
        if (const Part p = part(i); p != Part::Code && p != Part::Directive) {
            continue;
        }
        if (const char c = at(i); c == open) {
            ++depth;
        } else if (c == close && depth > 0) {
            --depth;
        }
    }
    return depth > 0;
}

/// A character was typed: what closes it goes behind the caret.
void FileView::CloseTyped(int character)
{
    if (character <= ' ' || character >= 0x7F || !CanClose()) {
        return;
    }
    const sptr_t caret = sci_(SCI_GETCURRENTPOS);
    const char open    = static_cast<char>(character);
    if (caret == 0 || sci_(SCI_GETCHARAT, static_cast<uptr_t>(caret - 1)) != open || !NeedsCloser(caret - 1)) {
        return;
    }
    // The code from Claude has the closing one as well.
    if (continuation_ && continuation_->at == caret - 1 && continuation_->code.starts_with(open)) {
        return;
    }
    const char close[2]{CloserOf(language_, open), '\0'};
    sci_(SCI_INSERTTEXT, static_cast<uptr_t>(caret), close); // the caret stays before it
    pairs_.push_back({caret - 1, caret});
}

/// Instead of a second closing character the caret goes behind the one that came by itself. Returns whether it did.
bool FileView::SkipCloser(WPARAM character)
{
    if (pairs_.empty() || character >= 0x7F || !CanClose()) {
        return false;
    }
    const sptr_t caret = sci_(SCI_GETCURRENTPOS);
    const auto [open, close] = pairs_.back();
    const char c = static_cast<char>(character);
    if (caret <= open || caret > close || sci_(SCI_GETCHARAT, static_cast<uptr_t>(close)) != c) {
        return false;
    }
    if (IsQuote(c)) {
        int escapes = 0;
        while (caret - 1 - escapes > open && EscapeOf(language_) != '\0' &&
               sci_(SCI_GETCHARAT, static_cast<uptr_t>(caret - 1 - escapes)) == EscapeOf(language_)) {
            ++escapes;
        }
        if (caret != close || escapes % 2 != 0) {
            return false;
        }
    } else if (!IsBlank(TextOf(caret, close))) {
        return false;
    }
    sptr_t after = close + 1;
    const sptr_t line = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(caret));
    const sptr_t last = sci_(SCI_LINEFROMPOSITION, static_cast<uptr_t>(close));
    if (line != last) {
        const sptr_t begin = sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line));
        const sptr_t until = sci_(SCI_POSITIONFROMLINE, static_cast<uptr_t>(last));
        if (IsBlank(TextOf(begin, caret))) { // the empty line where the next statement would have been
            sci_(SCI_DELETERANGE, static_cast<uptr_t>(begin), until - begin);
            after -= until - begin;
        }
    }
    std::erase_if(pairs_, [after](const Pair& pair) { return pair.close == after - 1; });
    sci_(SCI_SETEMPTYSELECTION, static_cast<uptr_t>(after));
    sci_(SCI_CHOOSECARETX);
    sci_(SCI_SCROLLCARET);
    OnCharacter(c);
    return true;
}

/// Backspace between the two takes both away. Returns whether it did.
bool FileView::DeletePair()
{
    if (pairs_.empty() || !CanClose()) {
        return false;
    }
    const sptr_t caret = sci_(SCI_GETCURRENTPOS);
    const auto [open, close] = pairs_.back();
    if (caret != close || caret != open + 1) {
        return false;
    }
    sci_(SCI_DELETERANGE, static_cast<uptr_t>(open), 2);
    return true;
}

/// Enter between two braces: the closing one gets a line of its own, and the caret one between them.
///
/// @param indent  Of the line with the opening one.
/// @return Whether it did; then the indentation is there as well.
bool FileView::SplitBraces(const std::string& indent)
{
    if (pairs_.empty() || !CanClose()) {
        return false;
    }
    const sptr_t caret = sci_(SCI_GETCURRENTPOS);
    const auto [open, close] = pairs_.back();
    if (caret != close || sci_(SCI_GETCHARAT, static_cast<uptr_t>(close)) != '}' || !IsBlank(TextOf(open + 1, caret))) {
        return false;
    }
    const std::string inner = indent + (sci_(SCI_GETUSETABS) ? "\t" : std::string(static_cast<size_t>(sci_(SCI_GETTABWIDTH)), ' '));
    const sptr_t mode     = sci_(SCI_GETEOLMODE);
    const std::string text = inner + (mode == SC_EOL_LF ? "\n" : mode == SC_EOL_CR ? "\r" : "\r\n") + indent;
    sci_(SCI_INSERTTEXT, static_cast<uptr_t>(caret), text.c_str()); // at once, for fewer steps to undo
    sci_(SCI_SETEMPTYSELECTION, static_cast<uptr_t>(caret) + inner.size());
    sci_(SCI_CHOOSECARETX);
    sci_(SCI_SCROLLCARET);
    return true;
}

/// The text has changed, and the pairs move along.
void FileView::MovePairs(const SCNotification& change)
{
    const sptr_t at     = change.position;
    const sptr_t length = change.length;
    if (change.modificationType & SC_MOD_INSERTTEXT) {
        for (Pair& pair : pairs_) {
            pair.open += pair.open >= at ? length : 0;
            pair.close += pair.close >= at ? length : 0;
        }
        return;
    }
    const auto gone = [at, length](sptr_t position) { return position >= at && position < at + length; };
    std::erase_if(pairs_, [&gone](const Pair& pair) { return gone(pair.open) || gone(pair.close); });
    for (Pair& pair : pairs_) {
        pair.open -= pair.open >= at ? length : 0;
        pair.close -= pair.close >= at ? length : 0;
    }
}

/// Once the caret is no longer between the two, they are text like any other.
void FileView::ForgetPairs()
{
    if (pairs_.empty()) {
        return;
    }
    const sptr_t caret = sci_(SCI_GETCURRENTPOS);
    std::erase_if(pairs_, [caret](const Pair& pair) { return caret <= pair.open || caret > pair.close; });
}
