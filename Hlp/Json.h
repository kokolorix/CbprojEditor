#pragma once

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

} // namespace json
