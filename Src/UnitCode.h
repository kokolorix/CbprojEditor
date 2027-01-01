#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/// Changes the header and the source of a form as C++Builder does when a component or an event handler comes
/// or goes. All other bytes stay as they are. The names are in UTF-8 or ASCII; the texts can have any
/// encoding that has ASCII as its first half. Whatever is not understood for sure throws xml::Error.
namespace code {

struct Field {
    std::string type; ///< Without the asterisk.
    std::string name;
};

/// A method for an event, as in vcl::Signature.
struct Handler {
    std::string name;
    std::string result;
    std::string parameters;
    std::string base = {}; ///< The class whose method of this name the new one calls; empty for none.
};

/// Throws if the class is not there exactly once with a section __published, with the reason.
void Check(std::string_view header, std::string_view className);

/// Whether the declaration of the class has a word anywhere, such as the name of a member.
bool ClassHasWord(std::string_view header, std::string_view className, std::string_view word);

/// Declares components after those that are there. One that has the same declaration already is skipped.
std::string AddFields(const std::string& header, std::string_view className, const std::vector<Field>& fields);
/// Those that are not declared are skipped.
std::string RemoveFields(const std::string& header, std::string_view className, const std::vector<std::string>& names);
/// Includes the headers of units such as "Vcl.StdCtrls" after the other ones, if they are missing.
std::string AddIncludes(const std::string& header, std::string_view className, const std::vector<std::string>& units);
/// Declares a method after the other published ones.
std::string AddMethod(const std::string& header, std::string_view className, const Handler& handler);

/// Appends the empty body of a method.
std::string AddBody(const std::string& source, std::string_view className, const Handler& handler);
/// Where the first line in the body of a method begins; nothing if the source does not have it.
std::optional<size_t> FindBody(std::string_view source, std::string_view className, std::string_view method);
/// Where a published method is declared.
std::optional<size_t> FindDeclaration(std::string_view header, std::string_view className, std::string_view method);

/// A published method without content.
struct EmptyMethod {
    std::string name;
    std::string result;
    std::string parameters; ///< As in the header, without the brackets.
};

/// The published methods of the class that have nothing but white space in their body and that the unit itself
/// does not use. A comment that belongs to the method or a directive in it counts as content. One that is
/// overloaded, virtual, under a condition (#if) or otherwise not as C++Builder writes it is left out.
std::vector<EmptyMethod> FindEmptyMethods(std::string_view header, std::string_view source, std::string_view className);
/// Removes the declaration of such a method.
std::string RemoveDeclaration(const std::string& header, std::string_view className, std::string_view method);
/// Removes such a method, with the separating line behind it.
///
/// @param saved  The source as it was before the method was made, if that is known. AddBody() may have added an empty
///               or a separating line at the end, which then goes as well.
std::string RemoveBody(const std::string& source, std::string_view className, std::string_view method,
                       const std::string* saved = nullptr);

/// A place in a text.
struct Use {
    size_t line = 0; ///< From 0.
    std::string text; ///< The whole line without the spaces around it, in the encoding of the file.
};

struct Uses {
    std::vector<size_t> places; ///< Where the member of the class is meant for sure.
    std::vector<Use> sure;      ///< The lines of these.
    std::vector<Use> unclear;   ///< Where it may be one of another object, or in a macro.
};

/// Looks for a member of the class in the code of its own unit, without strings and comments. Its declaration
/// does not count.
///
/// @param variable  The global variable for the form.
Uses FindUses(std::string_view text, std::string_view className, std::string_view variable, std::string_view member);

/// Renames a member at the places that FindUses() is sure of, and its declaration if it is in the text.
std::string Rename(const std::string& text, std::string_view className, std::string_view variable,
                   std::string_view from, std::string_view to);

/// Renames the class of a form and its variable wherever the code or a directive names them, but not a member of the
/// same name of something else. Strings, comments and includes stay.
std::string RenameForm(const std::string& text, std::string_view className, std::string_view variable,
                       std::string_view newClass, std::string_view newVariable);

/// Lines to insert into a text.
struct Insertion {
    size_t at = 0;
    std::string text;
};

/// An #include behind the last one of its kind at the start of a header or a source, in no #if but that of the include
/// guard, and behind "#pragma hdrstop" so that the precompiled header stays the same.
///
/// @param use   A place that has to come after it.
/// @param name  Such as "System.IniFiles.hpp".
Insertion IncludeFor(const std::string& text, size_t use, std::string_view name, bool system);

/// Whether a text has a word in its code.
bool HasWord(std::string_view text, std::string_view word);
/// Whether it has the word anywhere but in a comment.
bool HasWordOutsideComments(std::string_view text, std::string_view word);
/// The lines that have a word in their code.
std::vector<Use> FindWord(std::string_view text, std::string_view word);

} // namespace code
