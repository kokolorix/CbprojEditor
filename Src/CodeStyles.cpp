#include "CodeStyles.h"

#include <initializer_list>
#include <utility>

#include <ILexer.h>
#include <LexerModule.h>
#include <SciLexer.h>

#include "DfmLexer.h"
#include "Project.h"

#pragma comment(lib, "imm32.lib")

// The linked Lexilla modules, see ThirdParty/README.md.
extern const Lexilla::LexerModule lmBatch;
extern const Lexilla::LexerModule lmCPP;
extern const Lexilla::LexerModule lmPascal;
extern const Lexilla::LexerModule lmProps;
extern const Lexilla::LexerModule lmXML;

namespace {

constexpr COLORREF kComment        = RGB(0, 128, 0);
constexpr COLORREF kString         = RGB(165, 42, 42);
constexpr COLORREF kNumber         = RGB(255, 0, 255);
constexpr COLORREF kKeyword        = RGB(0, 0, 255);
constexpr COLORREF kKey            = RGB(128, 0, 0);
constexpr COLORREF kPreprocessor   = RGB(128, 128, 128);
constexpr COLORREF kFunction       = RGB(43, 145, 175);
constexpr COLORREF kTagBracket     = RGB(0, 0, 255);
constexpr COLORREF kTagName        = RGB(128, 0, 0);
constexpr COLORREF kAttributeName  = RGB(255, 0, 0);
constexpr COLORREF kAttributeValue = RGB(0, 0, 255);
constexpr COLORREF kEntity         = RGB(255, 0, 0);
constexpr COLORREF kData           = RGB(128, 128, 128);

constexpr COLORREF kMarginBack        = RGB(245, 245, 245);
constexpr COLORREF kLineNumber        = RGB(128, 128, 128);
constexpr COLORREF kFoldFore          = RGB(255, 255, 255);
constexpr COLORREF kFoldBack          = RGB(128, 128, 128);
constexpr COLORREF kCaretLine         = RGB(232, 242, 254);
constexpr COLORREF kInactiveSelection = RGB(200, 200, 200);
constexpr COLORREF kBraceLight        = RGB(200, 230, 200);
constexpr COLORREF kBraceBad          = RGB(220, 0, 0);
constexpr COLORREF kWordMatch         = RGB(0, 160, 0);

/// Lexer styles and their colors. Comments and strings are in italics.
using StyleMap = std::initializer_list<std::pair<int, COLORREF>>;

const StyleMap kCppStyles{
    {SCE_C_COMMENT, kComment},
    {SCE_C_COMMENTLINE, kComment},
    {SCE_C_COMMENTDOC, kComment},
    {SCE_C_COMMENTLINEDOC, kComment},
    {SCE_C_COMMENTDOCKEYWORD, kComment},
    {SCE_C_COMMENTDOCKEYWORDERROR, kComment},
    {SCE_C_PREPROCESSORCOMMENT, kComment},
    {SCE_C_PREPROCESSORCOMMENTDOC, kComment},
    {SCE_C_TASKMARKER, kComment},
    {SCE_C_NUMBER, kNumber},
    {SCE_C_UUID, kNumber},
    {SCE_C_WORD, kKeyword},
    {SCE_C_STRING, kString},
    {SCE_C_CHARACTER, kString},
    {SCE_C_STRINGEOL, kString},
    {SCE_C_STRINGRAW, kString},
    {SCE_C_USERLITERAL, kString},
    {SCE_C_ESCAPESEQUENCE, kString},
    {SCE_C_PREPROCESSOR, kPreprocessor},
};

const StyleMap kPascalStyles{
    {SCE_PAS_COMMENT, kComment},
    {SCE_PAS_COMMENT2, kComment},
    {SCE_PAS_COMMENTLINE, kComment},
    {SCE_PAS_PREPROCESSOR, kPreprocessor},
    {SCE_PAS_PREPROCESSOR2, kPreprocessor},
    {SCE_PAS_NUMBER, kNumber},
    {SCE_PAS_HEXNUMBER, kNumber},
    {SCE_PAS_WORD, kKeyword},
    {SCE_PAS_STRING, kString},
    {SCE_PAS_STRINGEOL, kString},
    {SCE_PAS_CHARACTER, kString},
    {SCE_PAS_MULTILINESTRING, kString},
};

const StyleMap kFormStyles{
    {SCE_DFM_KEYWORD, kKeyword},
    {SCE_DFM_NAME, kTagName},
    {SCE_DFM_CLASS, kFunction},
    {SCE_DFM_PROPERTY, kKey},
    {SCE_DFM_STRING, kString},
    {SCE_DFM_CHARACTER, kString},
    {SCE_DFM_NUMBER, kNumber},
    {SCE_DFM_BINARY, kData},
};

const StyleMap kXmlStyles{
    {SCE_H_TAG, kTagName},
    {SCE_H_TAGUNKNOWN, kTagName},
    {SCE_H_TAGEND, kTagName},
    {SCE_H_ATTRIBUTE, kAttributeName},
    {SCE_H_ATTRIBUTEUNKNOWN, kAttributeName},
    {SCE_H_NUMBER, kAttributeValue},
    {SCE_H_DOUBLESTRING, kAttributeValue},
    {SCE_H_SINGLESTRING, kAttributeValue},
    {SCE_H_VALUE, kAttributeValue},
    {SCE_H_COMMENT, kComment},
    {SCE_H_ENTITY, kEntity},
    {SCE_H_XMLSTART, kTagBracket},
    {SCE_H_XMLEND, kTagBracket},
    {SCE_H_QUESTION, kTagBracket},
    {SCE_H_CDATA, kData},
    {SCE_H_SGML_DEFAULT, kTagBracket},
    {SCE_H_SGML_COMMAND, kTagName},
    {SCE_H_SGML_COMMENT, kComment},
};

const StyleMap kIniStyles{
    {SCE_PROPS_COMMENT, kComment},
    {SCE_PROPS_SECTION, kKeyword},
    {SCE_PROPS_DEFVAL, kPreprocessor},
    {SCE_PROPS_KEY, kKey},
};

const StyleMap kBatchStyles{
    {SCE_BAT_COMMENT, kComment},
    {SCE_BAT_WORD, kKeyword},
    {SCE_BAT_LABEL, kFunction},
    {SCE_BAT_HIDE, kPreprocessor},
    {SCE_BAT_IDENTIFIER, kKey},
    {SCE_BAT_AFTER_LABEL, kComment},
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
    default:
        return none;
    }
}

/// An opaque color as the element functions expect it.
sptr_t Opaque(COLORREF color)
{
    return static_cast<sptr_t>(color | 0xFF000000u);
}

/// Resets all styles, so that none of the previous language stays.
void ResetStyles(const Sci& sci, int pointSize)
{
    sci(SCI_STYLESETFONT, STYLE_DEFAULT, "Consolas");
    sci(SCI_STYLESETSIZE, STYLE_DEFAULT, pointSize);
    sci(SCI_STYLESETFORE, STYLE_DEFAULT, static_cast<sptr_t>(GetSysColor(COLOR_WINDOWTEXT)));
    sci(SCI_STYLESETBACK, STYLE_DEFAULT, static_cast<sptr_t>(GetSysColor(COLOR_WINDOW)));
    sci(SCI_STYLECLEARALL);

    sci(SCI_STYLESETFORE, STYLE_LINENUMBER, kLineNumber);
    sci(SCI_STYLESETBACK, STYLE_LINENUMBER, kMarginBack);
    sci(SCI_STYLESETBOLD, STYLE_BRACELIGHT, 1);
    sci(SCI_STYLESETBACK, STYLE_BRACELIGHT, kBraceLight);
    sci(SCI_STYLESETFORE, STYLE_BRACEBAD, kBraceBad);
    sci(SCI_STYLESETFORE, STYLE_FOLDDISPLAYTEXT, kLineNumber);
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
        {L".cmd", Language::Batch},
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
    sci(SCI_SETUNDOCOLLECTION, 0);
    sci(SCI_SETREADONLY, 1);
    sci(SCI_SETTECHNOLOGY, SC_TECHNOLOGY_DIRECTWRITE);
    sci(SCI_SETTABWIDTH, 4);
    sci(SCI_SETSCROLLWIDTHTRACKING, 1);
    sci(SCI_SETMULTIPLESELECTION, 1);
    ResetStyles(sci, pointSize);

    sci(SCI_SETCARETLINEVISIBLEALWAYS, 1);
    sci(SCI_SETELEMENTCOLOUR, SC_ELEMENT_CARET_LINE_BACK, Opaque(kCaretLine));
    sci(SCI_SETELEMENTCOLOUR, SC_ELEMENT_SELECTION_INACTIVE_BACK, Opaque(kInactiveSelection));

    // Margin 0 has the line numbers, margin 1 the fold marks.
    sci(SCI_SETMARGINS, 2);
    sci(SCI_SETMARGINTYPEN, 0, SC_MARGIN_NUMBER);
    sci(SCI_SETMARGINTYPEN, 1, SC_MARGIN_SYMBOL);
    sci(SCI_SETMARGINMASKN, 1, static_cast<sptr_t>(SC_MASK_FOLDERS));
    sci(SCI_SETMARGINSENSITIVEN, 1, 1);
    sci(SCI_SETFOLDMARGINCOLOUR, 1, kMarginBack);
    sci(SCI_SETFOLDMARGINHICOLOUR, 1, kMarginBack);

    for (const auto& [number, symbol] : std::initializer_list<std::pair<int, int>>{
             {SC_MARKNUM_FOLDEROPEN, SC_MARK_BOXMINUS},
             {SC_MARKNUM_FOLDER, SC_MARK_BOXPLUS},
             {SC_MARKNUM_FOLDERSUB, SC_MARK_VLINE},
             {SC_MARKNUM_FOLDERTAIL, SC_MARK_LCORNER},
             {SC_MARKNUM_FOLDEREND, SC_MARK_BOXPLUSCONNECTED},
             {SC_MARKNUM_FOLDEROPENMID, SC_MARK_BOXMINUSCONNECTED},
             {SC_MARKNUM_FOLDERMIDTAIL, SC_MARK_TCORNER},
         }) {
        const auto marker = static_cast<uptr_t>(number);
        sci(SCI_MARKERDEFINE, marker, symbol);
        sci(SCI_MARKERSETFORE, marker, kFoldFore);
        sci(SCI_MARKERSETBACK, marker, kFoldBack);
    }
    sci(SCI_SETAUTOMATICFOLD, SC_AUTOMATICFOLD_SHOW | SC_AUTOMATICFOLD_CLICK | SC_AUTOMATICFOLD_CHANGE);
    sci(SCI_SETFOLDFLAGS, SC_FOLDFLAG_LINEAFTER_CONTRACTED);
    sci(SCI_FOLDDISPLAYTEXTSETSTYLE, SC_FOLDDISPLAYTEXT_BOXED);
    sci(SCI_SETDEFAULTFOLDDISPLAYTEXT, 0, "...");

    sci(SCI_INDICSETSTYLE, kWordIndicator, INDIC_ROUNDBOX);
    sci(SCI_INDICSETFORE, kWordIndicator, kWordMatch);
    sci(SCI_INDICSETALPHA, kWordIndicator, 50);
    sci(SCI_INDICSETOUTLINEALPHA, kWordIndicator, 140);
    sci(SCI_INDICSETUNDER, kWordIndicator, 1);
}

void ApplyLanguage(const Sci& sci, Language language, int pointSize)
{
    const LanguageInfo& info = Info(language);
    // Scintilla owns the lexer from here on and releases the previous one.
    sci(SCI_SETILEXER, 0, info.lexer ? info.lexer->Create() : nullptr);
    ResetStyles(sci, pointSize);
    if (!info.lexer) {
        return;
    }
    for (const auto& [style, color] : *info.styles) {
        sci(SCI_STYLESETFORE, static_cast<uptr_t>(style), static_cast<sptr_t>(color));
        sci(SCI_STYLESETITALIC, static_cast<uptr_t>(style), color == kComment || color == kString);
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
