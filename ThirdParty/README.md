# Third-party libraries

| Library | Version | Source | License |
|---|---|---|---|
| Scintilla | 5.5.2 (commit `c4f1619`) | [scintilla.org](https://www.scintilla.org), mirror [github.com/mirror/scintilla](https://github.com/mirror/scintilla) | `scintilla/License.txt` (HPND) |
| Lexilla | 5.5.4 (tag `rel-5-5-4`) | [github.com/ScintillaOrg/lexilla](https://github.com/ScintillaOrg/lexilla) | `lexilla/License.txt` (HPND) |
| WebView2 SDK | 1.0.4443.33 | [nuget.org](https://www.nuget.org/packages/Microsoft.Web.WebView2) | `webview2/LICENSE.txt` (BSD) |

The first two are the copies from ClipWatch, unchanged, with `LexPowerShell` from the same tag added. `Scintilla.vcxproj` and
`Lexilla.vcxproj` build them as static libraries (x64, ARM64), which
`CbprojEditor.exe` links through project references. There is no DLL to ship.

- **Scintilla:** `include/`, `src/` and, from `win32/`, everything but
  `ScintillaDLL.cxx`.
- **Lexilla:** `include/`, `lexlib/` and, from `lexers/`, only `LexCPP`,
  `LexHTML` (XML), `LexPascal`, `LexPowerShell`, `LexProps` (INI) and `LexBatch`.
  The lexer for forms is our own, `Src/DfmLexer.cpp`.
- **WebView2 SDK:** from the package only `WebView2.h` and, for x64 and ARM64,
  `WebView2LoaderStatic.lib`, unchanged. The browser itself is the WebView2
  Runtime, which Windows has.

## Adding a lexer

1. Copy `LexXyz.cxx` to `lexilla/lexers` and add it to `Lexilla.vcxproj`.
2. In `Src/CodeStyles.cpp` declare the module
   (`extern const Lexilla::LexerModule lmXyz;`) and add the language with its
   styles, keywords and file extensions.
