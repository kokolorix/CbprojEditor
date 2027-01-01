#include "CodeStyles.h"

#include <initializer_list>
#include <tuple>
#include <utility>

#include <ILexer.h>
#include <LexerModule.h>
#include <SciLexer.h>

#include "DfmLexer.h"
#include "Project.h"
#include "Theme.h"

#pragma comment(lib, "imm32.lib")

// The linked Lexilla modules, see ThirdParty/README.md.
extern const Lexilla::LexerModule lmBatch;
extern const Lexilla::LexerModule lmCPP;
extern const Lexilla::LexerModule lmPascal;
extern const Lexilla::LexerModule lmPowerShell;
extern const Lexilla::LexerModule lmProps;
extern const Lexilla::LexerModule lmXML;

namespace {

enum class Token {
    Comment,
    String,
    Number,
    Keyword,
    Key,
    Preprocessor,
    Function,
    TagBracket,
    TagName,
    AttributeName,
    AttributeValue,
    Entity,
    Data,
};

/// The colors of ClipWatch; the dark ones are those of "Dark+" in Visual Studio Code.
COLORREF TokenColor(Token token)
{
    const bool dark = Theme::IsDark();
    switch (token) {
    case Token::Comment:
        return dark ? RGB(106, 153, 85) : RGB(0, 128, 0);
    case Token::String:
        return dark ? RGB(206, 145, 120) : RGB(165, 42, 42);
    case Token::Number:
        return dark ? RGB(181, 206, 168) : RGB(255, 0, 255);
    case Token::Keyword:
        return dark ? RGB(86, 156, 214) : RGB(0, 0, 255);
    case Token::Key:
        return dark ? RGB(156, 220, 254) : RGB(128, 0, 0);
    case Token::Preprocessor:
        return dark ? RGB(155, 155, 155) : RGB(128, 128, 128);
    case Token::Function:
        return dark ? RGB(220, 220, 170) : RGB(43, 145, 175);
    case Token::TagBracket:
        return dark ? RGB(128, 128, 128) : RGB(0, 0, 255);
    case Token::TagName:
        return dark ? RGB(86, 156, 214) : RGB(128, 0, 0);
    case Token::AttributeName:
        return dark ? RGB(156, 220, 254) : RGB(255, 0, 0);
    case Token::AttributeValue:
        return dark ? RGB(206, 145, 120) : RGB(0, 0, 255);
    case Token::Entity:
        return dark ? RGB(215, 186, 125) : RGB(255, 0, 0);
    case Token::Data:
        return dark ? RGB(155, 155, 155) : RGB(128, 128, 128);
    }
    return Theme::Colors().text;
}

/// Lexer styles and what they stand for. Comments and strings are in italics.
using StyleMap = std::initializer_list<std::pair<int, Token>>;

const StyleMap kCppStyles{
    {SCE_C_COMMENT, Token::Comment},
    {SCE_C_COMMENTLINE, Token::Comment},
    {SCE_C_COMMENTDOC, Token::Comment},
    {SCE_C_COMMENTLINEDOC, Token::Comment},
    {SCE_C_COMMENTDOCKEYWORD, Token::Comment},
    {SCE_C_COMMENTDOCKEYWORDERROR, Token::Comment},
    {SCE_C_PREPROCESSORCOMMENT, Token::Comment},
    {SCE_C_PREPROCESSORCOMMENTDOC, Token::Comment},
    {SCE_C_TASKMARKER, Token::Comment},
    {SCE_C_NUMBER, Token::Number},
    {SCE_C_UUID, Token::Number},
    {SCE_C_WORD, Token::Keyword},
    {SCE_C_STRING, Token::String},
    {SCE_C_CHARACTER, Token::String},
    {SCE_C_STRINGEOL, Token::String},
    {SCE_C_STRINGRAW, Token::String},
    {SCE_C_USERLITERAL, Token::String},
    {SCE_C_ESCAPESEQUENCE, Token::String},
    {SCE_C_PREPROCESSOR, Token::Preprocessor},
};

const StyleMap kPascalStyles{
    {SCE_PAS_COMMENT, Token::Comment},
    {SCE_PAS_COMMENT2, Token::Comment},
    {SCE_PAS_COMMENTLINE, Token::Comment},
    {SCE_PAS_PREPROCESSOR, Token::Preprocessor},
    {SCE_PAS_PREPROCESSOR2, Token::Preprocessor},
    {SCE_PAS_NUMBER, Token::Number},
    {SCE_PAS_HEXNUMBER, Token::Number},
    {SCE_PAS_WORD, Token::Keyword},
    {SCE_PAS_STRING, Token::String},
    {SCE_PAS_STRINGEOL, Token::String},
    {SCE_PAS_CHARACTER, Token::String},
    {SCE_PAS_MULTILINESTRING, Token::String},
};

const StyleMap kFormStyles{
    {SCE_DFM_KEYWORD, Token::Keyword},
    {SCE_DFM_NAME, Token::TagName},
    {SCE_DFM_CLASS, Token::Function},
    {SCE_DFM_PROPERTY, Token::Key},
    {SCE_DFM_STRING, Token::String},
    {SCE_DFM_CHARACTER, Token::String},
    {SCE_DFM_NUMBER, Token::Number},
    {SCE_DFM_BINARY, Token::Data},
};

const StyleMap kXmlStyles{
    {SCE_H_TAG, Token::TagName},
    {SCE_H_TAGUNKNOWN, Token::TagName},
    {SCE_H_TAGEND, Token::TagName},
    {SCE_H_ATTRIBUTE, Token::AttributeName},
    {SCE_H_ATTRIBUTEUNKNOWN, Token::AttributeName},
    {SCE_H_NUMBER, Token::AttributeValue},
    {SCE_H_DOUBLESTRING, Token::AttributeValue},
    {SCE_H_SINGLESTRING, Token::AttributeValue},
    {SCE_H_VALUE, Token::AttributeValue},
    {SCE_H_COMMENT, Token::Comment},
    {SCE_H_ENTITY, Token::Entity},
    {SCE_H_XMLSTART, Token::TagBracket},
    {SCE_H_XMLEND, Token::TagBracket},
    {SCE_H_QUESTION, Token::TagBracket},
    {SCE_H_CDATA, Token::Data},
    {SCE_H_SGML_DEFAULT, Token::TagBracket},
    {SCE_H_SGML_COMMAND, Token::TagName},
    {SCE_H_SGML_COMMENT, Token::Comment},
};

const StyleMap kIniStyles{
    {SCE_PROPS_COMMENT, Token::Comment},
    {SCE_PROPS_SECTION, Token::Keyword},
    {SCE_PROPS_DEFVAL, Token::Preprocessor},
    {SCE_PROPS_KEY, Token::Key},
};

const StyleMap kBatchStyles{
    {SCE_BAT_COMMENT, Token::Comment},
    {SCE_BAT_WORD, Token::Keyword},
    {SCE_BAT_LABEL, Token::Function},
    {SCE_BAT_HIDE, Token::Preprocessor},
    {SCE_BAT_IDENTIFIER, Token::Key},
    {SCE_BAT_AFTER_LABEL, Token::Comment},
};

const StyleMap kPowerShellStyles{
    {SCE_POWERSHELL_COMMENT, Token::Comment},
    {SCE_POWERSHELL_COMMENTSTREAM, Token::Comment},
    {SCE_POWERSHELL_COMMENTDOCKEYWORD, Token::Comment},
    {SCE_POWERSHELL_STRING, Token::String},
    {SCE_POWERSHELL_CHARACTER, Token::String},
    {SCE_POWERSHELL_HERE_STRING, Token::String},
    {SCE_POWERSHELL_HERE_CHARACTER, Token::String},
    {SCE_POWERSHELL_NUMBER, Token::Number},
    {SCE_POWERSHELL_VARIABLE, Token::Key},
    {SCE_POWERSHELL_KEYWORD, Token::Keyword},
};

// The second part are the extensions of C++Builder.
constexpr char kCppKeywords[] =
    "alignas alignof and asm auto bool break case catch char char8_t char16_t char32_t class concept const "
    "consteval constexpr constinit const_cast continue co_await co_return co_yield decltype default delete do "
    "double dynamic_cast else enum explicit export extern false final float for friend goto if inline int long "
    "mutable namespace new noexcept not nullptr operator or override private protected public register "
    "reinterpret_cast requires return short signed sizeof static static_assert static_cast struct switch template "
    "this thread_local throw true try typedef typeid typename union unsigned using virtual void volatile wchar_t "
    "while "
    "__asm __automated __cdecl __classid __closure __declspec __delphirtti __dispid __except __fastcall __finally "
    "__import __int8 __int16 __int32 __int64 __msfastcall __pascal __property __published __stdcall __thread __try";

// The last line are those that are keywords in property and export declarations only.
constexpr char kPascalKeywords[] =
    "absolute abstract and array as asm assembler automated begin case cdecl class const constructor contains "
    "delayed deprecated destructor dispid dispinterface div do downto dynamic else end except experimental export "
    "exports external false far file final finalization finally for forward function goto helper if implementation "
    "in inherited initialization inline interface is label library message mod near nil not object of on operator "
    "or out overload override package packed pascal platform private procedure program property protected public "
    "published raise record reference register reintroduce repeat requires resourcestring safecall sealed self set "
    "shl shr static stdcall strict string then threadvar to true try type unit unsafe until uses var varargs "
    "virtual while winapi with xor "
    "add default implements index name nodefault read readonly remove stored write writeonly";

constexpr char kBatchKeywords[] =
    "assoc aux break call cd chdir cls color con copy date defined del dir do echo else endlocal equ erase "
    "errorlevel exist exit for ftype geq goto gtr if in leq lss md mkdir mklink move neq not nul path pause popd "
    "prn prompt pushd rd rem ren rename rmdir set setlocal shift start time title type ver verify vol";

constexpr char kPowerShellKeywords[] =
    "begin break catch class continue data do dynamicparam else elseif end enum exit filter finally for foreach from "
    "function hidden if in param process return static switch throw trap try until using while";

struct LanguageInfo {
    const wchar_t* name;
    const Lexilla::LexerModule* lexer = nullptr;
    const StyleMap* styles = nullptr;
    const char* keywords = "";
};

const LanguageInfo& Info(Language language)
{
    static const LanguageInfo none{L"Text"};
    static const LanguageInfo cpp{L"C++", &lmCPP, &kCppStyles, kCppKeywords};
    static const LanguageInfo delphi{L"Pascal", &lmPascal, &kPascalStyles, kPascalKeywords};
    static const LanguageInfo form{L"Form", &lmDfm, &kFormStyles};
    static const LanguageInfo xml{L"XML", &lmXML, &kXmlStyles};
    static const LanguageInfo ini{L"INI", &lmProps, &kIniStyles};
    static const LanguageInfo batch{L"Batch", &lmBatch, &kBatchStyles, kBatchKeywords};
    static const LanguageInfo powerShell{L"PowerShell", &lmPowerShell, &kPowerShellStyles, kPowerShellKeywords};
    switch (language) {
    case Language::Cpp:
        return cpp;
    case Language::Pascal:
        return delphi;
    case Language::Form:
        return form;
    case Language::Xml:
        return xml;
    case Language::Ini:
        return ini;
    case Language::Batch:
        return batch;
    case Language::PowerShell:
        return powerShell;
    default:
        return none;
    }
}

/// An opaque color as the element functions expect it.
sptr_t Opaque(COLORREF color)
{
    return static_cast<sptr_t>(color | 0xFF000000u);
}

/// @param percent  Of the second color.
COLORREF Blend(COLORREF first, COLORREF second, int percent)
{
    const auto mix = [percent](int a, int b) { return (a * (100 - percent) + b * percent) / 100; };
    return RGB(mix(GetRValue(first), GetRValue(second)), mix(GetGValue(first), GetGValue(second)), mix(GetBValue(first), GetBValue(second)));
}

/// Resets all styles, so that none of the previous language stays.
void ResetStyles(const Sci& sci, int pointSize)
{
    sci(SCI_STYLESETFONT, STYLE_DEFAULT, "Consolas");
    sci(SCI_STYLESETSIZE, STYLE_DEFAULT, pointSize);
    const Palette& colors = Theme::Colors();
    sci(SCI_STYLESETFORE, STYLE_DEFAULT, static_cast<sptr_t>(colors.text));
    sci(SCI_STYLESETBACK, STYLE_DEFAULT, static_cast<sptr_t>(colors.window));
    sci(SCI_STYLECLEARALL);

    sci(SCI_STYLESETFORE, STYLE_LINENUMBER, static_cast<sptr_t>(colors.lineNumber));
    sci(SCI_STYLESETBACK, STYLE_LINENUMBER, static_cast<sptr_t>(colors.marginBack));
    sci(SCI_STYLESETBOLD, STYLE_BRACELIGHT, 1);
    sci(SCI_STYLESETBACK, STYLE_BRACELIGHT, static_cast<sptr_t>(colors.braceLight));
    sci(SCI_STYLESETFORE, STYLE_BRACEBAD, static_cast<sptr_t>(colors.braceBad));
    sci(SCI_STYLESETFORE, STYLE_INDENTGUIDE, static_cast<sptr_t>(colors.indentGuide));
    sci(SCI_STYLESETFORE, STYLE_FOLDDISPLAYTEXT, static_cast<sptr_t>(colors.lineNumber));
    sci(SCI_STYLESETFORE, kContinuationStyle, static_cast<sptr_t>(colors.grayText));
    for (const auto& [style, percent] : {std::pair{kNewStyle, 20}, {kNewWordStyle, 50}}) {
        sci(SCI_STYLESETBACK, static_cast<uptr_t>(style), static_cast<sptr_t>(Blend(colors.window, colors.lineAdded, percent)));
    }
    sci(SCI_ANNOTATIONSETVISIBLE, ANNOTATION_STANDARD);
    sci(SCI_EOLANNOTATIONSETVISIBLE, EOLANNOTATION_STANDARD);
}

constexpr int kFoldMarkers[]{SC_MARKNUM_FOLDEROPEN, SC_MARKNUM_FOLDER, SC_MARKNUM_FOLDERSUB, SC_MARKNUM_FOLDERTAIL,
                             SC_MARKNUM_FOLDEREND, SC_MARKNUM_FOLDEROPENMID, SC_MARKNUM_FOLDERMIDTAIL};

/// The colors that do not belong to a style.
void ApplyEditorColors(const Sci& sci)
{
    const Palette& colors = Theme::Colors();
    sci(SCI_SETELEMENTCOLOUR, SC_ELEMENT_CARET_LINE_BACK, Opaque(colors.caretLine));
    sci(SCI_SETELEMENTCOLOUR, SC_ELEMENT_SELECTION_INACTIVE_BACK, Opaque(colors.inactiveSelection));
    if (Theme::IsDark()) {
        sci(SCI_SETELEMENTCOLOUR, SC_ELEMENT_CARET, Opaque(colors.text));
        sci(SCI_SETELEMENTCOLOUR, SC_ELEMENT_SELECTION_BACK, Opaque(colors.selection));
    } else { // the defaults of Scintilla
        sci(SCI_RESETELEMENTCOLOUR, SC_ELEMENT_CARET);
        sci(SCI_RESETELEMENTCOLOUR, SC_ELEMENT_SELECTION_BACK);
    }
    sci(SCI_SETFOLDMARGINCOLOUR, 1, static_cast<sptr_t>(colors.marginBack));
    sci(SCI_SETFOLDMARGINHICOLOUR, 1, static_cast<sptr_t>(colors.marginBack));
    for (const int marker : kFoldMarkers) {
        sci(SCI_MARKERSETFORE, static_cast<uptr_t>(marker), static_cast<sptr_t>(colors.foldFore));
        sci(SCI_MARKERSETBACK, static_cast<uptr_t>(marker), static_cast<sptr_t>(colors.foldBack));
    }
    for (const uptr_t margin : {kBreakpointMargin, kChangeMargin}) {
        sci(SCI_SETMARGINBACKN, margin, static_cast<sptr_t>(colors.marginBack));
    }
    for (const auto& [marker, color] : {std::pair{kAddedMarker, colors.lineAdded},
                                        {kModifiedMarker, colors.lineModified},
                                        {kRemovedMarker, colors.lineRemoved}}) {
        sci(SCI_MARKERSETFORE, static_cast<uptr_t>(marker), static_cast<sptr_t>(color));
        sci(SCI_MARKERSETBACK, static_cast<uptr_t>(marker), static_cast<sptr_t>(color));
    }
    constexpr COLORREF kStop = RGB(205, 60, 50);
    const COLORREF execution = Theme::IsDark() ? RGB(210, 170, 40) : RGB(240, 180, 20);
    const COLORREF caller    = Theme::IsDark() ? RGB(80, 160, 90) : RGB(100, 185, 110);
    for (const auto& [marker, line, fill] : {std::tuple{kBreakpointMarker, kStop, kStop},
                                             {kUnboundMarker, kStop, colors.marginBack},
                                             {kExecutionMarker, colors.text, execution},
                                             {kCallerMarker, colors.text, caller}}) {
        sci(SCI_MARKERSETFORE, static_cast<uptr_t>(marker), static_cast<sptr_t>(line));
        sci(SCI_MARKERSETBACK, static_cast<uptr_t>(marker), static_cast<sptr_t>(fill));
    }
    // Over the color of the line with the caret, but the selection has to be seen through it.
    constexpr sptr_t kLineAlpha = 0x50000000;
    for (const auto& [marker, color] : {std::pair{kExecutionLine, execution}, {kCallerLine, caller}}) {
        sci(SCI_MARKERSETBACKTRANSLUCENT, static_cast<uptr_t>(marker), static_cast<sptr_t>(color) | kLineAlpha);
        sci(SCI_MARKERSETLAYER, static_cast<uptr_t>(marker), SC_LAYER_UNDER_TEXT);
    }
    sci(SCI_INDICSETFORE, kWordIndicator, static_cast<sptr_t>(colors.wordMatch));
    sci(SCI_INDICSETFORE, kFindIndicator, static_cast<sptr_t>(colors.findMatch));
    sci(SCI_INDICSETFORE, kLinkIndicator, static_cast<sptr_t>(colors.accent));
    sci(SCI_INDICSETFORE, kOldIndicator, static_cast<sptr_t>(colors.lineRemoved));
    sci(SCI_SETELEMENTCOLOUR, SC_ELEMENT_WHITE_SPACE, Opaque(colors.symbol));
    for (const auto& [lineEnd, name] : std::initializer_list<std::pair<const char*, const char*>>{
             {"\r\n", "CRLF"}, {"\r", "CR"}, {"\n", "LF"}}) {
        const auto text = reinterpret_cast<uptr_t>(lineEnd);
        sci(SCI_SETREPRESENTATION, text, name);
        sci(SCI_SETREPRESENTATIONAPPEARANCE, text, SC_REPRESENTATION_BLOB | SC_REPRESENTATION_COLOUR);
        sci(SCI_SETREPRESENTATIONCOLOUR, text, Opaque(colors.symbol));
    }
}

void ApplyTokenColors(const Sci& sci, Language language)
{
    if (const StyleMap* styles = Info(language).styles) {
        for (const auto& [style, token] : *styles) {
            sci(SCI_STYLESETFORE, static_cast<uptr_t>(style), static_cast<sptr_t>(TokenColor(token)));
            sci(SCI_STYLESETITALIC, static_cast<uptr_t>(style), token == Token::Comment || token == Token::String);
        }
    }
}

} // namespace

Sci::Sci(HWND hwnd)
    : function_(reinterpret_cast<SciFnDirect>(SendMessageW(hwnd, SCI_GETDIRECTFUNCTION, 0, 0))),
      pointer_(SendMessageW(hwnd, SCI_GETDIRECTPOINTER, 0, 0))
{
}

Language LanguageOf(const std::filesystem::path& file)
{
    struct Entry {
        const wchar_t* extension;
        Language language;
    };
    static constexpr Entry entries[]{
        {L".cpp", Language::Cpp},     {L".cc", Language::Cpp},         {L".cxx", Language::Cpp},
        {L".c", Language::Cpp},       {L".h", Language::Cpp},          {L".hpp", Language::Cpp},
        {L".hxx", Language::Cpp},     {L".hh", Language::Cpp},         {L".inl", Language::Cpp},
        {L".bpf", Language::Cpp},     {L".rc", Language::Cpp},         {L".rh", Language::Cpp},
        {L".idl", Language::Cpp},     {L".ridl", Language::Cpp},       {L".pas", Language::Pascal},
        {L".dpr", Language::Pascal},  {L".dpk", Language::Pascal},     {L".inc", Language::Pascal},
        {L".dfm", Language::Form},    {L".fmx", Language::Form},       {L".xml", Language::Xml},
        {L".xsd", Language::Xml},     {L".xsl", Language::Xml},        {L".xslt", Language::Xml},
        {L".optset", Language::Xml},  {L".cbproj", Language::Xml},     {L".dproj", Language::Xml},
        {L".manifest", Language::Xml}, {L".groupproj", Language::Xml}, {L".svg", Language::Xml},
        {L".ini", Language::Ini},     {L".cfg", Language::Ini},        {L".bat", Language::Batch},
        {L".cmd", Language::Batch},   {L".ps1", Language::PowerShell}, {L".psm1", Language::PowerShell},
        {L".psd1", Language::PowerShell},
    };
    const std::wstring extension = file.extension().wstring();
    for (const Entry& entry : entries) {
        if (EqualNoCase(extension, entry.extension)) {
            return entry.language;
        }
    }
    return Language::None;
}

const wchar_t* LanguageName(Language language)
{
    return Info(language).name;
}

void ConfigureEditor(const Sci& sci, int pointSize)
{
    sci(SCI_SETCODEPAGE, SC_CP_UTF8);
    sci(SCI_USEPOPUP, SC_POPUP_NEVER); // the file view has its own
    sci(SCI_SETREADONLY, 1);
    sci(SCI_SETTECHNOLOGY, SC_TECHNOLOGY_DIRECTWRITE);
    sci(SCI_SETSCROLLWIDTHTRACKING, 1);
    sci(SCI_SETMULTIPLESELECTION, 1);
    sci(SCI_SETCARETLINEVISIBLEALWAYS, 1);
    sci(SCI_ALLOCATELINECHARACTERINDEX, SC_LINECHARACTERINDEX_UTF32); // counts a large selection at once

    // The window undoes, as a step may change other files as well. These would do it here only.
    for (const int key : {'Z' | SCMOD_CTRL << 16, 'Y' | SCMOD_CTRL << 16, 'Z' | (SCMOD_CTRL | SCMOD_SHIFT) << 16,
                          SCK_BACK | SCMOD_ALT << 16}) {
        sci(SCI_CLEARCMDKEY, static_cast<uptr_t>(key));
    }

    // By itself Scintilla has only those of the numeric keypad.
    for (const auto& [key, command] : std::initializer_list<std::pair<int, int>>{
             {VK_OEM_PLUS | SCMOD_CTRL << 16, SCI_ZOOMIN},
             {VK_OEM_PLUS | (SCMOD_CTRL | SCMOD_SHIFT) << 16, SCI_ZOOMIN},
             {VK_OEM_MINUS | SCMOD_CTRL << 16, SCI_ZOOMOUT},
             {'0' | SCMOD_CTRL << 16, SCI_SETZOOM},
             {VK_NUMPAD0 | SCMOD_CTRL << 16, SCI_SETZOOM},
         }) {
        sci(SCI_ASSIGNCMDKEY, static_cast<uptr_t>(key), command);
    }

    sci(SCI_SETMARGINS, 4);
    sci(SCI_SETMARGINTYPEN, kBreakpointMargin, SC_MARGIN_COLOUR);
    sci(SCI_SETMARGINMASKN, kBreakpointMargin, kDebugMarkers);
    sci(SCI_SETMARGINWIDTHN, kBreakpointMargin, 0);
    sci(SCI_SETMARGINSENSITIVEN, kBreakpointMargin, 1);
    sci(SCI_SETMARGINCURSORN, kBreakpointMargin, SC_CURSORARROW);
    sci(SCI_SETMARGINTYPEN, kChangeMargin, SC_MARGIN_COLOUR);
    sci(SCI_SETMARGINMASKN, kChangeMargin, kChangeMarkers);
    sci(SCI_SETMARGINWIDTHN, kChangeMargin, 0);
    sci(SCI_SETMARGINTYPEN, kNumberMargin, SC_MARGIN_NUMBER);
    sci(SCI_SETMARGINMASKN, kNumberMargin, 0);
    sci(SCI_SETMARGINTYPEN, kFoldMargin, SC_MARGIN_SYMBOL);
    sci(SCI_SETMARGINMASKN, kFoldMargin, static_cast<sptr_t>(SC_MASK_FOLDERS));
    sci(SCI_SETMARGINSENSITIVEN, kFoldMargin, 1);
    sci(SCI_MARKERDEFINE, kAddedMarker, SC_MARK_FULLRECT);
    sci(SCI_MARKERDEFINE, kModifiedMarker, SC_MARK_FULLRECT);
    sci(SCI_MARKERDEFINE, kRemovedMarker, SC_MARK_ARROW);
    sci(SCI_MARKERDEFINE, kBreakpointMarker, SC_MARK_CIRCLE);
    sci(SCI_MARKERDEFINE, kUnboundMarker, SC_MARK_CIRCLE);
    sci(SCI_MARKERDEFINE, kExecutionMarker, SC_MARK_SHORTARROW);
    sci(SCI_MARKERDEFINE, kCallerMarker, SC_MARK_SHORTARROW);
    sci(SCI_MARKERDEFINE, kExecutionLine, SC_MARK_BACKGROUND);
    sci(SCI_MARKERDEFINE, kCallerLine, SC_MARK_BACKGROUND);

    for (const auto& [number, symbol] : std::initializer_list<std::pair<int, int>>{
             {SC_MARKNUM_FOLDEROPEN, SC_MARK_BOXMINUS},
             {SC_MARKNUM_FOLDER, SC_MARK_BOXPLUS},
             {SC_MARKNUM_FOLDERSUB, SC_MARK_VLINE},
             {SC_MARKNUM_FOLDERTAIL, SC_MARK_LCORNER},
             {SC_MARKNUM_FOLDEREND, SC_MARK_BOXPLUSCONNECTED},
             {SC_MARKNUM_FOLDEROPENMID, SC_MARK_BOXMINUSCONNECTED},
             {SC_MARKNUM_FOLDERMIDTAIL, SC_MARK_TCORNER},
         }) {
        sci(SCI_MARKERDEFINE, static_cast<uptr_t>(number), symbol);
    }
    sci(SCI_SETAUTOMATICFOLD, SC_AUTOMATICFOLD_SHOW | SC_AUTOMATICFOLD_CLICK | SC_AUTOMATICFOLD_CHANGE);
    sci(SCI_SETFOLDFLAGS, SC_FOLDFLAG_LINEAFTER_CONTRACTED);
    sci(SCI_FOLDDISPLAYTEXTSETSTYLE, SC_FOLDDISPLAYTEXT_BOXED);
    sci(SCI_SETDEFAULTFOLDDISPLAYTEXT, 0, "...");

    sci(SCI_INDICSETSTYLE, kWordIndicator, INDIC_ROUNDBOX);
    sci(SCI_INDICSETALPHA, kWordIndicator, 50);
    sci(SCI_INDICSETOUTLINEALPHA, kWordIndicator, 140);
    sci(SCI_INDICSETUNDER, kWordIndicator, 1);

    sci(SCI_INDICSETSTYLE, kFindIndicator, INDIC_ROUNDBOX);
    sci(SCI_INDICSETALPHA, kFindIndicator, 110);
    sci(SCI_INDICSETOUTLINEALPHA, kFindIndicator, 230);
    sci(SCI_INDICSETUNDER, kFindIndicator, 1);

    sci(SCI_INDICSETSTYLE, kOldIndicator, INDIC_STRAIGHTBOX);
    sci(SCI_INDICSETALPHA, kOldIndicator, 70);
    sci(SCI_INDICSETOUTLINEALPHA, kOldIndicator, 220);
    sci(SCI_INDICSETUNDER, kOldIndicator, 1);

    sci(SCI_INDICSETSTYLE, kLinkIndicator, INDIC_PLAIN);

    ApplyStyles(sci, Language::None, pointSize);
}

void ApplyLanguage(const Sci& sci, Language language, int pointSize)
{
    const LanguageInfo& info = Info(language);
    // Scintilla owns the lexer from here on and releases the previous one.
    sci(SCI_SETILEXER, 0, info.lexer ? info.lexer->Create() : nullptr);
    ApplyStyles(sci, language, pointSize);
    if (!info.lexer) {
        return;
    }
    for (const auto& [name, value] : std::initializer_list<std::pair<const char*, const char*>>{
             {"fold", "1"},
             {"fold.compact", "0"},
             {"fold.comment", "1"},
             {"fold.preprocessor", "1"},
             {"fold.html", "1"},
             // Grays out nothing, as the macros of the configuration are not known here.
             {"lexer.cpp.track.preprocessor", "0"},
             {"lexer.cpp.escape.sequence", "1"},
             {"lexer.pascal.smart.highlighting", "1"},
         }) {
        sci(SCI_SETPROPERTY, reinterpret_cast<uptr_t>(name), value);
    }
    sci(SCI_SETKEYWORDS, 0, info.keywords);
}

void ApplyOptions(const Sci& sci, const TextOptions& options)
{
    sci(SCI_SETWRAPMODE, options.wordWrap ? SC_WRAP_WORD : SC_WRAP_NONE);
    sci(SCI_SETWRAPVISUALFLAGS, SC_WRAPVISUALFLAG_END);
    sci(SCI_SETTABWIDTH, static_cast<uptr_t>(options.tabWidth));
    sci(SCI_SETVIEWWS, options.showSpaceTab ? SCWS_VISIBLEALWAYS : SCWS_INVISIBLE);
    sci(SCI_SETWHITESPACESIZE, 2);
    sci(SCI_SETVIEWEOL, options.showLineEnds);
    sci(SCI_SETINDENTATIONGUIDES, options.showIndentGuides ? SC_IV_LOOKBOTH : SC_IV_NONE);
}

void ApplyStyles(const Sci& sci, Language language, int pointSize)
{
    ResetStyles(sci, pointSize);
    ApplyEditorColors(sci);
    ApplyTokenColors(sci, language);
}
