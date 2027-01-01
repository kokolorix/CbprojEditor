#include "ProjectOptions.h"

#include <algorithm>
#include <cwchar>
#include <format>
#include <iterator>

#include "BdsLib.h"
#include "ProjectEdit.h"

namespace options {
namespace {

constexpr std::wstring_view kCancelOnError = L"CancelOnError";
constexpr const wchar_t* kKeys = L"VerInfo_Keys";
constexpr const wchar_t* kFileVersion = L"FileVersion";

/// The last one of the name, as it wins.
const Property* Find(const std::map<std::wstring, std::vector<Property>>& levels, const std::wstring& level,
                     std::wstring_view name)
{
    const auto properties = levels.find(level);
    if (properties == levels.end()) {
        return nullptr;
    }
    const auto it = std::find_if(properties->second.rbegin(), properties->second.rend(),
                                 [name](const Property& property) { return EqualNoCase(property.name, name); });
    return it == properties->second.rend() ? nullptr : &*it;
}

std::wstring Macro(std::wstring_view name)
{
    return L"$(" + std::wstring(name) + L')';
}

/// Puts the inherited value where the value names its own property.
std::wstring WithInherited(std::wstring value, std::wstring_view name, const std::wstring& inherited)
{
    const std::wstring macro = Macro(name);
    for (size_t at = 0; at + macro.size() <= value.size();) {
        if (EqualNoCase(std::wstring_view(value).substr(at, macro.size()), macro)) {
            value.replace(at, macro.size(), inherited);
            at += inherited.size();
        } else {
            ++at;
        }
    }
    return value;
}

std::wstring_view Trimmed(std::wstring_view text)
{
    constexpr std::wstring_view space = L" \t\r\n";
    const size_t first = text.find_first_not_of(space);
    return first == std::wstring_view::npos ? std::wstring_view()
                                            : text.substr(first, text.find_last_not_of(space) - first + 1);
}

/// The lines without the empty ones and without spaces around them.
std::vector<std::wstring_view> Lines(std::wstring_view text)
{
    std::vector<std::wstring_view> lines;
    for (size_t begin = 0; begin < text.size();) {
        const size_t end = std::min(text.find(L'\n', begin), text.size());
        if (const std::wstring_view line = Trimmed(text.substr(begin, end - begin)); !line.empty()) {
            lines.push_back(line);
        }
        begin = end + 1;
    }
    return lines;
}

std::wstring Join(const std::vector<std::wstring_view>& lines)
{
    std::wstring result;
    for (const std::wstring_view line : lines) {
        result += (result.empty() ? L"" : L"\n") + std::wstring(line);
    }
    return result;
}


} // namespace

bool IsEventProperty(std::wstring_view name)
{
    return std::ranges::any_of(kEvents, [name](std::wstring_view event) {
        return name.size() >= event.size() && EqualNoCase(name.substr(0, event.size()), event);
    });
}

std::vector<std::wstring> LevelsOf(const ProjectLevels& levels, const std::wstring& configuration,
                                   const std::wstring& platform)
{
    std::vector<std::wstring> chain; // the nearest first
    for (std::wstring key = configuration; !key.empty() && std::ranges::find(chain, key) == chain.end();) {
        chain.push_back(key);
        const auto it = std::ranges::find(levels.configurations, key, &ProjectLevels::Configuration::key);
        key = it != levels.configurations.end() ? it->parent : std::wstring();
    }
    std::vector<std::wstring> result;
    for (auto key = chain.rbegin(); key != chain.rend(); ++key) {
        result.push_back(*key);
        if (!platform.empty()) {
            result.push_back(*key + L'_' + platform);
        }
    }
    return result;
}

Event EventOf(const ProjectLevels& levels, const std::wstring& configuration, const std::wstring& platform,
              const wchar_t* event)
{
    Event result;
    for (const std::wstring& level : LevelsOf(levels, configuration, platform)) {
        for (const auto* source : {&levels.optionSets, &levels.own}) {
            if (const Property* commands = Find(*source, level, event)) {
                result.commands = WithInherited(commands->value, event, result.commands);
            }
            if (const Property* cancel = Find(*source, level, std::wstring(event) + std::wstring(kCancelOnError))) {
                result.cancelOnError = !EqualNoCase(cancel->value, L"false");
            }
        }
    }
    result.commands = Join(Lines(result.commands));
    return result;
}

Commands SplitCommands(const std::wstring& value, const wchar_t* event)
{
    std::vector<std::wstring_view> lines = Lines(value);
    const bool inherited = !lines.empty() && EqualNoCase(lines.back(), Macro(event));
    if (inherited) {
        lines.pop_back();
    }
    return {Join(lines), inherited};
}

std::wstring JoinCommands(const Commands& commands, const wchar_t* event)
{
    std::vector<std::wstring_view> lines = Lines(commands.text);
    const std::wstring macro = Macro(event);
    if (commands.inherited) {
        lines.push_back(macro);
    }
    return Join(lines);
}

std::vector<Pair> SplitPairs(std::wstring_view text)
{
    std::vector<Pair> keys;
    for (size_t begin = 0; begin < text.size();) {
        const size_t end = std::min(text.find(L';', begin), text.size());
        const std::wstring_view entry = Trimmed(text.substr(begin, end - begin));
        const size_t equals = entry.find(L'=');
        if (equals != std::wstring_view::npos) {
            keys.push_back({std::wstring(entry.substr(0, equals)), std::wstring(entry.substr(equals + 1))});
        } else if (!entry.empty()) {
            keys.push_back({std::wstring(entry), {}, true});
        }
        begin = end + 1;
    }
    return keys;
}

std::wstring JoinPairs(const std::vector<Pair>& keys)
{
    std::wstring result;
    for (const Pair& key : keys) {
        result += (result.empty() ? L"" : L";") + key.name + (key.plain ? L"" : L"=" + key.value);
    }
    return result;
}

std::vector<Style> SplitStyles(std::wstring_view text)
{
    std::vector<Style> styles;
    for (size_t begin = 0; begin < text.size();) {
        size_t end = begin;
        for (bool quoted = false; end < text.size() && (quoted || text[end] != L';'); ++end) {
            quoted = quoted != (text[end] == L'"');
        }
        if (const std::wstring_view entry = Trimmed(text.substr(begin, end - begin)); !entry.empty()) {
            const std::wstring_view plain = entry.starts_with(L'"') ? entry.substr(1) : entry;
            const size_t bar = plain.find(L'|');
            styles.push_back({std::wstring(bar == std::wstring_view::npos ? L"" : plain.substr(0, bar)),
                              std::wstring(entry)});
        }
        begin = end + 1;
    }
    return styles;
}

std::wstring JoinStyles(const std::vector<Style>& styles)
{
    std::wstring result;
    for (const Style& style : styles) {
        result += (result.empty() ? L"" : L";") + style.text;
    }
    return result;
}

Style MakeStyle(const std::wstring& name, const std::wstring& file)
{
    const std::wstring text = name + L"|VCLSTYLE|" + file;
    return {name, text.find(L' ') == std::wstring::npos ? text : L'"' + text + L'"'};
}

std::optional<Version> ParseVersion(std::wstring_view text)
{
    Version version{};
    size_t part = 0;
    size_t digits = 0;
    for (const wchar_t c : text) {
        if (c == L'.' && digits > 0 && part + 1 < version.size()) {
            ++part;
            digits = 0;
        } else if (c >= L'0' && c <= L'9' && digits < 5) {
            version[part] = version[part] * 10 + (c - L'0');
            ++digits;
        } else {
            return std::nullopt;
        }
    }
    const bool valid = part + 1 == version.size() && digits > 0 &&
                       std::ranges::all_of(version, [](int number) { return number <= 0xFFFF; });
    return valid ? std::optional(version) : std::nullopt;
}

std::wstring VersionText(const Version& version)
{
    return std::format(L"{}.{}.{}.{}", version[0], version[1], version[2], version[3]);
}

std::wstring DefaultOf(std::wstring_view name)
{
    if (EqualNoCase(name, kVersionNames[0])) {
        return L"1";
    }
    if (std::ranges::any_of(kVersionNames, [name](std::wstring_view other) { return EqualNoCase(name, other); }) ||
        EqualNoCase(name, L"VerInfo_Locale")) {
        return L"0";
    }
    if (EqualNoCase(name, L"PostBuildEventExecuteWhen")) {
        return L"Always";
    }
    if (IsEventProperty(name)) {
        return name.size() > kCancelOnError.size() &&
                       EqualNoCase(name.substr(name.size() - kCancelOnError.size()), kCancelOnError)
                   ? L"true"
                   : L"";
    }
    if (EqualNoCase(name, L"AppExecutionLevel")) {
        return L"asInvoker";
    }
    if (EqualNoCase(name, L"AppEnableRuntimeThemes") || EqualNoCase(name, L"Debugger_LoadAllSymbols")) {
        return L"true";
    }
    for (const wchar_t* other : {L"AppExecutionLevelUIAccess", L"Debugger_UseLauncher",
                                 L"Debugger_LoadUnspecifiedSymbols", L"Debugger_IncludeSystemVars", L"UsePackages"}) {
        if (EqualNoCase(name, other)) {
            return L"false";
        }
    }
    return name.starts_with(L"VerInfo_") && !EqualNoCase(name, kKeys) ? L"false" : L"";
}

std::wstring StandardPicture(std::wstring_view name)
{
    if (EqualNoCase(name, L"Icon_MainIcon")) {
        return L"$(BDS)\\bin\\cbuilder_PROJECTICON.ico";
    }
    if (EqualNoCase(name, L"UWP_CppLogo150")) {
        return L"$(BDS)\\bin\\Artwork\\Windows\\UWP\\cppreg_UwpDefault_150.png";
    }
    if (EqualNoCase(name, L"UWP_CppLogo44")) {
        return L"$(BDS)\\bin\\Artwork\\Windows\\UWP\\cppreg_UwpDefault_44.png";
    }
    return {};
}

// --- Editor ---

Editor::Editor(std::filesystem::path project, std::string_view text, const UnsavedText& unsaved)
    : project_(std::move(project)), levels_(ReadLevels(project_, text, unsaved))
{
}

const std::wstring* Editor::InFile(const std::wstring& level, const std::wstring& name) const
{
    const Property* property = Find(levels_.own, level, name);
    return property ? &property->value : nullptr;
}

std::optional<std::wstring> Editor::Own(const std::wstring& level, const std::wstring& name) const
{
    if (const auto change = changes_.find({level, name}); change != changes_.end()) {
        return change->second;
    }
    const std::wstring* value = InFile(level, name);
    return value ? std::optional(*value) : std::nullopt;
}

std::optional<std::wstring> Editor::Own(const Level& level, const std::wstring& name) const
{
    return Own(level.Key(), name);
}

std::wstring Editor::Inherited(const Level& level, const std::wstring& name) const
{
    std::wstring value = DefaultOf(name);
    for (const std::wstring& key : LevelsOf(levels_, level.configuration, level.platform)) {
        if (const Property* option = Find(levels_.optionSets, key, name)) {
            value = WithInherited(option->value, name, value);
        }
        if (key == level.Key()) {
            break;
        }
        if (const std::optional<std::wstring> own = Own(key, name)) {
            value = WithInherited(*own, name, value);
        }
    }
    return value;
}

std::wstring Editor::Get(const Level& level, const std::wstring& name) const
{
    const std::wstring inherited = Inherited(level, name);
    const std::optional<std::wstring> own = Own(level, name);
    return own ? WithInherited(*own, name, inherited) : inherited;
}

std::vector<Editor::Level> Editor::SetBelow(const Level& level, const std::wstring& name) const
{
    std::vector<Level> result;
    std::vector<std::wstring> found;
    const std::wstring key = level.Key();
    for (const ProjectLevels::Configuration& configuration : levels_.configurations) {
        for (const ProjectLevels::Platform& platform : levels_.platforms) {
            if (!platform.enabled || (!level.platform.empty() && platform.name != level.platform)) {
                continue;
            }
            const std::vector<std::wstring> applied = LevelsOf(levels_, configuration.key, platform.name);
            const auto self = std::ranges::find(applied, key);
            if (self == applied.end()) {
                continue;
            }
            for (auto below = self + 1; below != applied.end(); ++below) {
                if (std::ranges::find(found, *below) != found.end() ||
                    (!Own(*below, name) && !Find(levels_.optionSets, *below, name))) {
                    continue;
                }
                found.push_back(*below);
                for (const ProjectLevels::Configuration& other : levels_.configurations) {
                    if (*below == other.key) {
                        result.push_back({other.key, {}});
                    } else if (*below == other.key + L'_' + platform.name) {
                        result.push_back({other.key, platform.name});
                    }
                }
            }
        }
    }
    return result;
}

std::wstring Editor::Expand(const Level& level, const std::wstring& text) const
{
    std::wstring result = text;
    for (int depth = 0; depth < 10; ++depth) { // a value can name others
        const size_t begin = result.find(L"$(");
        const size_t end = begin == std::wstring::npos ? begin : result.find(L')', begin);
        if (end == std::wstring::npos) {
            break;
        }
        const std::wstring name = result.substr(begin + 2, end - begin - 2);
        std::wstring value;
        if (EqualNoCase(name, L"BDS")) {
            value = BdsLibFolder().empty() ? EnvironmentVariable(L"BDS") : BdsLibFolder().parent_path().wstring();
        } else if (EqualNoCase(name, L"Platform")) {
            value = level.platform;
        } else if (EqualNoCase(name, L"MSBuildProjectName") || EqualNoCase(name, L"ProjectName")) {
            value = project_.stem().wstring();
        } else {
            value = Get(level, name);
        }
        if (value.empty()) {
            value = EnvironmentVariable(name.c_str());
        }
        result.replace(begin, end - begin + 1, value);
    }
    return result;
}

void Editor::Set(const Level& level, const std::wstring& name, const std::wstring& value)
{
    const std::pair key(level.Key(), name);
    const std::wstring* present = InFile(key.first, name);
    if (present ? *present == value : Inherited(level, name) == value) {
        changes_.erase(key);
    } else {
        changes_.insert_or_assign(key, value);
    }
}

void Editor::Reset(const Level& level, const std::wstring& name)
{
    const std::pair key(level.Key(), name);
    if (InFile(key.first, name)) {
        changes_.insert_or_assign(key, std::nullopt);
    } else {
        changes_.erase(key);
    }
}

void Editor::SetVersion(const Level& level, const Version& version)
{
    for (size_t i = 0; i < version.size(); ++i) {
        Set(level, kVersionNames[i], std::to_wstring(version[i]));
    }
    std::vector<Pair> keys = SplitPairs(Get(level, kKeys));
    for (Pair& key : keys) {
        if (EqualNoCase(key.name, kFileVersion) && !key.plain) {
            key.value = VersionText(version);
            Set(level, kKeys, JoinPairs(keys));
            break;
        }
    }
}

void Editor::SetKeys(const Level& level, const std::vector<Pair>& keys)
{
    Set(level, kKeys, JoinPairs(keys));
    for (const Pair& key : keys) {
        const std::optional<Version> version =
            EqualNoCase(key.name, kFileVersion) ? ParseVersion(key.value) : std::nullopt;
        for (size_t i = 0; version && i < version->size(); ++i) {
            Set(level, kVersionNames[i], std::to_wstring((*version)[i]));
        }
    }
}

std::string Editor::Apply(std::string_view text, const UnsavedText& unsaved) const
{
    std::string result(text);
    for (const auto& [key, value] : changes_) {
        const auto& [level, name] = key;
        const bool commands = std::ranges::any_of(kEvents, [&name](std::wstring_view event) { return name == event; });
        result = value ? ProjectEdit::SetProperty(result, level, name, *value, commands)
                       : ProjectEdit::RemoveProperty(result, level, name);
    }
    return ProjectEdit::UpdateBuildEvents(project_, text, result, unsaved);
}

} // namespace options
