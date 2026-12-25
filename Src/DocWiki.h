#pragma once

#include <windows.h>

#include <string>
#include <string_view>

#include "Vcl.h"

/// The online help of C++Builder, docwiki.embarcadero.com, as F1 opens it in the IDE. Which unit a class is
/// documented in comes from the resource VclUnits.txt; see Tools/VclCatalog.cpp.
namespace docwiki {

enum class Wiki {
    Libraries, ///< The reference of the VCL and the RTL.
    Studio,    ///< The IDE, the language and the compilers.
};

struct Topic {
    Wiki wiki = Wiki::Studio;
    std::wstring name;   ///< Of the page, or what to look for; empty for the main page.
    bool search = false; ///< There is no page known for it. The wiki opens one with exactly this title by itself.
};

/// Of a class or another type, such as "TButton" or "TAlign"; a search if it is unknown.
Topic ForType(std::wstring_view name);
/// Of a property or an event such as "Font.Color", in the class that publishes it. For one that is not
/// published it is the class.
Topic ForProperty(const vcl::Class& type, std::wstring_view path);
/// Of an option in a project file, such as "BCC_IncludePath".
Topic ForOption(std::wstring_view name);

/// For the word at a place in C++ or Pascal, such as the property in "Button1->Caption". What a variable is
/// comes from its declaration, in the text before the place or in the header.
///
/// @param header  Of the unit; may be empty.
Topic ForCode(std::string_view text, size_t position, std::string_view header);
/// For a place in the text of a form: the property, otherwise the component.
Topic ForForm(std::string_view text, size_t position);
/// For the word at a place in any other text.
Topic ForWord(std::string_view text, size_t position);

/// In the wiki for the version of C++Builder that is installed, otherwise for the latest one.
std::wstring Url(const Topic& topic);
/// Opens it in the browser. Returns false if there is none.
bool Open(HWND window, const Topic& topic);

} // namespace docwiki
