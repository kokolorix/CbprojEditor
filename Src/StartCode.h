#pragma once

#include <string>
#include <string_view>
#include <vector>

/// What the main source of a program does before it runs: its title, its help file, its style and the forms that it
/// creates. C++Builder keeps these options only there.
namespace startcode {

/// The text that the source sets, such as the "Demo" of Application->Title = "Demo".
struct Value {
    std::wstring text;  ///< Empty if the source does not set it; otherwise the expression if it is fixed.
    bool fixed = false; ///< Not a plain text, or in a place where it cannot be changed safely.

    bool operator==(const Value&) const = default;
};

struct Start {
    std::wstring problem;               ///< Why nothing of it can be changed; empty if it can.
    Value title;
    Value helpFile;
    Value style;                        ///< The name; empty for that of Windows.
    std::wstring formsProblem;          ///< Why the forms cannot be changed; empty if they can.
    std::vector<std::wstring> created;  ///< The names of the forms and data modules, in the order of the source.
    std::vector<std::wstring> others;   ///< Those with a USEFORM line that are not created.
    std::vector<std::wstring> modules;  ///< Which of all these are data modules, so that none is the main form.

    bool operator==(const Start&) const = default;

    bool IsModule(const std::wstring& name) const;
    /// The first form that is created; empty if there is none.
    std::wstring MainForm() const;
    void SetMainForm(const std::wstring& name);
};

Start Read(const std::string& source);

/// The source with the values and the created forms of the other start. Only the lines concerned change. Throws
/// xml::Error if that is not possible.
std::string Write(const std::string& source, const Start& wanted);

} // namespace startcode
