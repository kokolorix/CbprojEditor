#pragma once

#include <windows.h>

#include <filesystem>

#include <Scintilla.h>

/// Calls one Scintilla window through its direct function, which is faster than SendMessage. The
/// window must belong to the calling thread.
class Sci {
public:
    Sci() = default;
    explicit Sci(HWND hwnd);

    sptr_t operator()(unsigned int message, uptr_t wParam = 0, sptr_t lParam = 0) const
    {
        return function_(pointer_, message, wParam, lParam);
    }
    /// For pointers such as strings; a literal 0 stays a number.
    template <typename T>
    sptr_t operator()(unsigned int message, uptr_t wParam, T* lParam) const
    {
        return (*this)(message, wParam, reinterpret_cast<sptr_t>(lParam));
    }

private:
    SciFnDirect function_ = nullptr;
    sptr_t pointer_ = 0;
};

enum class Language { None, Cpp, Pascal, Form, Xml, Ini, Batch, PowerShell };

/// The language by the file name's extension; None if it is unknown.
Language LanguageOf(const std::filesystem::path& file);
/// Such as "C++".
const wchar_t* LanguageName(Language language);

/// How a text is shown, independent of its language.
struct TextOptions {
    bool wordWrap = false;
    int tabWidth = 4; ///< In columns, 1 to 8.
    bool showSpaceTab = false;
    bool showLineEnds = false;
    bool showIndentGuides = false;
};

/// For code that is only suggested, in annotations.
constexpr int kContinuationStyle = STYLE_MAX;

/// Marks the other occurrences of the selected word.
constexpr int kWordIndicator = INDICATOR_CONTAINER;
/// Marks the matches of the search.
constexpr int kFindIndicator = INDICATOR_CONTAINER + 1;
/// Underlines what Ctrl+click goes to.
constexpr int kLinkIndicator = INDICATOR_CONTAINER + 2;

/// The margins, from the left. Without a width that of the changes is not there.
constexpr uptr_t kChangeMargin = 0;
constexpr uptr_t kNumberMargin = 1;
constexpr uptr_t kFoldMargin   = 2;

/// Marks lines that differ from those in the repository. The last one is before a line where some were removed; if they
/// were at the end of the text, after it.
constexpr int kAddedMarker      = 0;
constexpr int kModifiedMarker   = 1;
constexpr int kRemovedMarker    = 2;
constexpr int kChangeMarkers = 1 << kAddedMarker | 1 << kModifiedMarker | 1 << kRemovedMarker; ///< As a mask.

/// Fonts, margins for line numbers and folding, and colors, as in ClipWatch. The control is
/// read-only afterwards.
void ConfigureEditor(const Sci& sci, int pointSize);

/// Sets the lexer with its keywords and colors. Nothing of the previous language stays.
void ApplyLanguage(const Sci& sci, Language language, int pointSize);

void ApplyOptions(const Sci& sci, const TextOptions& options);

/// Only the font and the colors, after a change of the theme. Folded lines stay folded.
void ApplyStyles(const Sci& sci, Language language, int pointSize);
