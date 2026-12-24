#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace json {

/// Quotes and escapes a string.
std::wstring Quote(std::wstring_view text);

/// Writes an object of objects with string values, indented by two spaces. If a name comes twice
/// in an inner object, the last value wins, as in MSBuild.
class ObjectWriter {
public:
    void Begin(std::wstring_view name);
    void Add(std::wstring_view name, std::wstring_view value);
    void End();
    /// Closes the outer object and returns the text.
    std::wstring Finish();

private:
    std::wstring text_;
    std::vector<std::pair<std::wstring, std::wstring>> members_;
    bool first_ = true;
};

/// A value that was read.
struct Value {
    enum class Type { Null, Boolean, Number, String, Array, Object };
    Type type = Type::Null;
    double number = 0; ///< 1 for true.
    std::wstring text;
    std::vector<std::pair<std::wstring, Value>> members; ///< Of an object; those of an array have no name.

    /// The member of an object, or null.
    const Value* Find(std::wstring_view name) const;
    /// The text of a member; empty if it is missing or no string.
    std::wstring Text(std::wstring_view name) const;
    /// The number in a member; 0 if it is missing or no number.
    double Number(std::wstring_view name) const;
};

/// Reads a JSON text, such as an answer from the network. Returns nothing if it is not valid or
/// nested too deeply.
std::optional<Value> Parse(std::wstring_view text);

} // namespace json
