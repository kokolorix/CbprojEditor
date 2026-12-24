#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

/// The source files of a unit: the .cpp with its header and its form. The functions work on the bytes
/// of the files, so that whatever they do not change stays as it is.
namespace unit {

/// Reads the bytes of a file; returns false if there is none. Throws xml::Error if it cannot be read.
using Reader = std::function<bool(const std::filesystem::path& file, std::string& bytes)>;

struct File {
    std::filesystem::path path;
    std::string bytes;
};

struct Form {
    std::string name;
    std::string className;
};

/// From the first line, "object Form1: TForm1", or from the binary format, which has the class first.
/// Both are empty if it is no form.
Form ReadForm(std::string_view bytes);

/// The class that the designer needs to know if the form is not one, such as TFrame. It is in the
/// header; empty for a form or if it derives from a class of one's own.
std::string DesignClass(std::string_view header, std::string_view className);

struct Unit {
    std::vector<File> files;          ///< The source first.
    std::wstring name;                ///< The file name without extension.
    std::string form;                 ///< The name of the form; empty if the unit has none.
    std::string className;            ///< The class to rename; empty if there is none.
    std::vector<std::string> others;  ///< More classes defined in the header.
};

struct Names {
    std::wstring unit;
    std::string className; ///< That of a form is "T" with the name of the form.

    /// The name of the form that belongs to the class.
    std::string Form() const { return className.empty() ? std::string() : className.substr(1); }
};

/// Throws xml::Error if a file is not in a form that can be changed.
Unit Read(const std::filesystem::path& source, const Reader& read);

/// The class that fits another name of the unit: "FmInvoice" becomes "FmOrder" when "InvoiceFm" becomes
/// "OrderFm". It is the present one if the names have nothing in common.
std::string SuggestClass(const Unit& unit, const std::wstring& name);

/// The copies, with the other names in place of the present ones: the class and the form, the includes
/// and the include guard, file names in comments. Text in quotes stays.
std::vector<File> Clone(const Unit& unit, const Names& names);

/// Adds the USEFORM line of a form to the main source of its project, unless it is there already.
///
/// @param directory  What the paths in the main source are relative to.
/// @param designClass  Such as "TFrame"; empty for a form.
/// @param like       The line goes after that of this unit if there is one, otherwise after the last.
std::string AddUseForm(const std::string& text, const std::filesystem::path& directory,
                       const std::filesystem::path& source, const std::string& form, const std::string& designClass,
                       const std::filesystem::path& like = {});

/// Removes the USEFORM line of a unit, and the line that creates the form at the start of the program,
/// which does not compile without it.
std::string RemoveUseForm(const std::string& text, const std::filesystem::path& directory,
                          const std::filesystem::path& source);

} // namespace unit
