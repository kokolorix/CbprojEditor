#include "FormModel.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <utility>

#include "Project.h"

namespace form {
namespace {

namespace fs = std::filesystem;
using Kind = dfm::Value::Kind;

constexpr int kMaxAncestors = 32;

/// The declarations of a header, as far as a form needs them.
struct Header {
    struct Class {
        std::wstring name;
        std::wstring base;
        std::vector<Method> methods;
    };
    std::vector<std::wstring> includes;
    std::vector<Class> classes;
};

/// Splits C++ into names, numbers and single characters. Comments are dropped; an #include is one token.
std::vector<std::string> Tokens(const std::string& text)
{
    const auto isWord = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || (c & 0x80); };
    std::vector<std::string> tokens;
    for (size_t i = 0; i < text.size();) {
        const char c = text[i];
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
            i = std::min(text.find('\n', i), text.size());
        } else if (c == '/' && i + 1 < text.size() && text[i + 1] == '*') {
            i = std::min(text.find("*/", i + 2), text.size() - 2) + 2;
        } else if (c == '"' || c == '\'') {
            size_t end = i + 1;
            while (end < text.size() && text[end] != c && text[end] != '\n') {
                end += text[end] == '\\' ? 2 : 1;
            }
            tokens.push_back("\"");
            i = std::min(end, text.size() - 1) + 1;
        } else if (c == '#') { // up to the end of the line
            size_t end = std::min(text.find('\n', i), text.size());
            while (end < text.size() && text[text.find_last_not_of(" \t\r", end - 1)] == '\\') {
                end = std::min(text.find('\n', end + 1), text.size());
            }
            tokens.push_back(text.substr(i, end - i));
            i = end;
        } else if (isWord(c)) {
            size_t end = i;
            while (end < text.size() && isWord(text[end])) {
                ++end;
            }
            tokens.push_back(text.substr(i, end - i));
            i = end;
        } else {
            if (static_cast<unsigned char>(c) > ' ') {
                tokens.emplace_back(1, c);
            }
            ++i;
        }
    }
    return tokens;
}

bool IsWord(const std::string& token)
{
    return std::isalpha(static_cast<unsigned char>(token.front())) || token.front() == '_' || (token.front() & 0x80);
}

/// Reads the list of parameters from behind its bracket on, up to the closing one.
std::vector<std::wstring> ParametersAt(const std::vector<std::string>& tokens, size_t& at)
{
    std::vector<std::wstring> types;
    std::vector<std::string> parameter;
    bool standard = false; // behind "="
    const auto finish = [&] {
        // The last word is the name, unless it is the only one.
        const auto words = std::ranges::count_if(parameter, [](const std::string& t) { return IsWord(t) && t != "const"; });
        if (words > 1 && IsWord(parameter.back())) {
            parameter.pop_back();
        }
        std::string type;
        for (const std::string& token : parameter) {
            if (token != "const") {
                type += (type.empty() || !IsWord(token) || !IsWord(type.substr(type.size() - 1)) ? "" : " ") + token;
            }
        }
        if (!type.empty() && type != "void") {
            types.push_back(FromUtf8(type));
        }
        parameter.clear();
        standard = false;
    };
    for (int depth = 0; at < tokens.size(); ++at) {
        const std::string& token = tokens[at];
        if (token == ")" && depth == 0) {
            break;
        }
        depth += token == "(" || token == "<" ? 1 : token == ")" || token == ">" ? -1 : 0;
        if (token == "," && depth == 0) {
            finish();
        } else if (token == "=") {
            standard = true;
        } else if (!standard) {
            parameter.push_back(token);
        }
    }
    finish();
    return types;
}

/// Reads a class from behind its opening brace on. Only published methods can be used for events; they stand
/// behind __published, or before the first section.
void ReadClass(const std::vector<std::string>& tokens, size_t& at, Header::Class& type)
{
    bool published = true;
    for (int depth = 1; at < tokens.size(); ++at) {
        const std::string& token = tokens[at];
        depth += token == "{" ? 1 : token == "}" ? -1 : 0;
        if (depth == 0) {
            return;
        }
        if (depth > 1) {
            continue;
        }
        if (at + 1 < tokens.size() && tokens[at + 1] == ":" &&
            (token == "__published" || token == "public" || token == "protected" || token == "private")) {
            published = token == "__published";
        } else if (published && token == "__fastcall" && at > 0 && at + 2 < tokens.size() && IsWord(tokens[at + 1]) &&
                   tokens[at + 2] == "(") {
            Method method{FromUtf8(tokens[at + 1]), {}, FromUtf8(tokens[at - 1])};
            at += 3;
            method.parameters = ParametersAt(tokens, at);
            type.methods.push_back(std::move(method));
        }
    }
}

Header ParseHeader(const std::string& bytes)
{
    Header header;
    const std::vector<std::string> tokens = Tokens(DecodeTextFile(bytes).text);
    for (size_t i = 0; i < tokens.size(); ++i) {
        if (tokens[i].front() == '#') {
            const std::string& line = tokens[i];
            const size_t word = line.find_first_not_of(" \t", 1);
            const size_t begin = line.find_first_of("\"<");
            const size_t end = begin == std::string::npos ? begin : line.find_first_of("\">", begin + 1);
            if (word != std::string::npos && line.compare(word, 7, "include") == 0 && end != std::string::npos) {
                header.includes.push_back(FromUtf8(line.substr(begin + 1, end - begin - 1)));
            }
            continue;
        }
        if (tokens[i] != "class" || (i > 0 && (tokens[i - 1] == "enum" || tokens[i - 1] == "<" || tokens[i - 1] == ","))) {
            continue;
        }
        // class [PACKAGE] TName [final] : [public] [Namespace::]TBase [, ...] {
        size_t at = i + 1;
        std::vector<std::string> names;
        while (at < tokens.size() && IsWord(tokens[at])) {
            names.push_back(tokens[at++]);
        }
        std::erase(names, "final");
        if (names.empty() || at >= tokens.size() || tokens[at] != ":") {
            continue; // a declaration only, or without a base class
        }
        Header::Class type;
        type.name = FromUtf8(names.back());
        for (++at; at < tokens.size() && tokens[at] != "," && tokens[at] != "{" && tokens[at] != ";" && tokens[at] != "<"; ++at) {
            if (IsWord(tokens[at])) {
                type.base = FromUtf8(tokens[at]);
            }
        }
        while (at < tokens.size() && tokens[at] != "{" && tokens[at] != ";") {
            ++at;
        }
        if (at < tokens.size() && tokens[at] == "{") {
            ReadClass(tokens, ++at, type);
            header.classes.push_back(std::move(type));
            i = at;
        }
    }
    return header;
}

/// Kept, as the same headers are read for every form; again if the text has changed.
const Header& CachedHeader(const fs::path& path, const std::string& bytes)
{
    struct Entry {
        size_t hash = 0;
        Header header;
    };
    static std::map<std::wstring, Entry> cache;
    const auto [it, added] = cache.try_emplace(path.native());
    if (const size_t hash = TextHash(bytes); added || it->second.hash != hash) {
        it->second = {hash, ParseHeader(bytes)};
    }
    return it->second.header;
}

class Loader {
public:
    Loader(Model& model, const FindHeader& find, const ReadBytes& read) : model_(model), find_(find), read_(read) {}

    /// The components of the form with those of its ancestors.
    std::unique_ptr<Component> Build(const Document& document, bool main)
    {
        const dfm::Object& root = *document.root;
        std::unique_ptr<Component> base;
        std::wstring vclBase; // where the ancestors end
        const fs::path headerPath = fs::path(document.path).replace_extension(L".h");
        const Header* header = HeaderOf(headerPath);
        std::wstring ancestor = header ? BaseOf(*header, root.className, main) : std::wstring();
        if (!ancestor.empty() && !vcl::FindClass(ancestor)) {
            if (main) {
                model_.ancestorNames.push_back(ancestor);
            }
            const std::shared_ptr<Document> next = FindForm(headerPath, *header, ancestor);
            if (next && ++depth_ < kMaxAncestors) {
                base = Build(*next, main);
            } else if (root.kind == dfm::Object::Kind::Inherited && model_.missing.empty()) {
                model_.missing = ancestor;
            }
        } else {
            vclBase = ancestor;
            if (ancestor.empty() && root.kind == dfm::Object::Kind::Inherited && model_.missing.empty()) {
                model_.missing = root.className;
            }
        }
        if (!base) {
            base = std::make_unique<Component>();
            base->type = vclBase.empty() ? nullptr : vcl::FindClass(vclBase);
            base->like = base->type ? base->type : vcl::FindClass(GuessRoot(root));
        }
        Overlay(*base, root, headerPath);
        base->control = !base->Is(L"TDataModule");
        return base;
    }

private:
    const Header* HeaderOf(const fs::path& path)
    {
        const auto [it, added] = headers_.try_emplace(path.native());
        std::string bytes;
        if (added && read_(path, bytes)) {
            it->second = &CachedHeader(path, bytes);
        }
        return it->second;
    }

    /// Follows the declaration of a class to the one of the VCL that it derives from, through the headers.
    const vcl::Class* VclBase(const std::wstring& className, const fs::path& from, int depth = 0)
    {
        if (const vcl::Class* type = vcl::FindClass(className)) {
            return type;
        }
        if (const auto known = bases_.find(className); known != bases_.end()) {
            return known->second;
        }
        const Header* header = depth < kMaxAncestors ? HeaderOf(from) : nullptr;
        if (!header || !unknown_.insert(className + L'|' + from.native()).second) {
            return nullptr;
        }
        const auto declared = [&](const fs::path& path) -> const vcl::Class* {
            const Header* other = HeaderOf(path);
            const auto it = other ? std::ranges::find(other->classes, className, &Header::Class::name)
                                  : std::vector<Header::Class>::const_iterator();
            return other && it != other->classes.end() ? VclBase(it->base, path, depth + 1) : nullptr;
        };
        const vcl::Class* found = declared(from);
        for (size_t i = 0; !found && i < header->includes.size(); ++i) {
            if (const std::optional<fs::path> path = FindInclude(from, header->includes[i])) {
                found = declared(*path);
            }
        }
        if (found) {
            bases_[className] = found;
        }
        return found;
    }

    std::optional<fs::path> FindInclude(const fs::path& from, const std::wstring& include)
    {
        const auto [it, added] = includes_.try_emplace(from.parent_path().native() + L'|' + include);
        if (added) {
            it->second = find_(from, include);
        }
        return it->second;
    }

    /// Follows classes without a form in the same header. The methods of all of them are collected.
    std::wstring BaseOf(const Header& header, std::wstring name, bool main)
    {
        for (int i = 0; i < kMaxAncestors; ++i) {
            const auto it = std::ranges::find(header.classes, name, &Header::Class::name);
            if (it == header.classes.end()) {
                return i == 0 ? L"" : name;
            }
            if (main) {
                for (const Method& method : it->methods) {
                    model_.methods.push_back(method);
                    model_.methods.back().className = it->name;
                }
            }
            name = it->base;
        }
        return name;
    }

    /// The form of a class is next to one of the headers that this header includes.
    std::shared_ptr<Document> FindForm(const fs::path& from, const Header& header, const std::wstring& className)
    {
        if (const auto known = forms_.find(className); known != forms_.end()) {
            return known->second;
        }
        std::shared_ptr<Document>& result = forms_[className];
        for (const std::wstring& include : header.includes) {
            const std::optional<fs::path> path = FindInclude(from, include);
            if (!path) {
                continue;
            }
            auto document = std::make_shared<Document>();
            document->path = fs::path(*path).replace_extension(L".dfm");
            if (!read_(document->path, document->bytes) || dfm::IsBinary(document->bytes)) {
                continue;
            }
            document->file = DecodeTextFile(document->bytes);
            try {
                document->root = dfm::Parse(document->file.text);
            } catch (const dfm::Error&) {
                continue;
            }
            if (EqualNoCase(document->root->className, className)) {
                model_.ancestors.push_back(document);
                result = std::move(document);
                break;
            }
        }
        return result;
    }

    static std::wstring GuessRoot(const dfm::Object& root)
    {
        if (root.Find(L"OldCreateOrder") && !root.Find(L"Caption") && !root.Find(L"ClientWidth") && !root.Find(L"Color")) {
            return L"TDataModule";
        }
        const bool form = root.Find(L"ClientWidth") || root.Find(L"Caption") || root.Find(L"PixelsPerInch") ||
                          root.Find(L"BorderStyle") || root.Find(L"OldCreateOrder");
        const bool anyControl = std::ranges::any_of(root.children, [](const auto& child) {
            return child->Find(L"TabOrder") || (child->Find(L"Width") && child->Find(L"Height"));
        });
        return form ? L"TForm" : root.Find(L"TabOrder") || anyControl || root.children.empty() ? L"TFrame" : L"TDataModule";
    }

    void Describe(Component& component, const fs::path& header)
    {
        if (!component.type) {
            component.type = VclBase(component.className, header);
        }
        // A component of someone else that has a size is a control.
        component.control = component.type ? component.type->Is(L"TControl")
                                           : component.like ? component.like->Is(L"TControl")
                                                            : component.Find(L"Width") && component.Find(L"Height");
        if (component.type) {
            component.like = component.type;
        } else if (!component.like) {
            component.like = vcl::GuessClass(component.className, component.control);
        }
    }

    /// Puts what a file sets over what the ancestors have.
    ///
    /// @param header  Of the form that the object is from.
    void Overlay(Component& component, const dfm::Object& object, const fs::path& header)
    {
        component.layers.insert(component.layers.begin(), &object);
        component.name      = object.name;
        component.className = object.className;
        for (const std::unique_ptr<dfm::Object>& child : object.children) {
            const auto known = std::ranges::find_if(component.children, [&child](const auto& other) {
                return !child->name.empty() && EqualNoCase(other->name, child->name);
            });
            std::unique_ptr<Component> target;
            size_t place = component.children.size();
            if (known != component.children.end() && child->kind != dfm::Object::Kind::Object) {
                target = std::move(*known);
                place  = static_cast<size_t>(known - component.children.begin());
                component.children.erase(known);
            } else if (child->kind == dfm::Object::Kind::Inline) {
                target = BuildFrame(*child);
            } else {
                target = std::make_unique<Component>();
            }
            target->parent = &component;
            Overlay(*target, *child, header);
            Describe(*target, header);
            if (child->index && *child->index >= 0) {
                place = PlaceOf(component, *child->index, target->control);
            }
            place = std::min(place, component.children.size());
            component.children.insert(component.children.begin() + static_cast<ptrdiff_t>(place), std::move(target));
        }
    }

    /// The number counts all children, and the controls come before the others.
    static size_t PlaceOf(const Component& parent, int index, bool control)
    {
        if (!control) {
            index = std::max(0, index - static_cast<int>(std::ranges::count(parent.children, true, [](const auto& child) {
                                         return child->control;
                                     })));
        }
        int seen = 0;
        for (size_t i = 0; i < parent.children.size(); ++i) {
            if (parent.children[i]->control == control && seen++ == index) {
                return i;
            }
        }
        return parent.children.size();
    }

    /// The content of a frame from its own file.
    std::unique_ptr<Component> BuildFrame(const dfm::Object& object)
    {
        // The header of any form read so far may include the one of the frame.
        for (const std::shared_ptr<Document>& document : Documents()) {
            const fs::path path = fs::path(document->path).replace_extension(L".h");
            const Header* header = HeaderOf(path);
            if (!header) {
                continue;
            }
            const std::shared_ptr<Document> frame = FindForm(path, *header, object.className);
            if (frame && ++depth_ < kMaxAncestors) {
                std::unique_ptr<Component> built = Build(*frame, false);
                if (!built->like) {
                    built->like = vcl::FindClass(L"TFrame");
                }
                return built;
            }
            if (!frame) {
                forms_.erase(object.className); // another header may know it
            }
        }
        auto component = std::make_unique<Component>();
        component->like = vcl::FindClass(L"TFrame");
        return component;
    }

    std::vector<std::shared_ptr<Document>> Documents() const
    {
        std::vector<std::shared_ptr<Document>> all{model_.document};
        all.insert(all.end(), model_.ancestors.begin(), model_.ancestors.end());
        return all;
    }

    Model& model_;
    const FindHeader& find_;
    const ReadBytes& read_;
    std::map<std::wstring, const Header*> headers_;            ///< By path; nullptr if there is none.
    std::map<std::wstring, const vcl::Class*> bases_;          ///< What VclBase() has found.
    std::set<std::wstring> unknown_;                          ///< Where it has looked already.
    std::map<std::wstring, std::optional<fs::path>> includes_;
    std::map<std::wstring, std::shared_ptr<Document>> forms_; ///< By class; empty if it was not found.
    int depth_ = 0;
};

/// The objects of the file itself, which the components refer to.
void CollectOwn(const dfm::Object& object, std::set<const dfm::Object*>& own)
{
    own.insert(&object);
    for (const auto& child : object.children) {
        CollectOwn(*child, own);
    }
}

void MarkOwn(Component& component, const std::set<const dfm::Object*>& own)
{
    if (!component.layers.empty() && own.contains(component.layers.front())) {
        component.own = component.layers.front();
    }
    for (const auto& child : component.children) {
        child->parent = &component;
        MarkOwn(*child, own);
    }
}

} // namespace

const dfm::Property* Component::Find(std::wstring_view property) const
{
    for (const dfm::Object* layer : layers) {
        if (const dfm::Property* found = layer->Find(property)) {
            return found;
        }
    }
    return nullptr;
}

const dfm::Property* Component::Inherited(std::wstring_view property) const
{
    for (const dfm::Object* layer : layers) {
        if (layer != own) {
            if (const dfm::Property* found = layer->Find(property)) {
                return found;
            }
        }
    }
    return nullptr;
}

long long Component::Integer(std::wstring_view property, long long standard) const
{
    const dfm::Property* found = Find(property);
    return found && found->value.kind == Kind::Integer ? found->value.number : standard;
}

bool Component::Boolean(std::wstring_view property, bool standard) const
{
    const dfm::Property* found = Find(property);
    return found && found->value.kind == Kind::Name ? EqualNoCase(found->value.text, L"True") : standard;
}

std::wstring Component::Text(std::wstring_view property) const
{
    const dfm::Property* found = Find(property);
    return found && found->value.kind == Kind::String ? found->value.text : std::wstring();
}

std::wstring Component::Name(std::wstring_view property, std::wstring_view standard) const
{
    const dfm::Property* found = Find(property);
    return found && (found->value.kind == Kind::Name || found->value.kind == Kind::Integer) ? found->value.text
                                                                                          : std::wstring(standard);
}

bool Component::Has(std::wstring_view property, std::wstring_view element, bool standard) const
{
    const dfm::Property* found = Find(property);
    if (!found || found->value.kind != Kind::Set) {
        return standard;
    }
    return std::ranges::any_of(found->value.values,
                               [element](const dfm::Value& value) { return EqualNoCase(value.text, element); });
}

std::vector<std::wstring> Component::Strings(std::wstring_view property) const
{
    std::vector<std::wstring> lines;
    const dfm::Property* found = Find(std::wstring(property) + L".Strings");
    if (found && found->value.kind == Kind::List) {
        for (const dfm::Value& value : found->value.values) {
            lines.push_back(value.text);
        }
    }
    return lines;
}

std::vector<std::wstring> Model::PathOf(const Component& component)
{
    std::vector<std::wstring> path;
    for (const Component* at = &component; at->parent; at = at->parent) {
        if (!at->name.empty()) {
            path.push_back(at->name);
            continue;
        }
        const auto it = std::ranges::find_if(at->parent->children, [at](const auto& child) { return child.get() == at; });
        path.push_back(L"#" + std::to_wstring(it - at->parent->children.begin()));
    }
    std::ranges::reverse(path);
    return path;
}

Component* Model::FindPath(const std::vector<std::wstring>& path) const
{
    Component* at = root.get();
    for (const std::wstring& name : path) {
        if (!at) {
            return nullptr;
        }
        Component* next = nullptr;
        for (size_t i = 0; i < at->children.size(); ++i) {
            Component& child = *at->children[i];
            if (child.name.empty() ? L"#" + std::to_wstring(i) == name : EqualNoCase(child.name, name)) {
                next = &child;
                break;
            }
        }
        at = next;
    }
    return at;
}

const Component* Model::At(size_t position) const
{
    const Component* best = root.get();
    ForEach(*root, [&](const Component& component) {
        if (component.own && component.own->span.begin <= position && position < component.own->span.end &&
            (!best->own || component.own->span.begin >= best->own->span.begin)) {
            best = &component;
        }
    });
    return best;
}

Model Load(const fs::path& path, const std::string& bytes, const FindHeader& find, const ReadBytes& read)
{
    if (dfm::IsBinary(bytes)) {
        throw dfm::Error(L"This form is stored in binary form. Open it in C++Builder and choose Text DFM in the "
                         L"context menu of the form to make it a text",
                         0);
    }
    Model model;
    model.document = std::make_shared<Document>();
    model.document->path  = path;
    model.document->bytes = bytes;
    model.document->file  = DecodeTextFile(bytes);
    if (!model.document->file.error.empty()) {
        throw xml::Error(model.document->file.error);
    }
    model.document->root = dfm::Parse(model.document->file.text);

    Loader loader(model, find, read);
    model.root = loader.Build(*model.document, true);
    std::set<const dfm::Object*> own;
    CollectOwn(*model.document->root, own);
    MarkOwn(*model.root, own);

    std::ranges::stable_sort(model.methods, [](const Method& a, const Method& b) {
        return CompareStringOrdinal(a.name.c_str(), -1, b.name.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    });
    const auto [first, last] = std::ranges::unique(model.methods, {}, &Method::name);
    model.methods.erase(first, last);
    return model;
}

bool KnowsClass(const std::filesystem::path& header, const std::wstring& className, const FindHeader& find,
                const ReadBytes& read)
{
    constexpr size_t kMaxHeaders = 500;
    std::vector<fs::path> headers{header};
    for (size_t i = 0; i < headers.size() && headers.size() < kMaxHeaders; ++i) {
        std::string bytes;
        if (!read(headers[i], bytes)) {
            continue;
        }
        const Header& content = CachedHeader(headers[i], bytes);
        if (std::ranges::find(content.classes, className, &Header::Class::name) != content.classes.end()) {
            return true;
        }
        for (const std::wstring& include : content.includes) {
            const std::optional<fs::path> path = find(headers[i], include);
            if (path && std::ranges::find(headers, *path) == headers.end()) {
                headers.push_back(*path);
            }
        }
    }
    return false;
}

void ForEach(const Component& component, const std::function<void(const Component&)>& take)
{
    take(component);
    for (const auto& child : component.children) {
        ForEach(*child, take);
    }
}

} // namespace form
