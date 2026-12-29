#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// The environment variables that the user has set in C++Builder under Tools > Options > IDE > Environment Variables. A
/// project can refer to them, such as with "$(Sample_Parameter)" as the parameters of the debugger.
///
/// They are in HKCU\Software\Embarcadero\BDS\37.0\Environment Variables, for the version of BdsLibFolder(), and come before
/// those of Windows. All functions can be called from any thread.
namespace studio {

struct LessNoCase {
    bool operator()(const std::wstring& a, const std::wstring& b) const;
};

/// As in the registry, by name.
using Variables = std::map<std::wstring, std::wstring, LessNoCase>;

/// As they were when they were last read.
std::shared_ptr<const Variables> Present();

/// Reads them again. Returns the names of those that have another value now, also because of another one in it.
std::vector<std::wstring> Reload();

/// Replaces the variables in a value, each one by its value here, otherwise in Windows. One that refers to itself, as PATH
/// does, gets that of Windows there. An unknown one is empty.
std::wstring Resolve(const std::wstring& text);
/// The same with other values than the present ones.
std::wstring Resolve(const std::wstring& text, const Variables& variables);

/// The resolved value of a variable; empty if there is none.
std::wstring ValueOf(const std::wstring& name);

/// Writes values to the registry, where C++Builder reads them. Reload() makes them known here.
///
/// @return The reason if that fails, otherwise an empty string.
std::wstring Write(const std::wstring& name, const std::wstring& value);

/// The name if a text is nothing but one macro, such as "$(Sample_Parameter)", also in quotation marks. Otherwise empty.
std::wstring SingleMacro(std::wstring_view text);

} // namespace studio
