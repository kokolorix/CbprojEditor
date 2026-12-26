#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Xml.h"

/// Evaluates the files of C++Builder as MSBuild does before a build: conditions, imports, properties
/// and items. That is the part of the language that these files use. There are no property functions,
/// such as $([System.IO.Path]::...), and an item cannot refer to others; both yield nothing.
namespace msbuild {

struct LessNoCase {
    using is_transparent = void;
    bool operator()(std::wstring_view a, std::wstring_view b) const;
};

/// Values by name, which is not case-sensitive.
using Values = std::map<std::wstring, std::wstring, LessNoCase>;

/// The files read so far, as many projects import the same ones. Can be used from any thread.
class Files {
public:
    /// The root element with all white space, or nullptr if the file is missing or not valid.
    std::shared_ptr<const xml::Node> Get(const std::filesystem::path& file);

private:
    struct Entry {
        std::once_flag once;
        std::shared_ptr<const xml::Node> root;
    };
    std::mutex mutex_;
    std::map<std::wstring, std::shared_ptr<Entry>, LessNoCase> files_;
};

struct Item {
    std::wstring type;
    std::wstring include;
    Values metadata;

    /// Empty if there is none.
    std::wstring Metadata(std::wstring_view name) const;
};

class Evaluation {
public:
    /// @param globals  Properties that the files cannot change.
    /// @param items    Whether the items matter.
    Evaluation(Files& files, const std::filesystem::path& project, Values globals, bool items);

    /// The value of a property; as in MSBuild one that is not set is an environment variable or empty.
    std::wstring Property(std::wstring_view name) const;
    /// Replaces the properties in a text.
    std::wstring Expand(std::wstring_view text) const;
    std::vector<Item> Items(std::wstring_view type) const;

private:
    class Condition;
    std::wstring Lookup(std::wstring_view name) const;
    std::wstring ExpandEscaped(std::wstring_view text) const;
    bool Holds(const xml::Node& node) const;
    bool Exists(const std::wstring& path) const;
    void EvaluateFile(Files& files, const std::filesystem::path& file);
    void EvaluateChildren(Files& files, const xml::Node& parent);
    void EvaluateItems(const xml::Node& group);

    std::filesystem::path project_;
    std::filesystem::path file_; ///< The one being evaluated.
    Values globals_;
    Values properties_;
    std::vector<std::shared_ptr<const xml::Node>> imported_; ///< Keeps the item groups alive.
    std::vector<const xml::Node*> itemGroups_;
    std::vector<Item> items_;
};

/// Replaces "%3B" by the character.
std::wstring Unescape(std::wstring text);

/// The entries of a list with semicolons, without space around them; empty ones are left out.
std::vector<std::wstring> SplitList(std::wstring_view text, wchar_t separator = L';');

} // namespace msbuild
