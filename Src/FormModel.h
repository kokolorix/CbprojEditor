#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Dfm.h"
#include "TextFile.h"
#include "Vcl.h"

/// A form as the designer shows it: the components of its file together with those that it inherits.
///
/// A form that derives from another one stores only what differs, and so does a frame on a form. The rest
/// is in the form files of the ancestors.
namespace form {

/// A form file that was read.
struct Document {
    std::filesystem::path path;
    std::string bytes; ///< Of the file, for a change.
    TextFile file;     ///< Its text is what the objects refer to.
    std::unique_ptr<dfm::Object> root;
};

struct Component {
    std::wstring name;
    std::wstring className;
    const vcl::Class* type = nullptr; ///< Of the VCL, or what it derives from; nullptr if that is unknown.
    const vcl::Class* like = nullptr; ///< Likewise, or a guess by the name; may be nullptr.
    bool control = false;             ///< Has a place on the form, unlike a timer.
    const dfm::Object* own = nullptr; ///< In the file itself; nullptr if all of it is inherited.
    std::vector<const dfm::Object*> layers; ///< Own, if there is one, then those of the ancestors, the nearest first.
    Component* parent = nullptr;
    std::vector<std::unique_ptr<Component>> children;

    /// What the file or the nearest ancestor sets.
    const dfm::Property* Find(std::wstring_view property) const;
    /// Only what an ancestor sets.
    const dfm::Property* Inherited(std::wstring_view property) const;
    bool Is(std::wstring_view ancestor) const { return like && like->Is(ancestor); }

    // The value of a property, or the default if it is not set or of another kind.
    long long Integer(std::wstring_view property, long long standard) const;
    bool Boolean(std::wstring_view property, bool standard) const;
    std::wstring Text(std::wstring_view property) const;                                ///< Of a string.
    std::wstring Name(std::wstring_view property, std::wstring_view standard = {}) const; ///< Of a name or a number.
    bool Has(std::wstring_view property, std::wstring_view element, bool standard) const; ///< In a set.
    std::vector<std::wstring> Strings(std::wstring_view property) const;                ///< Of a list of strings.
};

using Path = std::vector<std::wstring>; ///< The names from the root to a component, see Model::PathOf().
using Components = std::vector<const Component*>;

/// Finds the form file of a class that is named in the header of another form; nothing if there is none.
///
/// @param include  As in the header, such as "..\Base\BaseFm.h".
using FindHeader = std::function<std::optional<std::filesystem::path>(const std::filesystem::path& from,
                                                                      const std::wstring& include)>;
/// The current bytes of a file; false if it cannot be read.
using ReadBytes = std::function<bool(const std::filesystem::path& file, std::string& bytes)>;

/// A method that a form can use for its events.
struct Method {
    std::wstring name;
    std::vector<std::wstring> parameters; ///< Their types in C++, such as "TObject *".
    std::wstring result;
    std::wstring className; ///< Which has it, the form's own one or an ancestor.
};

struct Model {
    std::shared_ptr<Document> document;               ///< The file itself.
    std::vector<std::shared_ptr<Document>> ancestors; ///< Everything else that was read for it.
    std::unique_ptr<Component> root;
    std::wstring missing;           ///< The class whose form file was not found; empty if nothing is missing.
    std::vector<Method> methods;    ///< Of the class and of its ancestors, by name.
    std::vector<std::wstring> ancestorNames; ///< The classes it derives from, up to one of the VCL.

    /// The names from the root to the component, by which it is found again after a change.
    static std::vector<std::wstring> PathOf(const Component& component);
    Component* FindPath(const std::vector<std::wstring>& path) const;
    /// The component of the file whose text contains the place, the innermost one.
    const Component* At(size_t position) const;
};

/// Reads the form from its bytes, with the ancestors. Throws dfm::Error with the reason if its own text is
/// no form.
Model Load(const std::filesystem::path& path, const std::string& bytes, const FindHeader& find, const ReadBytes& read);

/// Whether the header or one that it includes declares a class.
bool KnowsClass(const std::filesystem::path& header, const std::wstring& className, const FindHeader& find,
                const ReadBytes& read);

/// All components below one, itself first.
void ForEach(const Component& component, const std::function<void(const Component&)>& take);

} // namespace form
