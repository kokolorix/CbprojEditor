#pragma once

#include <windows.h>

#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "DfmEdit.h"
#include "FormModel.h"

/// The properties and events of a component or of an item in one of its collections, as the Object Inspector
/// of C++Builder shows them, and how a value that the user enters gets into the text of the form.
namespace form {

/// What is selected: a component, or below it an item of a collection.
struct Selection {
    std::vector<std::wstring> path; ///< See Model::PathOf().
    std::vector<std::pair<std::wstring, size_t>> items; ///< Collection and index, from the outer to the inner one.

    bool operator==(const Selection&) const = default;
};

/// The selection in a model.
struct Target {
    const Component* component = nullptr;
    const dfm::Owner* own = nullptr;     ///< The object or the item in the file itself; nullptr if there is none.
    const dfm::Owner* shown = nullptr;   ///< The item, also one of an ancestor; nullptr for a component.
    const vcl::Class* type = nullptr;    ///< As far as it is known for sure.
    const vcl::Class* like = nullptr;    ///< Likewise, or a guess.
    std::wstring className;

    const dfm::Property* Find(std::wstring_view property) const;
    const dfm::Property* Inherited(std::wstring_view property) const;
};

/// The class of an item in a collection. For an item of an action bar it depends on its CommandStyle.
///
/// @param owner  What has the collection; may be nullptr.
const vcl::Class* ItemClass(const vcl::Class* owner, std::wstring_view collection, const dfm::Owner& item);

/// Without a component if the selection does not exist.
Target Resolve(const Model& model, const Selection& selection);

struct Row {
    enum class Editor {
        None,
        Text,
        List,    ///< One of the choices, or typed.
        Check,   ///< True or False.
        Strings, ///< Several lines, in a dialog.
    };
    std::wstring name;    ///< What is shown.
    std::wstring path;    ///< In the form file, such as "Font.Color".
    std::wstring element; ///< Of a set, if the row stands for one.
    std::wstring value;
    int level = 0;
    bool expandable = false;
    bool expanded = false;
    bool own = false;       ///< The file itself sets it.
    bool inherited = false; ///< An ancestor sets it.
    bool readOnly = false;
    bool checked = false;
    Editor editor = Editor::None;
    std::vector<std::wstring> choices;
    std::optional<COLORREF> color;
    const vcl::Type* type = nullptr;
};

/// The rows for one page.
///
/// @param expanded  The paths of the rows that are open.
std::vector<Row> Rows(const Model& model, const Target& target, bool events, const std::set<std::wstring>& expanded);
/// The rows that all of the components have. A value that is not the same everywhere is empty.
std::vector<Row> CommonRows(const Model& model, const Components& components, bool events, const std::set<std::wstring>& expanded);
/// The row for the same property among other ones, or nullptr.
const Row* FindRow(const std::vector<Row>& rows, const Row& like);
/// The rows whose name contains the text, in any letter case, with those above and below them. An empty text keeps all.
std::vector<Row> Filtered(std::vector<Row> rows, const std::wstring& text);
/// Of a list of strings.
std::vector<std::wstring> StringsOf(const Target& target, const Row& row);

/// Changes to one text, which belong together. Without a value the property goes.
struct Assignment {
    std::wstring path;
    std::optional<dfm::MakeValue> value;
};

/// What a value entered for a row stands for. Throws xml::Error if the property cannot have it.
std::vector<Assignment> Enter(const Model& model, const Target& target, const Row& row, const std::wstring& value);
std::vector<Assignment> EnterStrings(const Target& target, const Row& row, const std::vector<std::wstring>& lines);
/// Back to the default, or to what the ancestor sets.
std::vector<Assignment> Reset(const Target& target, const Row& row);

/// The changes to one component or item.
struct Change {
    Selection selection;
    std::vector<Assignment> assignments;
};

/// The new text of the form. If the file has nothing yet of a component that it inherits, that is added.
/// Throws xml::Error.
std::string Apply(const Model& model, std::vector<Change> changes);

} // namespace form
