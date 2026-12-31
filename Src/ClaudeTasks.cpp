#include "ClaudeTasks.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <map>

#include "Json.h"
#include "TextFile.h"

namespace claude {

namespace {

namespace fs = std::filesystem;
using refactoring::FileChange;
using refactoring::Lines;
using symbols::FileSymbols;
using symbols::Reference;
using symbols::Symbol;

constexpr int kMaxTokens      = 32000;
constexpr size_t kMaxQuestion = 600 * 1024; ///< Bytes of code, about 200,000 tokens.
constexpr size_t kMaxContext  = 200 * 1024; ///< Bytes of another file.
constexpr size_t kMaxPlaces   = 400;
constexpr size_t kLinesBefore = 6;          ///< Of a call, for the types of its variables.
constexpr size_t kLinesAfter  = 2;

constexpr char kRules[] =
    "You are part of an editor for C++Builder projects and work for an experienced C++ developer. The code is compiled with "
    "the compilers of C++Builder, so __fastcall, __published, __property, __closure, PACKAGE and TObject* Sender are normal. "
    "Your answer goes into the files without anyone rewriting it: keep the style, the indentation and the naming of the "
    "code around it, and use only features of the language that the code already uses. ";

std::string Narrow(const fs::path& path)
{
    return ToUtf8(path.filename().native());
}

size_t SkipSpaces(std::string_view text, size_t at)
{
    return std::min(text.find_first_not_of(" \t\r\n", at), text.size());
}

/// The place behind the bracket that closes the one at this place; the end of the text if there is none.
size_t AfterBracket(std::string_view code, size_t open)
{
    int depth = 0;
    for (size_t i = open; i < code.size(); ++i) {
        depth += code[i] == '(' || code[i] == '[' || code[i] == '{' ? 1 : 0;
        if ((code[i] == ')' || code[i] == ']' || code[i] == '}') && --depth <= 0) {
            return i + 1;
        }
    }
    return code.size();
}

/// Where the statement or declaration with this place begins.
size_t StatementBegin(std::string_view code, size_t at)
{
    const size_t before = at == 0 ? code.npos : code.find_last_of(";{}", at - 1);
    size_t begin = SkipSpaces(code, before == code.npos ? 0 : before + 1);
    for (const std::string_view access : {"public:", "protected:", "private:", "__published:"}) {
        if (code.substr(begin).starts_with(access)) {
            begin = SkipSpaces(code, begin + access.size());
        }
    }
    return std::min(begin, at);
}

/// The head of a function, without the initializers of a constructor.
std::pair<size_t, size_t> HeadOf(std::string_view code, size_t name)
{
    const size_t begin = StatementBegin(code, name);
    size_t end = std::min(code.find('(', name), code.size());
    end = AfterBracket(code, end);
    for (; end < code.size() && code[end] != ';' && code[end] != '{' && code[end] != ':'; ++end) {
    }
    while (end > begin && std::string_view(" \t\r\n").find(code[end - 1]) != std::string_view::npos) {
        --end;
    }
    return {begin, end};
}

bool IsBlank(std::string_view text)
{
    return text.find_first_not_of(" \t\r\n") == text.npos;
}

std::string_view Trimmed(std::string_view text)
{
    const size_t begin = text.find_first_not_of(" \t\r\n");
    return begin == text.npos ? std::string_view() : text.substr(begin, text.find_last_not_of(" \t\r\n") + 1 - begin);
}

std::string IndentOf(std::string_view line)
{
    return std::string(line.substr(0, std::min(line.find_first_not_of(" \t"), line.size())));
}

bool IsDoxygen(std::string_view comment)
{
    return (comment.starts_with("///") && !comment.starts_with("////")) || comment.starts_with("//!") ||
           comment.starts_with("/*!") || (comment.starts_with("/**") && !comment.starts_with("/***") && comment != "/**/");
}

/// The number of lines with comments directly before a line, and how many of these at the end belong to a Doxygen comment.
struct CommentsAbove {
    size_t all = 0;
    size_t doxygen = 0;
};

CommentsAbove CommentsBefore(const Lines& lines, const Lines& code, size_t line)
{
    CommentsAbove result;
    size_t first = line;
    while (first > 0 && !IsBlank(lines.Text(first - 1)) && IsBlank(code.Text(first - 1)) &&
           !Trimmed(lines.Text(first - 1)).starts_with('#')) {
        --first;
    }
    result.all = line - first;
    for (size_t i = first; i < line; ++i) {
        const std::string_view text = Trimmed(lines.Text(i));
        const bool block = text.starts_with("/*");
        if (IsDoxygen(text) || block) {
            size_t last = i;
            while (block && last + 1 < line && Trimmed(lines.Text(last)).find("*/") == text.npos) {
                ++last;
            }
            if (IsDoxygen(text)) {
                while (!block && last + 1 < line && IsDoxygen(Trimmed(lines.Text(last + 1)))) {
                    ++last;
                }
                if (last + 1 == line) {
                    result.doxygen = line - i;
                    break;
                }
            }
            i = last;
        }
    }
    return result;
}

std::string Numbered(const Lines& lines, size_t first, size_t last)
{
    std::string text;
    for (size_t line = first; line <= last && line < lines.Count(); ++line) {
        text += std::format("{}: ", line + 1);
        text += lines.Text(line);
        text += '\n';
    }
    return text;
}

json::Value ReadAnswer(const std::string& answer)
{
    std::optional<json::Value> value = json::Parse(FromUtf8(answer));
    if (!value || value->type != json::Value::Type::Object) {
        throw std::wstring(L"The answer of Claude cannot be read.");
    }
    return std::move(*value);
}

const std::vector<std::pair<std::wstring, json::Value>>& Items(const json::Value& value, std::wstring_view name)
{
    static const std::vector<std::pair<std::wstring, json::Value>> none;
    const json::Value* items = value.Find(name);
    return items && items->type == json::Value::Type::Array ? items->members : none;
}

/// What the user wants beyond the task; empty if there is nothing.
std::string AddRemark(const std::string& input)
{
    return Trimmed(input).empty() ? std::string() : "\n<request_of_the_user>\n" + input + "\n</request_of_the_user>\n";
}

void CheckSize(const std::string& text)
{
    if (text.size() > kMaxQuestion) {
        throw std::wstring(L"That is too much code for one question.");
    }
}

Request NewRequest(std::string system, std::string text, std::string schema)
{
    CheckSize(text);
    Request request;
    request.system    = std::move(system);
    request.text      = std::move(text);
    request.schema    = std::move(schema);
    request.maxTokens = kMaxTokens;
    return request;
}

} // namespace

// --- Signature ---

SignatureTask::SignatureTask(const symbols::Snapshot& snapshot, symbols::Unsaved unsaved, const fs::path& path,
                             std::string_view text, size_t position, refactoring::ReadText read)
    : read_(std::move(read))
{
    const auto own = symbols::Parse(path, text);
    const auto declared = std::ranges::find_if(own->symbols, [&](const Symbol& symbol) {
        return symbol.kind == Symbol::Kind::Function && position >= symbol.at && position <= symbol.at + symbol.name.size();
    });
    const Symbol* function = declared != own->symbols.end() ? &*declared : nullptr;
    if (!function) {
        subject_ = symbols::SubjectAt(snapshot, unsaved, path, text, position);
        if (subject_.word.empty() || subject_.kind != Symbol::Kind::Function || subject_.keys.empty()) {
            function = refactoring::FunctionAt(*own, position);
            if (!function) {
                throw std::wstring(L"There is no function at the caret.");
            }
        }
    }
    if (function) {
        if (function->name.starts_with('~')) {
            throw std::wstring(L"The signature of a destructor cannot change.");
        }
        subject_ = symbols::SubjectAt(snapshot, unsaved, path, text, function->at);
        if (subject_.word.empty()) {
            throw std::wstring(L"There is no function at the caret.");
        }
        if (subject_.kind != Symbol::Kind::Function) { // the class, so only its calls count
            constructor_   = true;
            subject_.label = function->Label();
        }
        const auto [begin, end] = HeadOf(symbols::CodeOnly(text), function->at);
        declaration_ = text.substr(begin, end - begin);
    }
    if (declaration_.empty()) { // as in the header
        for (const fs::path& file : subject_.files) {
            const std::optional<std::string> other = read_(file);
            const auto parsed = other ? symbols::Parse(file, *other) : nullptr;
            for (const Symbol& symbol : parsed ? parsed->symbols : std::vector<Symbol>()) {
                if (subject_.keys.contains(ToUtf8(symbols::KeyOf(file)) + '|' + symbol.Label()) &&
                    (declaration_.empty() || !symbol.definition)) {
                    const auto [begin, end] = HeadOf(symbols::CodeOnly(*other), symbol.at);
                    declaration_ = other->substr(begin, end - begin);
                }
            }
        }
    }
    declaration_ = refactoring::WithLineEnds(declaration_, "\n");
    refactoring::AddOverrides(snapshot, unsaved, subject_, read_);
}

void SignatureTask::SetReferences(const std::vector<ReferenceSearch::File>& files)
{
    places_.clear();
    forms_.clear();
    uses_ = 0;
    for (const ReferenceSearch::File& file : files) {
        const std::optional<std::string> text = read_(file.path);
        if (!text) {
            continue;
        }
        const std::string code = symbols::CodeOnly(*text);
        const Lines lines(*text);
        const Lines codeLines(code);
        const auto parsed = symbols::Parse(file.path, *text);
        std::vector<Place> places;
        for (const Reference& reference : file.references) {
            if (reference.kind == Reference::Kind::Form) {
                if (forms_.empty() || forms_.back() != file.path) {
                    forms_.push_back(file.path);
                }
                continue;
            }
            if (reference.kind == Reference::Kind::Text || reference.at >= code.size()) {
                continue;
            }
            const size_t after  = SkipSpaces(code, reference.at + subject_.word.size());
            const auto symbol   = std::ranges::find_if(parsed->symbols, [&reference](const Symbol& s) {
                return s.kind == Symbol::Kind::Function && (s.at == reference.at || (s.name.starts_with('~') && s.at + 1 == reference.at));
            });
            const bool declared = symbol != parsed->symbols.end();
            if (constructor_ && !declared) {
                // Of all the uses of the class only those that make an object
                const std::string_view statement = std::string_view(code).substr(0, reference.at);
                const bool made = Trimmed(statement.substr(statement.size() - std::min<size_t>(statement.size(), 40))).ends_with("new");
                size_t next = after;
                while (next < code.size() && (cpp::IsWord(code[next]) || code[next] == ' ' || code[next] == '>')) {
                    ++next;
                }
                if (!made && (next >= code.size() || (code[next] != '(' && code[next] != '{') || code[after] == '{')) {
                    continue;
                }
            }
            if (constructor_ && declared && (symbol->name.starts_with('~'))) {
                continue;
            }
            const size_t nameLine = lines.Of(reference.at);
            size_t first = lines.Of(StatementBegin(code, reference.at));
            size_t last  = nameLine;
            Place place;
            place.path = file.path;
            if (declared) {
                first -= CommentsBefore(lines, codeLines, first).all;
                last = lines.Of(symbol->end > symbol->begin ? symbol->end - 1 : HeadOf(code, reference.at).second);
                place.note = symbol->definition ? "definition" : "declaration";
            } else {
                if (after < code.size() && code[after] == '(') {
                    last = lines.Of(std::max(AfterBracket(code, after), size_t{1}) - 1);
                }
                first = std::max(first, nameLine > 40 ? nameLine - 40 : 0); // not all of a long list
                first -= std::min(first, kLinesBefore);
                last = std::min(last + kLinesAfter, lines.Count() - 1);
                place.note = reference.certain ? "use" : "perhaps a use, as its object has an unknown type";
                ++uses_;
            }
            place.begin = lines.Begin(first);
            place.end   = lines.Next(last);
            if (!places.empty() && place.begin < places.back().end) { // together, so that no line is there twice
                Place& previous = places.back();
                previous.end = std::max(previous.end, place.end);
                if (previous.note.find(place.note) == std::string::npos) {
                    previous.note += ", " + place.note;
                }
            } else {
                places.push_back(std::move(place));
            }
        }
        std::ranges::move(places, std::back_inserter(places_));
    }
}

std::wstring SignatureTask::Summary() const
{
    if (places_.empty()) {
        return L"The function was not found in the files.";
    }
    std::vector<fs::path> files;
    for (const Place& place : places_) {
        if (std::ranges::find(files, place.path) == files.end()) {
            files.push_back(place.path);
        }
    }
    return std::format(L"{} in {}. Change the declaration and ask Claude to adapt them.",
                       uses_ == 1 ? std::wstring(L"One use") : std::format(L"{} uses", uses_),
                       files.size() == 1 ? files.front().filename().wstring() : std::format(L"{} files", files.size()));
}

Request SignatureTask::Ask(const std::string& input) const
{
    if (Trimmed(input).empty() || Trimmed(input) == Trimmed(declaration_)) {
        throw std::wstring(L"Change the declaration first.");
    }
    if (places_.empty()) {
        throw std::wstring(L"The function was not found in the files.");
    }
    if (places_.size() > kMaxPlaces) {
        throw std::format(L"The function is used in {} places, which are too many for one question.", places_.size());
    }
    std::string text = "The function " + subject_.label + " is declared as\n<old>\n" + declaration_ +
                       "\n</old>\nand is to become\n<new>\n" + input +
                       "\n</new>\nIf the new text is no declaration, it says in words what is to change.\n";
    for (size_t i = 0; i < places_.size(); ++i) {
        const Place& place = places_[i];
        const std::optional<std::string> file = read_(place.path);
        if (!file || place.end > file->size()) {
            throw place.path.filename().wstring() + L" has changed in the meantime.";
        }
        text += std::format("\n<place number=\"{}\" file=\"{}\" line=\"{}\" contains=\"{}\">\n", i + 1, Narrow(place.path),
                            Lines(*file).Of(place.begin) + 1, place.note) +
                refactoring::WithLineEnds(std::string_view(*file).substr(place.begin, place.end - place.begin), "\n") +
                "</place>\n";
    }
    return NewRequest(
        std::string(kRules) +
            "Task: change the signature of a function. You get all places with its declarations, its definitions with their "
            "bodies, overrides in other classes and its uses. Change them so that the program still compiles and does the "
            "same as before: adapt the parameters, reorder or drop the arguments of the calls, pass a sensible value for a "
            "new parameter that has no default, use a renamed parameter in the body, and adapt Doxygen comments that name "
            "the parameters. Default arguments stay in the declaration only. Leave alone what is another function with the "
            "same name. If a value for a new parameter is a guess, or something outside of these places must change, say so "
            "in the remark; otherwise the remark is empty.\n"
            "Each edit replaces the text \"old\", which must be exactly as it is in the place, with its line breaks, and be "
            "there only once, by the text \"new\". Keep \"old\" as short as that allows, and never let two edits overlap.",
        std::move(text),
        R"({"type":"object","additionalProperties":false,"required":["edits","remark"],"properties":{"edits":{"type":"array","items":{"type":"object","additionalProperties":false,"required":["place","old","new"],"properties":{"place":{"type":"integer","description":"The number of the place"},"old":{"type":"string"},"new":{"type":"string"}}}},"remark":{"type":"string","description":"In one or two sentences, or empty"}}})");
}

std::vector<FileChange> SignatureTask::Read(const std::string& answer, std::wstring& remark) const
{
    const json::Value value = ReadAnswer(answer);
    remark = value.Text(L"remark");
    struct Part {
        size_t begin;
        size_t end;
        std::string text;
    };
    std::map<fs::path, std::vector<Part>> parts;
    std::map<fs::path, std::string> texts;
    for (const auto& [name, edit] : Items(value, L"edits")) {
        const double number = edit.Number(L"place");
        if (number < 1 || number > static_cast<double>(places_.size())) {
            throw std::wstring(L"Claude has changed a place that does not exist.");
        }
        const Place& place = places_[static_cast<size_t>(number) - 1];
        std::string& text = texts[place.path];
        if (text.empty()) {
            text = read_(place.path).value_or(std::string());
        }
        if (place.end > text.size()) {
            throw place.path.filename().wstring() + L" has changed in the meantime.";
        }
        const std::string_view lines = std::string_view(text).substr(place.begin, place.end - place.begin);
        const std::string lineEnd = refactoring::LineEndOf(lines);
        const std::string before  = refactoring::WithLineEnds(ToUtf8(edit.Text(L"old")), lineEnd);
        const std::string after   = refactoring::WithLineEnds(ToUtf8(edit.Text(L"new")), lineEnd);
        const size_t at = before.empty() ? lines.npos : lines.find(before);
        if (at == lines.npos || lines.find(before, at + 1) != lines.npos) {
            throw std::format(L"Claude has changed a text that is not there exactly once in {}: {}",
                              place.path.filename().wstring(), FromUtf8(Trimmed(before)));
        }
        if (before != after) {
            parts[place.path].push_back({place.begin + at, place.begin + at + before.size(), after});
        }
    }
    std::vector<FileChange> changes;
    for (auto& [path, list] : parts) {
        std::ranges::sort(list, {}, &Part::begin);
        const std::string& text = texts[path];
        std::string after;
        size_t done = 0;
        for (const Part& part : list) {
            if (part.begin < done) {
                throw std::wstring(L"Claude has changed the same text twice.");
            }
            after.append(text, done, part.begin - done);
            after += part.text;
            done = part.end;
        }
        after.append(text, done);
        changes.push_back({path, text, std::move(after)});
    }
    if (!forms_.empty()) {
        remark += (remark.empty() ? L"" : L" ") + forms_.front().filename().wstring() +
                  L" names the function, and an event handler must keep the parameters of its event.";
    }
    return changes;
}

// --- Extract ---

ExtractTask::ExtractTask(const symbols::Snapshot& snapshot, const fs::path& path, std::string text, size_t begin, size_t end,
                         refactoring::ReadText read)
    : path_(path), text_(std::move(text))
{
    // Without the spaces around it, which stay where they are
    while (begin < end && IsBlank(std::string_view(text_).substr(begin, 1))) {
        ++begin;
    }
    while (end > begin && IsBlank(std::string_view(text_).substr(end - 1, 1))) {
        --end;
    }
    if (begin == end) {
        throw std::wstring(L"Select the code that is to become a function first.");
    }
    selection_ = {begin, end};
    const auto file = symbols::Parse(path, text_);
    const Symbol* function = refactoring::FunctionAt(*file, begin);
    const size_t body = function ? symbols::CodeOnly(text_).find('{', function->at) : text_.npos;
    if (!function || end >= function->end || body == text_.npos || begin <= body) {
        throw std::wstring(L"The selection must be inside of one function.");
    }
    function_ = {function->begin, function->end};
    const std::string scope(function->scope);
    const auto isClass = [&scope](const Symbol& symbol) {
        const std::string full = symbol.Full();
        return symbol.kind == Symbol::Kind::Class && symbol.end > symbol.begin &&
               (full == scope || full.ends_with("::" + scope));
    };
    const auto around = std::ranges::find_if(file->symbols, [&](const Symbol& symbol) {
        return symbol.kind == Symbol::Kind::Class && symbol.begin < function->begin && symbol.end >= function->end;
    });
    if (around != file->symbols.end()) {
        inClass_ = true;
        class_   = around->name;
        return;
    }
    if (scope.empty()) {
        return;
    }
    // The class is usually in the header of the same name.
    const std::string name = scope.substr(scope.rfind(':') + 1); // npos + 1 is 0
    std::vector<fs::path> files{path};
    if (const std::optional<fs::path> other = symbols::OtherFile(snapshot, path)) {
        files.push_back(*other);
    }
    for (const symbols::Snapshot::Entry& entry : snapshot.Find(name)) {
        if (entry.symbol->kind == Symbol::Kind::Class) {
            files.push_back(entry.file->path);
        }
    }
    for (const fs::path& candidate : files) {
        const std::optional<std::string> other = candidate == path ? std::optional(text_) : read(candidate);
        const auto parsed = other ? symbols::Parse(candidate, *other) : nullptr;
        if (!parsed) {
            continue;
        }
        const auto found = std::ranges::find_if(parsed->symbols, isClass);
        if (found != parsed->symbols.end()) {
            class_       = scope;
            header_      = candidate;
            headerText_  = *other;
            declaration_ = {found->begin, found->end};
            return;
        }
    }
}

Request ExtractTask::Ask(const std::string& input) const
{
    const Lines lines(text_);
    const size_t begin = lines.Begin(lines.Of(function_.begin));
    std::string text = "<file name=\"" + Narrow(path_) + "\">\n" + text_.substr(0, begin) + "<function>\n" +
                       text_.substr(begin, selection_.begin - begin) + "<selection>" +
                       text_.substr(selection_.begin, selection_.end - selection_.begin) + "</selection>" +
                       text_.substr(selection_.end, function_.end - selection_.end) + "\n</function>" +
                       text_.substr(function_.end) + "\n</file>\n";
    if (!header_.empty()) {
        const Lines header(headerText_);
        text += "\n<class name=\"" + class_ + "\" file=\"" + Narrow(header_) + "\">\n" +
                Numbered(header, header.Of(declaration_.begin), header.Of(declaration_.end - 1)) + "</class>\n";
    }
    text = refactoring::WithLineEnds(text, "\n");
    const std::string wish(Trimmed(input));
    text += wish.empty() ? "\nChoose a name that says what the function does.\n"
                         : "\nThe user wants this name, or gives this hint: " + wish + "\n";
    std::string where;
    if (inClass_) {
        where = "It becomes another method of the class, defined in it directly after the function, so \"function\" is that "
                "definition with the indentation of the function around the selection. ";
    } else if (!header_.empty()) {
        where = "It becomes a method of the class " + class_ +
                ", so \"function\" is a definition outside of the class that names it as the function around the selection "
                "does, and \"declaration\" is the line for the class, without indentation. \"after_line\" is the number of the "
                "line of the class after which the declaration goes: into a private section, or into a protected one if there "
                "is no private one, and never into __published. If the class has neither, \"declaration\" also has the line "
                "\"private:\" and goes to the end of the class. If the code uses nothing of the object, the method can be "
                "static. ";
    } else {
        where = "It becomes a function of its own directly before the function around the selection, static or in an unnamed "
                "namespace as others in the file are. ";
    }
    return NewRequest(
        std::string(kRules) +
            "Task: move the selected code into a new function. The program must do exactly the same as before. Pass what the "
            "code reads as parameters, by const reference where that is usual, and return what is used afterwards; use "
            "references for several results only if that is the clearest way. Watch return, break, continue, goto, variables "
            "that are declared in the selection and used after it, exceptions and objects whose lifetime ends. Do not "
            "improve the code beyond that. " +
            where +
            "\"call\" is the text that takes the place of the selection exactly, so it ends with a semicolon if the "
            "selection does, and its first line has no indentation. Give the function a short Doxygen comment only if other "
            "functions in the file have one. If the selection cannot become a function without a change of what the program "
            "does, for example as it is only a part of an expression or statement, leave \"function\" empty and give the "
            "reason in the remark. Otherwise the remark is empty, unless there is something to check.",
        std::move(text),
        R"({"type":"object","additionalProperties":false,"required":["call","function","declaration","after_line","remark"],"properties":{"call":{"type":"string"},"function":{"type":"string"},"declaration":{"type":"string","description":"Empty if none is needed"},"after_line":{"type":"integer","description":"0 if there is no declaration"},"remark":{"type":"string"}}})");
}

std::vector<FileChange> ExtractTask::Read(const std::string& answer, std::wstring& remark) const
{
    const json::Value value = ReadAnswer(answer);
    remark = value.Text(L"remark");
    const std::string lineEnd = refactoring::LineEndOf(text_);
    const auto part = [&value, &lineEnd](const wchar_t* name) {
        std::string text = refactoring::WithLineEnds(ToUtf8(value.Text(name)), lineEnd);
        text.erase(text.find_last_not_of(" \t\r\n") + 1);
        return text.erase(0, std::min(text.find_first_not_of("\r\n"), text.size()));
    };
    const std::string function = part(L"function");
    if (function.empty()) {
        return {};
    }
    const Lines lines(text_);
    const std::string code = symbols::CodeOnly(text_);
    std::string after = text_;
    const auto insertFunction = [&] {
        if (inClass_) {
            after.insert(lines.Next(lines.Of(function_.end - 1)), lineEnd + function + lineEnd);
            return;
        }
        if (!header_.empty()) { // after the function, together with a line that separates the functions
            const size_t line = lines.Of(StatementBegin(code, function_.begin));
            const std::string_view above = line > 0 ? lines.Text(line - 1) : std::string_view();
            const std::string separator = above.starts_with("//--") ? std::string(above) : std::string();
            const size_t at = lines.Next(lines.Of(function_.end - 1));
            const std::string newLine = after.substr(0, at).ends_with('\n') || after.substr(0, at).ends_with('\r') ? "" : lineEnd;
            after.insert(at, newLine + separator + lineEnd + function + lineEnd);
            return;
        }
        const size_t line  = lines.Of(function_.begin);
        const size_t first = line - CommentsBefore(lines, Lines(code), line).all;
        after.insert(lines.Begin(first), function + lineEnd + lineEnd);
    };
    const std::string call = part(L"call");
    const auto replaceSelection = [&] { after.replace(selection_.begin, selection_.end - selection_.begin, call); };
    if (inClass_ || !header_.empty()) { // what is behind it first, so that the places stay right
        insertFunction();
        replaceSelection();
    } else {
        replaceSelection();
        insertFunction();
    }
    std::vector<FileChange> changes;
    const std::string declaration = part(L"declaration");
    if (!header_.empty()) {
        const Lines header(headerText_);
        const double line = value.Number(L"after_line");
        const size_t first = header.Of(declaration_.begin);
        const size_t last  = header.Of(declaration_.end - 1);
        if (declaration.empty() || line < static_cast<double>(first + 1) || line > static_cast<double>(last)) {
            throw std::wstring(L"Claude has given no place for the declaration in the class.");
        }
        const std::string headerEnd = refactoring::LineEndOf(headerText_);
        const auto at = static_cast<size_t>(line) - 1;
        // As the member before or after it is indented
        std::string indent;
        for (const size_t beside : {at, at + 1, at + 2, at - 1}) {
            if (beside > first && beside < last) {
                const std::string_view text = header.Text(beside);
                indent = IndentOf(text);
                if (!indent.empty() && !Trimmed(text).ends_with(':')) {
                    break;
                }
            }
        }
        if (indent.empty()) {
            indent = headerText_.find("\n\t") != std::string::npos ? "\t" : "    ";
        }
        std::string lineText;
        const std::string given = refactoring::WithLineEnds(declaration, "\n");
        const Lines declared(given);
        for (size_t i = 0; i < declared.Count(); ++i) {
            const std::string_view text = Trimmed(declared.Text(i));
            const bool access = text == "private:" || text == "protected:" || text == "public:";
            const std::string_view inner = i == 0 || access ? text : declared.Text(i);
            lineText += (access || text.empty() ? "" : indent) + std::string(inner) + headerEnd;
        }
        if (header_ == path_) { // the class is before the function
            const size_t place = header.Next(at);
            if (place > function_.begin) {
                throw std::wstring(L"The class is after the function in the file, which is not supported.");
            }
            after.insert(place, lineText);
        } else {
            std::string changed = headerText_;
            changed.insert(header.Next(at), lineText);
            changes.push_back({header_, headerText_, std::move(changed)});
        }
    }
    changes.push_back({path_, text_, std::move(after)});
    return changes;
}

// --- Comments ---

CommentTask::CommentTask(Kind kind, const symbols::Snapshot& snapshot, const fs::path& path, std::string text,
                         std::pair<size_t, size_t> selection, refactoring::ReadText read)
    : kind_(kind), path_(path), text_(std::move(text)), read_(std::move(read))
{
    const auto file = symbols::Parse(path, text_);
    const std::string code = symbols::CodeOnly(text_);
    const Lines lines(text_);
    const Lines codeLines(code);
    last_ = lines.Count() - 1;
    if (kind_ == Kind::Code) {
        const auto [begin, end] = selection;
        size_t first = lines.Of(begin);
        size_t last  = lines.Of(end > begin ? end - 1 : end);
        label_ = L"the selection";
        if (begin == end) {
            const Symbol* function = refactoring::FunctionAt(*file, begin);
            if (!function) {
                throw std::wstring(L"Put the caret into a function, or select the code that needs comments.");
            }
            first  = lines.Of(function->begin);
            last   = lines.Of(function->end - 1);
            label_ = FromUtf8(function->Label());
        }
        for (size_t line = first; line <= last; ++line) {
            if (!IsBlank(codeLines.Text(line)) || Trimmed(lines.Text(line)).starts_with('#')) {
                targets_.push_back({line, {}, 0});
            }
        }
        if (targets_.empty()) {
            throw std::wstring(L"There is no code that could get comments.");
        }
    } else {
        const auto targetOf = [&](const Symbol& symbol) {
            size_t line = symbol.kind == Symbol::Kind::Macro ? lines.Of(symbol.at)
                                                             : lines.Of(StatementBegin(code, symbol.at));
            if (symbol.kind == Symbol::Kind::Enumerator) { // "{A, B}" has no statement for each one
                line = lines.Of(symbol.at);
            }
            return Target{line, symbol.Label(), CommentsBefore(lines, codeLines, line).doxygen};
        };
        const auto inFunction = [&file](const Symbol& symbol) {
            return std::ranges::any_of(file->symbols, [&symbol](const Symbol& other) {
                return other.kind == Symbol::Kind::Function && other.at < symbol.at && other.end > symbol.at;
            });
        };
        const Symbol* chosen = nullptr;
        if (kind_ == Kind::Symbol) {
            const size_t caret = selection.first;
            const size_t line  = lines.Of(caret);
            for (const Symbol& symbol : file->symbols) { // named there, otherwise in the line, otherwise around it
                if (caret >= symbol.at && caret <= symbol.at + symbol.name.size()) {
                    chosen = &symbol;
                    break;
                }
            }
            const auto onLine = std::ranges::find_if(file->symbols, [&](const Symbol& s) { return lines.Of(s.at) == line; });
            if (!chosen && onLine != file->symbols.end()) {
                chosen = &*onLine;
            }
            for (const Symbol& symbol : file->symbols) {
                if (!chosen || (chosen->end > chosen->begin && (caret < chosen->begin || caret > chosen->end))) {
                    if (symbol.end > symbol.begin && symbol.begin <= caret && caret <= symbol.end) {
                        chosen = &symbol;
                    }
                } else if (chosen->begin <= caret && caret <= chosen->end && symbol.begin > chosen->begin &&
                           symbol.end > symbol.begin && symbol.begin <= caret && caret <= symbol.end &&
                           !(caret >= chosen->at && caret <= chosen->at + chosen->name.size())) {
                    chosen = &symbol;
                }
            }
            if (!chosen) {
                throw std::wstring(L"There is no symbol at the caret.");
            }
            targets_.push_back(targetOf(*chosen));
            label_ = FromUtf8(chosen->Label());
        } else {
            label_ = path.filename().wstring();
            for (const Symbol& symbol : file->symbols) {
                const bool guard = symbol.kind == Symbol::Kind::Macro && // or another one without a value
                                   IsBlank(lines.Text(lines.Of(symbol.at)).substr(symbol.at + symbol.name.size() - lines.Begin(lines.Of(symbol.at))));
                if (inFunction(symbol) || symbol.name.empty() || guard) {
                    continue;
                }
                Target target = targetOf(symbol);
                const std::string_view line = lines.Text(target.line);
                const bool trailing = line.find("///<") != line.npos || line.find("//!<") != line.npos || line.find("/**<") != line.npos;
                const bool twice = !targets_.empty() && targets_.back().line == target.line;
                // The comment of a declaration in the header counts for the definition.
                const bool elsewhere = symbol.kind == Symbol::Kind::Function && symbol.definition && !symbol.scope.empty() &&
                                       std::ranges::any_of(snapshot.Find(symbol.name), [&](const symbols::Snapshot::Entry& entry) {
                                           return !entry.symbol->definition && entry.symbol->scope == symbol.scope &&
                                                  entry.symbol->parameters == symbol.parameters;
                                       });
                if (target.replaced == 0 && !trailing && !twice && !elsewhere) {
                    targets_.push_back(std::move(target));
                }
            }
            if (targets_.empty()) {
                throw std::wstring(L"Nothing that this file declares lacks a comment. What a header declares gets its comment there.");
            }
        }
        // The other half of the unit tells what the functions do.
        if (const std::optional<fs::path> other = symbols::OtherFile(snapshot, path)) {
            if (std::optional<std::string> otherText = read_(*other); otherText && otherText->size() <= kMaxContext) {
                context_.emplace_back(*other, refactoring::WithLineEnds(*otherText, "\n"));
            }
        }
    }
    if (text_.size() > kMaxContext) { // only what is around it
        constexpr size_t kLines = 1000;
        const size_t first = targets_.front().line;
        const size_t last  = targets_.back().line;
        first_ = first > kLines ? first - kLines : 0;
        last_  = std::min(last + kLines, last_);
    }
}

Request CommentTask::Ask(const std::string& input) const
{
    const Lines lines(text_);
    std::string text = "<file name=\"" + Narrow(path_) + "\">\n" + Numbered(lines, first_, last_) + "</file>\n";
    for (const auto& [path, content] : context_) {
        text += "\n<context file=\"" + Narrow(path) + "\">\n" + content + "\n</context>\n";
    }
    std::string system(kRules);
    if (kind_ == Kind::Code) {
        text += std::format("\nComment the code in the lines {} to {}.\n", targets_.front().line + 1, targets_.back().line + 1);
        system +=
            "Task: write comments into code. Say why something is done, what is not obvious, what a block achieves and which "
            "assumptions it makes. Never repeat what the code says anyway, and leave out what is already commented; few "
            "good comments are better than many. \"line\" is the number of the line before which the comment goes, with code "
            "in it. \"text\" is the whole comment with its // or /* */, without indentation. ";
    } else {
        text += "\nWrite the documentation for:\n";
        for (const Target& target : targets_) {
            text += std::format("line {}: {}{}\n", target.line + 1, target.label,
                                target.replaced ? ", instead of the Doxygen comment that it has, whose facts should stay if they are right"
                                                : "");
        }
        system +=
            "Task: write Doxygen comments. Read the code to find out what a symbol really does. The first sentence is a "
            "short description. Add @param and @return where they tell more than the names and types do, also about units, "
            "ownership, nullptr, special values, exceptions and side effects, and nothing that is trivial or guessed. "
            "\"line\" is the number of the line from the list. \"text\" is the whole comment, without indentation. It goes "
            "before that line; if it is a single line that begins with ///< it goes to the end of the line, which is good "
            "for members and enumerators if the file does so. ";
        if (kind_ == Kind::File) {
            system += "Leave out symbols for which a comment could only repeat the name. ";
        }
    }
    system += "Follow the comments in the file: their language, such as English or German, their markers, such as /// or /** */, "
              "\\param or @param, and their tone. Without an example write English and use /// and @param. Break lines so that "
              "they are not longer than the others in the file. Return only comments, never code.";
    return NewRequest(
        std::move(system), refactoring::WithLineEnds(text, "\n") + AddRemark(input),
        R"({"type":"object","additionalProperties":false,"required":["comments","remark"],"properties":{"comments":{"type":"array","items":{"type":"object","additionalProperties":false,"required":["line","text"],"properties":{"line":{"type":"integer"},"text":{"type":"string"}}}},"remark":{"type":"string","description":"Only if the user has to know something, otherwise empty"}}})");
}

std::vector<FileChange> CommentTask::Read(const std::string& answer, std::wstring& remark) const
{
    const json::Value value = ReadAnswer(answer);
    remark = value.Text(L"remark");
    const Lines lines(text_);
    const std::string lineEnd = refactoring::LineEndOf(text_);
    // Within a comment, a string over several lines or a directive nothing can be put.
    std::vector<bool> closed(lines.Count(), false);
    cpp::ForEachPart(text_, [&](cpp::Part part, std::string_view piece) {
        if (part != cpp::Part::Code) {
            const auto at = static_cast<size_t>(piece.data() - text_.data());
            for (size_t line = lines.Of(at) + 1; line < lines.Count() && lines.Begin(line) < at + piece.size(); ++line) {
                closed[line] = true;
            }
        }
    });
    std::map<size_t, std::string> comments; // by line
    for (const auto& [name, item] : Items(value, L"comments")) {
        const double number = item.Number(L"line");
        const auto target = std::ranges::find_if(targets_, [number](const Target& t) { return static_cast<double>(t.line + 1) == number; });
        std::string text = refactoring::WithLineEnds(ToUtf8(item.Text(L"text")), "\n");
        text.erase(text.find_last_not_of(" \t\n\\") + 1);
        text.erase(0, std::min(text.find_first_not_of(" \t\n"), text.size()));
        if (target == targets_.end() || text.empty() || closed[target->line]) {
            continue;
        }
        const std::string check = symbols::CodeOnly(text + "\n;");
        if (Trimmed(check) != ";") {
            throw std::wstring(L"Claude has written code in place of a comment.");
        }
        comments.emplace(target->line, std::move(text));
    }
    std::string after;
    size_t done = 0;
    for (const auto& [line, text] : comments) {
        const std::string_view present = lines.Text(line);
        const size_t begin = lines.Begin(line);
        const bool trailing = (text.starts_with("///<") || text.starts_with("//!<")) && text.find('\n') == text.npos;
        if (trailing) {
            if (present.find("//") != present.npos || present.ends_with('\\')) {
                continue;
            }
            after.append(text_, done, begin + present.size() - done);
            after += ' ' + text;
            done = begin + present.size();
            continue;
        }
        const auto target = std::ranges::find(targets_, line, &Target::line);
        const size_t from = lines.Begin(line - target->replaced);
        after.append(text_, done, from - done);
        const std::string indent = IndentOf(present);
        const Lines own(text);
        for (size_t i = 0; i < own.Count(); ++i) {
            const std::string_view part = own.Text(i);
            after += IsBlank(part) ? std::string() : indent + std::string(part);
            after += lineEnd;
        }
        done = begin;
    }
    after.append(text_, done);
    if (after == text_) {
        return {};
    }
    return {{path_, text_, std::move(after)}};
}

// --- Rename ---

Request AskForChoice(const symbols::Subject& subject, const std::string& name, const std::vector<ReferenceSearch::File>& files,
                     const refactoring::ReadText& read)
{
    std::string text = "The symbol " + subject.label + " gets the new name " + name + ". Its declarations:\n";
    std::string places;
    size_t number = 0;
    for (const ReferenceSearch::File& file : files) {
        const std::optional<std::string> content = read(file.path);
        if (!content) {
            number += file.references.size();
            continue;
        }
        const Lines lines(*content);
        for (const Reference& reference : file.references) {
            const size_t line  = lines.Of(reference.at);
            const bool declared = reference.kind == Reference::Kind::Declaration || reference.kind == Reference::Kind::Definition;
            const size_t first = line - std::min(line, declared ? size_t{2} : kLinesBefore);
            const size_t last  = line + kLinesAfter;
            ++number;
            if (declared) {
                text += "<declaration file=\"" + Narrow(file.path) + "\">\n" + Numbered(lines, first, last) + "</declaration>\n";
            } else if (!reference.certain || reference.kind == Reference::Kind::Text) {
                places += std::format("<place number=\"{}\" file=\"{}\" line=\"{}\">\n", number, Narrow(file.path), line + 1) +
                          Numbered(lines, first, last) + "</place>\n";
            }
        }
    }
    if (places.empty()) {
        throw std::wstring(L"There is no uncertain place.");
    }
    Request request = NewRequest(
        std::string(kRules) +
            "Task: a symbol is being renamed. Its certain uses are known. For each of the places below, where the same word "
            "is in the given line, decide whether it means this symbol, so that it has to be renamed as well. In comments and "
            "strings it does if the text speaks of this symbol; a string that is part of a file format, a key, a database "
            "field or a text for users stays as it is. If you cannot tell, leave the place out.",
        text + "\n" + places,
        R"({"type":"object","additionalProperties":false,"required":["numbers"],"properties":{"numbers":{"type":"array","items":{"type":"integer"},"description":"Of the places that mean the symbol"}}})");
    request.effort = Effort::Low;
    return request;
}

std::vector<size_t> ReadChoice(const std::string& answer)
{
    std::vector<size_t> numbers;
    const json::Value value = ReadAnswer(answer);
    for (const auto& [name, item] : Items(value, L"numbers")) {
        if (item.type == json::Value::Type::Number && item.number >= 1) {
            numbers.push_back(static_cast<size_t>(item.number));
        }
    }
    return numbers;
}

} // namespace claude
