#include "OptionsDialog.h"

#include <commctrl.h>
#include <objidl.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <memory>
#include <tuple>
#include <utility>

// The GDI+ headers use min and max, which NOMINMAX removes.
namespace Gdiplus {
using std::max;
using std::min;
}
#include <gdiplus.h>

#include "BdsLib.h"
#include "DialogText.h"
#include "EventScript.h"
#include "MsBuild.h"
#include "PairList.h"
#include "ProjectEdit.h"
#include "ScriptDialog.h"
#include "TextFile.h"
#include "Theme.h"
#include "VclStyles.h"
#include "resource.h"

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")

using Microsoft::WRL::ComPtr;
using options::Editor;

namespace {

enum Page { Events, Icons, Version, Manifest, Appearance, Forms, Debugger, Symbols, Environment, Packages, Pages };

struct PageControls {
    const wchar_t* title;
    int first;
    int last;
};
constexpr PageControls kPages[]{{L"Build Events", IDC_OPTIONS_EVENT_LABEL, IDC_OPTIONS_SCRIPT + 2},
                                {L"Icons", IDC_OPTIONS_ICON_LABEL, IDC_OPTIONS_ICON_INFO + 2},
                                {L"Version Info", IDC_OPTIONS_INCLUDE, IDC_OPTIONS_KEY_DELETE},
                                {L"Manifest", IDC_OPTIONS_MANIFEST_LABEL, IDC_OPTIONS_ACCESS_TEXT},
                                {L"Appearance", IDC_OPTIONS_TITLE_LABEL, IDC_OPTIONS_STYLE},
                                {L"Forms", IDC_OPTIONS_MAIN_LABEL, IDC_OPTIONS_FORM_DOWN},
                                {L"Debugger", IDC_OPTIONS_DEBUG_LABEL, IDC_OPTIONS_LAUNCHER_TEXT},
                                {L"    Symbol Tables", IDC_OPTIONS_SYMPATH_LABEL, IDC_OPTIONS_SYMTAB_DOWN},
                                {L"    Environment Block", IDC_OPTIONS_ENV_LABEL, IDC_OPTIONS_SYSVARS_TEXT},
                                {L"Runtime Packages", IDC_OPTIONS_PACKAGES, IDC_OPTIONS_IMPORTS}};

constexpr int kEventCount = static_cast<int>(options::kEvents.size());
constexpr const wchar_t* kEventTexts[]{L"Pre-build event", L"Pre-link event", L"Post-build event"};
constexpr const wchar_t* kExecuteWhen = L"PostBuildEventExecuteWhen";
constexpr const wchar_t* kPictures[]{L"Icon_MainIcon", L"UWP_CppLogo150", L"UWP_CppLogo44"};
constexpr int kPictureSizes[]{0, 150, 44}; // pixels that Windows asks for; an icon has several
constexpr const wchar_t* kInclude = L"VerInfo_IncludeVerInfo";
constexpr const wchar_t* kAutoGenerate  = L"VerInfo_AutoGenVersion";
constexpr const wchar_t* kAutoIncrement = L"VerInfo_AutoIncVersion";
constexpr const wchar_t* kFlags[]{L"VerInfo_Debug", L"VerInfo_PreRelease", L"VerInfo_DLL", L"VerInfo_Special",
                                  L"VerInfo_Private"};
constexpr const wchar_t* kLocale = L"VerInfo_Locale";
constexpr const wchar_t* kKeys   = L"VerInfo_Keys";
constexpr const wchar_t* kManifest     = L"Manifest_File";
constexpr const wchar_t* kNoManifest   = L"(None)";
constexpr const wchar_t* kAutoManifest = L"$(BDS)\\bin\\default_app.manifest";
constexpr const wchar_t* kStyles       = L"Custom_Styles";
constexpr const wchar_t* kWindowsStyle = L"Windows"; ///< Of the system, without a file.
constexpr const wchar_t* kSymbolTables = L"Debugger_SymTabs";
constexpr const wchar_t* kEnvironment  = L"Debugger_EnvVars";
constexpr const wchar_t* kImports      = L"PackageImports";

enum class Browse { None, File, Folder };

/// A property that is a text as it is in the file.
struct TextOption {
    int id;
    int label;
    const wchar_t* text;
    const wchar_t* name;
    Page page;
    int load; ///< The button that asks for a path.
    Browse browse;
    bool list; ///< Several paths, separated by semicolons.
};
constexpr TextOption kTexts[]{
    {IDC_OPTIONS_DEBUG_TEXT, IDC_OPTIONS_DEBUG_LABEL, L"Host application", L"Debugger_HostApplication", Debugger,
     IDC_OPTIONS_DEBUG_LOAD, Browse::File, false},
    {IDC_OPTIONS_DEBUG_TEXT + 1, IDC_OPTIONS_DEBUG_LABEL + 1, L"Parameters", L"Debugger_RunParams", Debugger, 0,
     Browse::None, false},
    {IDC_OPTIONS_DEBUG_TEXT + 2, IDC_OPTIONS_DEBUG_LABEL + 2, L"Working directory", L"Debugger_CWD", Debugger,
     IDC_OPTIONS_DEBUG_LOAD + 2, Browse::Folder, false},
    {IDC_OPTIONS_DEBUG_TEXT + 3, IDC_OPTIONS_DEBUG_LABEL + 3, L"Source path", L"Debugger_DebugSourcePath", Debugger,
     IDC_OPTIONS_DEBUG_LOAD + 3, Browse::Folder, true},
    {IDC_OPTIONS_DEBUG_TEXT + 4, IDC_OPTIONS_DEBUG_LABEL + 4, L"Launcher application", L"Debugger_Launcher", Debugger,
     IDC_OPTIONS_DEBUG_LOAD + 4, Browse::File, false},
    {IDC_OPTIONS_SYMPATH, IDC_OPTIONS_SYMPATH_LABEL, L"Search path", L"Debugger_SymbolSourcePath", Symbols,
     IDC_OPTIONS_SYMPATH_LOAD, Browse::Folder, true},
};

/// A property that is true or false.
struct CheckOption {
    int id;
    int label;
    const wchar_t* text;
    const wchar_t* name;
    Page page;
};
constexpr CheckOption kChecks[]{
    {IDC_OPTIONS_THEMES, IDC_OPTIONS_THEMES_TEXT, L"Runtime themes", L"AppEnableRuntimeThemes", Manifest},
    {IDC_OPTIONS_ACCESS, IDC_OPTIONS_ACCESS_TEXT, L"UI access", L"AppExecutionLevelUIAccess", Manifest},
    {IDC_OPTIONS_LAUNCHER, IDC_OPTIONS_LAUNCHER_TEXT, L"Use a launcher", L"Debugger_UseLauncher", Debugger},
    {IDC_OPTIONS_LOADALL, IDC_OPTIONS_LOADALL_TEXT, L"Load all symbols", L"Debugger_LoadAllSymbols", Symbols},
    {IDC_OPTIONS_LOADOTHER, IDC_OPTIONS_LOADOTHER_TEXT, L"Symbols of other modules", L"Debugger_LoadUnspecifiedSymbols",
     Symbols},
    {IDC_OPTIONS_SYSVARS, IDC_OPTIONS_SYSVARS_TEXT, L"System variables", L"Debugger_IncludeSystemVars", Environment},
    {IDC_OPTIONS_PACKAGES, IDC_OPTIONS_PACKAGES_TEXT, L"Link with runtime packages", L"UsePackages", Packages},
};

/// A property with a value from a list.
struct ChoiceOption {
    int id;
    int label;
    const wchar_t* text;
    const wchar_t* name;
    std::vector<std::pair<const wchar_t*, const wchar_t*>> values; ///< In the file and in the dialog.
};
const ChoiceOption kChoices[]{
    {IDC_OPTIONS_DPI,
     IDC_OPTIONS_DPI_LABEL,
     L"DPI awareness",
     L"AppDPIAwarenessMode",
     {{L"none", L"None"},
      {L"unaware", L"Unaware"},
      {L"system", L"System aware"},
      {L"PerMonitor", L"Per monitor"},
      {L"PerMonitorV2", L"Per monitor v2"},
      {L"gdiScaling", L"GDI scaling"}}},
    {IDC_OPTIONS_LEVEL,
     IDC_OPTIONS_LEVEL_LABEL,
     L"Execution level",
     L"AppExecutionLevel",
     {{L"asInvoker", L"As invoker"},
      {L"highestAvailable", L"Highest available"},
      {L"requireAdministrator", L"Require administrator"}}},
};

/// What a name in the dialog stands for.
struct Field {
    int label; ///< Bold if the level sets one of the properties itself.
    Page page;
    std::wstring text; ///< For the note.
    std::vector<std::wstring> names;
};

std::vector<Field> MakeFields()
{
    std::vector<Field> fields;
    for (int i = 0; i < kEventCount; ++i) {
        const std::wstring event = options::kEvents[static_cast<size_t>(i)];
        fields.push_back({IDC_OPTIONS_EVENT_LABEL + i, Events, kEventTexts[i], {event}});
        fields.push_back({IDC_OPTIONS_CANCEL_TEXT + i, Events, std::wstring(L"Cancel on error of the ") + kEventTexts[i],
                          {event + L"CancelOnError"}});
    }
    fields.push_back({IDC_OPTIONS_WHEN_LABEL, Events, L"Execute when", {kExecuteWhen}});
    const wchar_t* pictures[]{L"Application icon", L"Logo 150x150", L"Logo 44x44"};
    for (int i = 0; i < 3; ++i) {
        fields.push_back({IDC_OPTIONS_ICON_LABEL + i, Icons, pictures[i], {kPictures[i]}});
    }
    fields.push_back({IDC_OPTIONS_INCLUDE_TEXT, Version, L"Include version information", {kInclude}});
    const wchar_t* numbers[]{L"Major version", L"Minor version", L"Release", L"Build"};
    for (int i = 0; i < 4; ++i) {
        fields.push_back({IDC_OPTIONS_NUMBER_LABEL + i, Version, numbers[i], {options::kVersionNames[static_cast<size_t>(i)]}});
    }
    fields.push_back({IDC_OPTIONS_BUILD_LABEL, Version, L"Build number options", {kAutoGenerate, kAutoIncrement}});
    const wchar_t* flags[]{L"Debug build", L"Pre-release", L"DLL", L"Special build", L"Private build"};
    for (int i = 0; i < 5; ++i) {
        fields.push_back({IDC_OPTIONS_FLAG_TEXT + i, Version, flags[i], {kFlags[i]}});
    }
    fields.push_back({IDC_OPTIONS_LOCALE_LABEL, Version, L"Language", {kLocale}});
    fields.push_back({IDC_OPTIONS_KEYS_LABEL, Version, L"Keys", {kKeys}});
    fields.push_back({IDC_OPTIONS_MANIFEST_LABEL, Manifest, L"Manifest file", {kManifest}});
    fields.push_back({IDC_OPTIONS_STYLES_LABEL, Appearance, L"Custom styles", {kStyles}});
    fields.push_back({IDC_OPTIONS_SYMTABS_LABEL, Symbols, L"Modules", {kSymbolTables}});
    fields.push_back({IDC_OPTIONS_ENV_LABEL, Environment, L"Environment variables", {kEnvironment}});
    fields.push_back({IDC_OPTIONS_IMPORTS_LABEL, Packages, L"Runtime package import libraries", {kImports}});
    for (const TextOption& option : kTexts) {
        fields.push_back({option.label, option.page, option.text, {option.name}});
    }
    for (const CheckOption& option : kChecks) {
        fields.push_back({option.label, option.page, option.text, {option.name}});
    }
    for (const ChoiceOption& option : kChoices) {
        fields.push_back({option.label, Manifest, option.text, {option.name}});
    }
    return fields;
}

struct Picture {
    HICON icon = nullptr;
    std::unique_ptr<Gdiplus::Bitmap> bitmap;
    ~Picture() { Clear(); }
    void Clear()
    {
        if (icon) {
            DestroyIcon(std::exchange(icon, nullptr));
        }
        bitmap.reset();
    }
};

struct Dialog {
    std::filesystem::path project;
    std::filesystem::path mainSource;
    Editor editor;
    startcode::Start start; ///< In the main source.
    Editor::Level level;
    const EventValues& values;
    std::vector<Field> fields = MakeFields();
    Page page     = Events;
    bool setting  = false; ///< The controls change without the user.
    HFONT normal  = nullptr;
    HFONT bold    = nullptr;
    Picture pictures[3];
    PairList keys;
    PairList symbolTables;
    PairList environment;
    std::vector<options::Style> styles; ///< Those that are listed, in the order of the list.
};

HWND Item(HWND hwnd, int id)
{
    return GetDlgItem(hwnd, id);
}

std::wstring TextOf(HWND control)
{
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(control)), L'\0');
    GetWindowTextW(control, text.data(), static_cast<int>(text.size()) + 1);
    return text;
}

std::wstring SelectedText(HWND list)
{
    const int index = ListBox_GetCurSel(list);
    std::wstring text(index < 0 ? 0 : static_cast<size_t>(ListBox_GetTextLen(list, index)), L'\0');
    if (index >= 0) {
        ListBox_GetText(list, index, text.data());
    }
    return text;
}

bool IsTrue(const std::wstring& value)
{
    return EqualNoCase(value, L"true");
}

// --- Levels ---

std::wstring ConfigurationText(const ProjectLevels::Configuration& configuration)
{
    return configuration.parent.empty() ? L"All configurations" : configuration.name;
}

std::wstring LevelText(const Dialog& dialog, const Editor::Level& level)
{
    const auto& configurations = dialog.editor.Levels().configurations;
    const auto it = std::ranges::find(configurations, level.configuration, &ProjectLevels::Configuration::key);
    const std::wstring configuration = it == configurations.end() ? level.configuration : ConfigurationText(*it);
    return configuration + L", " + (level.platform.empty() ? L"all platforms" : PlatformDisplayName(level.platform));
}

/// The ones that the project builds for.
std::vector<std::wstring> Platforms(const Dialog& dialog)
{
    std::vector<std::wstring> result;
    for (const ProjectLevels::Platform& platform : dialog.editor.Levels().platforms) {
        if (platform.enabled || platform.name == dialog.level.platform) {
            result.push_back(platform.name);
        }
    }
    return result;
}

/// What the project gets built for, in words. The level that is shown has to apply there if only that matters.
template <typename Filter> std::vector<Editor::Level> BuiltLevels(const Dialog& dialog, bool shown, Filter filter)
{
    std::vector<Editor::Level> result;
    const ProjectLevels& levels = dialog.editor.Levels();
    for (const ProjectLevels::Configuration& configuration : levels.configurations) {
        for (const ProjectLevels::Platform& platform : levels.platforms) {
            const Editor::Level built{configuration.key, platform.name};
            const std::vector<std::wstring> applied = options::LevelsOf(levels, built.configuration, built.platform);
            if (!configuration.parent.empty() && platform.enabled &&
                (!shown || std::ranges::find(applied, dialog.level.Key()) != applied.end()) && filter(built)) {
                result.push_back(built);
            }
        }
    }
    return result;
}

std::wstring LevelTexts(const Dialog& dialog, const std::vector<Editor::Level>& levels)
{
    std::wstring text;
    for (const Editor::Level& level : levels) {
        text += (text.empty() ? L"" : L" / ") + LevelText(dialog, level);
    }
    return text;
}

/// What the level sets itself, with the macros for inherited values, otherwise the inherited value.
std::wstring ShownValue(const Dialog& dialog, const std::wstring& name)
{
    return dialog.editor.Own(dialog.level, name).value_or(dialog.editor.Get(dialog.level, name));
}

/// The place of a path in the project; empty if there is none.
std::filesystem::path FullPath(const Dialog& dialog, const std::wstring& stored)
{
    const std::wstring path = dialog.editor.Expand(dialog.level, stored);
    return path.empty() ? std::filesystem::path() : (dialog.project.parent_path() / path).lexically_normal();
}

// --- Icons ---

/// The sizes in an .ico file, such as "16, 32, 256"; empty if it is none.
std::wstring IconSizes(const std::string& bytes)
{
    const auto byte = [&bytes](size_t at) { return static_cast<unsigned char>(bytes[at]); };
    if (bytes.size() < 6 || byte(0) != 0 || byte(1) != 0 || byte(2) != 1 || byte(3) != 0) {
        return {};
    }
    std::vector<int> sizes;
    const size_t count = byte(4) + 256U * byte(5);
    for (size_t i = 0; i < count && 6 + 16 * (i + 1) <= bytes.size(); ++i) {
        const int width = byte(6 + 16 * i);
        sizes.push_back(width == 0 ? 256 : width);
    }
    std::ranges::sort(sizes);
    sizes.erase(std::ranges::unique(sizes).begin(), sizes.end());
    std::wstring text;
    for (const int size : sizes) {
        text += (text.empty() ? L"" : L", ") + std::to_wstring(size);
    }
    return text;
}

std::filesystem::path PicturePath(const Dialog& dialog, int index)
{
    return FullPath(dialog, dialog.editor.Get(dialog.level, kPictures[index]));
}

constexpr int kPictureEdge = 2; // pixels around a picture

/// Of the picture in its control.
int SideIn(const RECT& place)
{
    return static_cast<int>(std::min(place.right - place.left, place.bottom - place.top)) - 2 * kPictureEdge;
}

/// Reads the picture and tells what is wrong with it.
void LoadPicture(HWND hwnd, Dialog& dialog, int index)
{
    Picture& picture = dialog.pictures[index];
    picture.Clear();
    std::wstring info;
    std::string bytes;
    if (const std::filesystem::path path = PicturePath(dialog, index); path.empty()) {
        info = L"None";
    } else if (const std::wstring error = ReadFileBytes(path, bytes); !error.empty()) {
        info = L"Cannot be read: " + error;
    } else if (kPictureSizes[index] == 0) {
        const std::wstring sizes = IconSizes(bytes);
        RECT place{};
        GetClientRect(Item(hwnd, IDC_OPTIONS_ICON_PICTURE + index), &place);
        const int size = SideIn(place);
        picture.icon = sizes.empty() ? nullptr
                                     : static_cast<HICON>(LoadImageW(nullptr, path.c_str(), IMAGE_ICON, size, size, LR_LOADFROMFILE));
        info = picture.icon ? L"Sizes: " + sizes : L"This is not an icon.";
    } else {
        ComPtr<IStream> stream;
        stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(bytes.data()), static_cast<UINT>(bytes.size())));
        auto bitmap = stream ? std::make_unique<Gdiplus::Bitmap>(stream.Get()) : nullptr;
        if (!bitmap || bitmap->GetLastStatus() != Gdiplus::Ok || bitmap->GetWidth() == 0) {
            info = L"This is not a picture.";
        } else {
            const auto width  = static_cast<int>(bitmap->GetWidth());
            const auto height = static_cast<int>(bitmap->GetHeight());
            info = std::format(L"{} x {} pixels", width, height);
            if (width != kPictureSizes[index] || height != kPictureSizes[index]) {
                info += std::format(L", but it should have {0} x {0}", kPictureSizes[index]);
            }
            picture.bitmap = std::move(bitmap);
        }
    }
    SetDlgItemTextW(hwnd, IDC_OPTIONS_ICON_INFO + index, info.c_str());
    InvalidateRect(Item(hwnd, IDC_OPTIONS_ICON_PICTURE + index), nullptr, TRUE);
}

void DrawPicture(const DRAWITEMSTRUCT& draw, const Picture& picture)
{
    RECT area = draw.rcItem;
    FillRect(draw.hDC, &area, Theme::Brush(Theme::Colors().window));
    FrameRect(draw.hDC, &area, Theme::Brush(Theme::Colors().shadow));
    const int side = SideIn(area);
    const int x = area.left + (area.right - area.left - side) / 2;
    const int y = area.top + (area.bottom - area.top - side) / 2;
    if (picture.icon) {
        DrawIconEx(draw.hDC, x, y, picture.icon, side, side, 0, nullptr, DI_NORMAL);
    } else if (picture.bitmap) {
        Gdiplus::Graphics graphics(draw.hDC);
        graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        graphics.DrawImage(picture.bitmap.get(), Gdiplus::Rect(x, y, side, side));
    }
}

/// Relative to the project, or to the installation of C++Builder if it is a part of that.
std::wstring StoredPath(const Dialog& dialog, const std::filesystem::path& file)
{
    if (!BdsLibFolder().empty()) {
        const std::wstring root = BdsLibFolder().parent_path().wstring() + L'\\';
        if (file.native().size() > root.size() && EqualNoCase(std::wstring_view(file.native()).substr(0, root.size()), root)) {
            return L"$(BDS)\\" + file.native().substr(root.size());
        }
    }
    return ProjectEdit::RelativePath(file, dialog.project.parent_path());
}

/// Asks for a file or a folder; empty if the user does not choose one.
///
/// @param present  Where to start.
/// @param type     What to show first; nullptr for a folder.
std::filesystem::path BrowsePath(HWND hwnd, const Dialog& dialog, const std::filesystem::path& present,
                                 const COMDLG_FILTERSPEC* type)
{
    ComPtr<IFileOpenDialog> open;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&open)))) {
        return {};
    }
    if (type) {
        const COMDLG_FILTERSPEC types[]{*type, {L"All files (*.*)", L"*.*"}};
        open->SetFileTypes(ARRAYSIZE(types), types);
    } else {
        FILEOPENDIALOGOPTIONS flags{};
        open->GetOptions(&flags);
        open->SetOptions(flags | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    }
    ComPtr<IShellItem> start;
    std::error_code error;
    std::filesystem::path folder = type ? present.parent_path() : present;
    if (folder.empty() || !std::filesystem::is_directory(folder, error)) {
        folder = dialog.project.parent_path();
    }
    if (SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&start)))) {
        open->SetFolder(start.Get());
    }
    std::filesystem::path result;
    ComPtr<IShellItem> item;
    wchar_t* path = nullptr;
    if (open->Show(hwnd) == S_OK && SUCCEEDED(open->GetResult(&item)) &&
        SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        result = path;
        CoTaskMemFree(path);
    }
    return result;
}

void BrowsePicture(HWND hwnd, const Dialog& dialog, int index)
{
    constexpr COMDLG_FILTERSPEC icon{L"Icons (*.ico)", L"*.ico"};
    constexpr COMDLG_FILTERSPEC logo{L"Pictures (*.png)", L"*.png"};
    const std::filesystem::path file =
        BrowsePath(hwnd, dialog, PicturePath(dialog, index), kPictureSizes[index] == 0 ? &icon : &logo);
    if (!file.empty()) {
        SetDlgItemTextW(hwnd, IDC_OPTIONS_ICON_PATH + index, StoredPath(dialog, file).c_str()); // EN_CHANGE sets it
    }
}

void BrowseText(HWND hwnd, const Dialog& dialog, const TextOption& option)
{
    constexpr COMDLG_FILTERSPEC programs{L"Programs (*.exe)", L"*.exe"};
    const std::wstring present = TrimmedText(Item(hwnd, option.id));
    const std::filesystem::path path = BrowsePath(
        hwnd, dialog, option.list ? std::filesystem::path() : FullPath(dialog, present),
        option.browse == Browse::File ? &programs : nullptr);
    if (!path.empty()) {
        const std::wstring stored = StoredPath(dialog, path);
        SetDlgItemTextW(hwnd, option.id,
                        (option.list && !present.empty() ? stored + L';' + present : stored).c_str()); // EN_CHANGE sets it
    }
}

// --- State ---

/// Where the program gets another version than the one of the numbers: that is the FileVersion of the keys, which can be
/// on another level.
std::wstring VersionNote(const Dialog& dialog)
{
    const Editor& editor = dialog.editor;
    std::wstring version;
    const std::vector<Editor::Level> others = BuiltLevels(dialog, true, [&](const Editor::Level& built) {
        options::Version numbers{};
        for (size_t i = 0; i < numbers.size(); ++i) {
            numbers[i] = _wtoi(editor.Get(built, options::kVersionNames[i]).c_str());
        }
        for (const options::Pair& key : options::SplitPairs(editor.Get(built, kKeys))) {
            if (EqualNoCase(key.name, L"FileVersion") && options::ParseVersion(key.value) != numbers) {
                version = key.value;
                return true;
            }
        }
        return false;
    });
    return others.empty() ? L""
                          : L"\nThe program gets its version from FileVersion of the keys. That is not the one of the "
                            L"numbers, but " + version + L", for " + LevelTexts(dialog, others) + L'.';
}

std::vector<options::Style> StylesOf(const Dialog& dialog, const Editor::Level& level)
{
    return options::SplitStyles(dialog.editor.Get(level, kStyles));
}

bool HasStyle(const std::vector<options::Style>& styles, const std::wstring& name)
{
    return std::ranges::any_of(styles, [&name](const options::Style& style) { return EqualNoCase(style.name, name); });
}

bool IsVcl(const Dialog& dialog)
{
    const std::vector<Property>& general = dialog.editor.Levels().general;
    const auto it = std::ranges::find(general, L"FrameworkType", &Property::name);
    return it != general.end() && EqualNoCase(it->value, L"VCL");
}

/// About the options in the main source, which have no levels.
std::wstring MainSourceNote(const Dialog& dialog)
{
    const startcode::Start& start = dialog.start;
    const std::wstring file = dialog.mainSource.filename().wstring();
    const bool forms = dialog.page == Forms;
    const std::wstring what = forms ? L"The forms" : L"The title, the help file and the default style";
    if (dialog.mainSource.empty()) {
        return what + L" cannot be changed, as the main source of the project was not found.";
    }
    std::wstring note = what + L" are in " + file + L", for all configurations and platforms.";
    if (const std::wstring& problem = !start.problem.empty() || !forms ? start.problem : start.formsProblem;
        !problem.empty()) {
        note += L" They cannot be changed here, as " + problem + L'.';
    }
    if (forms) {
        return note;
    }
    for (const auto& [value, text] : {std::pair{&start.title, L"title"}, {&start.helpFile, L"help file"},
                                      {&start.style, L"default style"}}) {
        if (value->fixed) {
            note += std::wstring(L" The ") + text + L" can only be changed in the source.";
        }
    }
    const std::wstring& style = start.style.text;
    if (!style.empty() && !start.style.fixed && !EqualNoCase(style, kWindowsStyle)) {
        const std::vector<Editor::Level> without = BuiltLevels(
            dialog, false, [&](const Editor::Level& built) { return !HasStyle(StylesOf(dialog, built), style); });
        if (!without.empty()) {
            note += L"\n" + style + L" does not apply for " + LevelTexts(dialog, without) +
                    L", as it is not among the custom styles there.";
        }
    }
    return note;
}

/// What is bold, and the note about what a change does.
void ShowState(HWND hwnd, Dialog& dialog)
{
    const Editor& editor = dialog.editor;
    bool any = false;
    std::vector<std::pair<std::wstring, std::vector<std::wstring>>> below; // by property, with the levels
    for (const Field& field : dialog.fields) {
        if (field.page != dialog.page) {
            continue;
        }
        bool own = false;
        std::vector<std::wstring> levels;
        for (const std::wstring& name : field.names) {
            own = own || editor.Own(dialog.level, name).has_value();
            for (const Editor::Level& level : editor.SetBelow(dialog.level, name)) {
                const auto event = std::ranges::find_if(options::kEvents, [&name](std::wstring_view other) { return name == other; });
                const std::optional<std::wstring> value = editor.Own(level, name);
                if (event != options::kEvents.end() && value && options::SplitCommands(*value, *event).inherited) {
                    continue; // it runs the commands of this level as well
                }
                if (const std::wstring text = LevelText(dialog, level); std::ranges::find(levels, text) == levels.end()) {
                    levels.push_back(text);
                }
            }
        }
        any = any || own;
        const HWND label = Item(hwnd, field.label);
        const HFONT font = own ? dialog.bold : dialog.normal;
        if (GetWindowFont(label) != font) {
            SetWindowFont(label, font, TRUE);
        }
        if (!levels.empty()) {
            below.emplace_back(field.text, std::move(levels));
        }
    }
    EnableWindow(Item(hwnd, IDC_OPTIONS_RESET), any);

    std::wstring note = L"You are editing: " + LevelText(dialog, dialog.level) +
                        L". Bold names are set there, the others are inherited. A right click on a bold one resets it.";
    if (dialog.page == Version) {
        note += VersionNote(dialog);
    }
    if (dialog.page == Appearance) {
        note += L'\n' + MainSourceNote(dialog);
    } else if (dialog.page == Forms) {
        note = MainSourceNote(dialog);
    } else if (dialog.page == Packages) {
        note += L"\nFor Windows 64-bit this also decides whether the C++ runtime library is a DLL. The import libraries are "
                L"those that C++Builder chooses from; what the program is linked with is shown at Requires in the tree.";
    }
    if (!below.empty()) {
        note += L"\nNot for ";
        // Mostly one level sets several of them.
        const std::vector<std::wstring>& levels = below.front().second;
        for (size_t i = 0; i < levels.size(); ++i) {
            note += (i == 0 ? L"" : L" / ") + levels[i];
        }
        note += L", which has its own: ";
        bool first = true;
        for (const auto& [text, others] : below) {
            if (others == levels) {
                note += (first ? L"" : L", ") + text;
                first = false;
            }
        }
        note += std::ranges::any_of(below, [&levels](const auto& other) { return other.second != levels; })
                    ? L"; and others."
                    : L".";
    }
    if (TextOf(Item(hwnd, IDC_OPTIONS_NOTE)) != note) {
        SetDlgItemTextW(hwnd, IDC_OPTIONS_NOTE, note.c_str());
    }
}

/// Selects the language, and adds one that Windows does not know.
void ShowLocale(HWND hwnd, const std::wstring& value)
{
    const HWND combo = Item(hwnd, IDC_OPTIONS_LOCALE);
    const auto id = static_cast<LPARAM>(_wtoi(value.c_str()));
    int index = 0;
    while (index < ComboBox_GetCount(combo) && ComboBox_GetItemData(combo, index) != id) {
        ++index;
    }
    if (index == ComboBox_GetCount(combo)) {
        index = ComboBox_AddString(combo, std::format(L"Unknown (${:04X})", id).c_str());
        ComboBox_SetItemData(combo, index, id);
    }
    ComboBox_SetCurSel(combo, index);
}

/// Selects the value, and adds one that C++Builder does not know.
void ShowChoice(HWND hwnd, const ChoiceOption& option, const std::wstring& value)
{
    const HWND combo = Item(hwnd, option.id);
    while (ComboBox_GetCount(combo) > static_cast<int>(option.values.size())) {
        ComboBox_DeleteString(combo, ComboBox_GetCount(combo) - 1);
    }
    const auto it = std::ranges::find_if(option.values, [&value](const auto& other) { return value == other.first; });
    ComboBox_SetCurSel(combo, value.empty()                ? 0
                              : it != option.values.end() ? static_cast<int>(it - option.values.begin())
                                                          : ComboBox_AddString(combo, value.c_str()));
}

// --- Manifest ---

enum ManifestKind { NoManifest, AutoManifest, CustomManifest };

ManifestKind ManifestKindOf(const std::wstring& value)
{
    if (value.empty() || EqualNoCase(value, kNoManifest) || EqualNoCase(value, L"None")) {
        return NoManifest;
    }
    return EqualNoCase(std::filesystem::path(value).filename().native(), L"default_app.manifest") ? AutoManifest
                                                                                                   : CustomManifest;
}

/// The file and what is wrong with it. The field stays as it is, as it is being typed into.
void ShowManifestState(HWND hwnd, const Dialog& dialog)
{
    const std::wstring value = dialog.editor.Get(dialog.level, kManifest);
    const ManifestKind kind  = ManifestKindOf(value);
    ComboBox_SetCurSel(Item(hwnd, IDC_OPTIONS_MANIFEST), kind);
    std::wstring info;
    std::string bytes;
    if (kind == NoManifest) {
        info = L"The program gets no manifest.";
    } else if (const std::wstring error = ReadFileBytes(FullPath(dialog, value), bytes); !error.empty()) {
        info = L"Cannot be read, so the program gets no manifest: " + error;
    }
    SetDlgItemTextW(hwnd, IDC_OPTIONS_CUSTOM_INFO, info.c_str());
}

void ShowManifest(HWND hwnd, const Dialog& dialog)
{
    const std::wstring value = dialog.editor.Get(dialog.level, kManifest);
    const bool custom = ManifestKindOf(value) == CustomManifest;
    SetDlgItemTextW(hwnd, IDC_OPTIONS_CUSTOM, custom ? value.c_str() : L"");
    EnableWindow(Item(hwnd, IDC_OPTIONS_CUSTOM), custom);
    ShowManifestState(hwnd, dialog);
}

/// Asks for the manifest. Without one it stays as it is.
void BrowseManifest(HWND hwnd, Dialog& dialog)
{
    constexpr COMDLG_FILTERSPEC type{L"Manifests (*.manifest)", L"*.manifest"};
    const std::wstring present = dialog.editor.Get(dialog.level, kManifest);
    const std::filesystem::path file = BrowsePath(
        hwnd, dialog, ManifestKindOf(present) == CustomManifest ? FullPath(dialog, present) : std::filesystem::path(),
        &type);
    if (!file.empty()) {
        dialog.editor.Set(dialog.level, kManifest, StoredPath(dialog, file));
    }
}

// --- Appearance ---

void ShowDefaultStyle(HWND hwnd, const Dialog& dialog)
{
    const HWND combo = Item(hwnd, IDC_OPTIONS_STYLE);
    ComboBox_ResetContent(combo);
    ComboBox_AddString(combo, kWindowsStyle);
    std::vector<std::wstring> names{kWindowsStyle};
    for (const options::Style& style : StylesOf(dialog, dialog.level)) {
        if (!style.name.empty()) {
            names.push_back(style.name);
            ComboBox_AddString(combo, style.name.c_str());
        }
    }
    const std::wstring& present = dialog.start.style.text;
    const auto it = std::ranges::find_if(names, [&present](const std::wstring& name) { return EqualNoCase(name, present); });
    ComboBox_SetCurSel(combo, present.empty()       ? 0
                              : it != names.end() ? static_cast<int>(it - names.begin())
                                                  : ComboBox_AddString(combo, present.c_str()));
}

/// The installed styles and those that only the project has, checked if they apply.
void ShowStyles(HWND hwnd, Dialog& dialog)
{
    dialog.styles.clear();
    for (const VclStyle& style : InstalledStyles()) {
        dialog.styles.push_back(
            options::MakeStyle(style.name, L"$(BDSCOMMONDIR)\\Styles\\" + style.file.filename().wstring()));
    }
    const std::vector<options::Style> chosen = StylesOf(dialog, dialog.level);
    for (const options::Style& style : chosen) {
        if (!style.name.empty() && !HasStyle(dialog.styles, style.name)) {
            dialog.styles.push_back(style);
        }
    }
    const HWND list = Item(hwnd, IDC_OPTIONS_STYLES);
    const int top   = ListView_GetTopIndex(list);
    SetWindowRedraw(list, FALSE);
    ListView_DeleteAllItems(list);
    for (size_t i = 0; i < dialog.styles.size(); ++i) {
        LVITEMW item{};
        item.mask    = LVIF_TEXT;
        item.iItem   = static_cast<int>(i);
        item.pszText = const_cast<wchar_t*>(dialog.styles[i].name.c_str());
        ListView_InsertItem(list, &item);
        ListView_SetCheckState(list, item.iItem, HasStyle(chosen, dialog.styles[i].name));
    }
    ListView_EnsureVisible(list, static_cast<int>(dialog.styles.size()) - 1, FALSE);
    ListView_EnsureVisible(list, top, FALSE);
    SetWindowRedraw(list, TRUE);
    InvalidateRect(list, nullptr, TRUE);
    ShowDefaultStyle(hwnd, dialog);
}

/// Adds a style to the project or removes it, then also as the default.
void SetStyle(HWND hwnd, Dialog& dialog, const options::Style& style, bool chosen)
{
    std::vector<options::Style> styles = StylesOf(dialog, dialog.level);
    if (HasStyle(styles, style.name) == chosen) {
        return;
    }
    if (chosen) {
        styles.push_back(style);
    } else {
        std::erase_if(styles, [&style](const options::Style& other) { return EqualNoCase(other.name, style.name); });
    }
    dialog.editor.Set(dialog.level, kStyles, options::JoinStyles(styles));
    startcode::Value& present = dialog.start.style;
    const auto linked = [&](const Editor::Level& built) { return HasStyle(StylesOf(dialog, built), style.name); };
    if (!chosen && !present.fixed && EqualNoCase(present.text, style.name) &&
        BuiltLevels(dialog, false, linked).empty()) {
        present.text.clear();
    }
    dialog.setting = true;
    ShowDefaultStyle(hwnd, dialog);
    dialog.setting = false;
    ShowState(hwnd, dialog);
}

// --- Forms ---

void FillForms(HWND list, const std::vector<std::wstring>& names, const std::wstring& selected)
{
    SetWindowRedraw(list, FALSE);
    ListBox_ResetContent(list);
    for (const std::wstring& name : names) {
        ListBox_AddString(list, name.c_str());
    }
    const auto it = std::ranges::find(names, selected);
    ListBox_SetCurSel(list, it == names.end() ? -1 : static_cast<int>(it - names.begin()));
    SetWindowRedraw(list, TRUE);
    InvalidateRect(list, nullptr, TRUE);
}

/// The buttons fit the selection.
void ShowFormCommands(HWND hwnd, const Dialog& dialog)
{
    const startcode::Start& start = dialog.start;
    const bool editable = start.problem.empty() && start.formsProblem.empty() && !dialog.mainSource.empty();
    const int created   = ListBox_GetCurSel(Item(hwnd, IDC_OPTIONS_CREATED));
    for (const auto& [id, enabled] :
         {std::pair{IDC_OPTIONS_MAIN, true}, {IDC_OPTIONS_FORM_REMOVE, created >= 0},
          {IDC_OPTIONS_FORM_NONE, !start.created.empty()}, {IDC_OPTIONS_FORM_ALL, !start.others.empty()},
          {IDC_OPTIONS_FORM_ADD, ListBox_GetCurSel(Item(hwnd, IDC_OPTIONS_OTHERS)) >= 0},
          {IDC_OPTIONS_FORM_UP, created > 0},
          {IDC_OPTIONS_FORM_DOWN, created >= 0 && static_cast<size_t>(created) + 1 < start.created.size()}}) {
        const HWND control = Item(hwnd, id);
        if (GetFocus() == control && !(editable && enabled)) {
            SetFocus(Item(hwnd, start.created.empty() ? IDC_OPTIONS_OTHERS : IDC_OPTIONS_CREATED));
        }
        EnableWindow(control, editable && enabled);
    }
}

void ShowForms(HWND hwnd, const Dialog& dialog, const std::wstring& selected = {})
{
    const startcode::Start& start = dialog.start;
    FillForms(Item(hwnd, IDC_OPTIONS_CREATED), start.created, selected);
    FillForms(Item(hwnd, IDC_OPTIONS_OTHERS), start.others, selected);
    const HWND combo = Item(hwnd, IDC_OPTIONS_MAIN);
    ComboBox_ResetContent(combo);
    const std::wstring main = start.MainForm();
    for (const auto* names : {&start.created, &start.others}) {
        for (const std::wstring& name : *names) {
            if (!start.IsModule(name)) {
                const int index = ComboBox_AddString(combo, name.c_str());
                if (name == main) {
                    ComboBox_SetCurSel(combo, index);
                }
            }
        }
    }
    ShowFormCommands(hwnd, dialog);
}

/// What the buttons between the lists do. Returns false if it is none of them.
bool OnFormCommand(HWND hwnd, Dialog& dialog, int id)
{
    startcode::Start& start = dialog.start;
    std::wstring selected   = SelectedText(Item(hwnd, IDC_OPTIONS_CREATED));
    const auto created      = std::ranges::find(start.created, selected);
    const bool any          = created != start.created.end();
    const auto move = [](std::vector<std::wstring>& from, std::vector<std::wstring>& to) {
        to.insert(to.end(), from.begin(), from.end());
        from.clear();
    };
    switch (id) {
    case IDC_OPTIONS_FORM_REMOVE:
        if (any) {
            start.others.push_back(selected);
            start.created.erase(created);
        }
        break;
    case IDC_OPTIONS_FORM_NONE:
        move(start.created, start.others);
        break;
    case IDC_OPTIONS_FORM_ADD:
        selected = SelectedText(Item(hwnd, IDC_OPTIONS_OTHERS));
        if (std::erase(start.others, selected) > 0) {
            start.created.push_back(selected);
        }
        break;
    case IDC_OPTIONS_FORM_ALL:
        move(start.others, start.created);
        break;
    case IDC_OPTIONS_FORM_UP:
        if (any && created != start.created.begin()) {
            std::iter_swap(created, created - 1);
        }
        break;
    case IDC_OPTIONS_FORM_DOWN:
        if (any && created + 1 != start.created.end()) {
            std::iter_swap(created, created + 1);
        }
        break;
    default:
        return false;
    }
    ShowForms(hwnd, dialog, selected);
    return true;
}

/// Fills the controls with the values of the main source, which are the same for all levels.
void ShowMainSource(HWND hwnd, Dialog& dialog)
{
    const startcode::Start& start = dialog.start;
    const bool editable = start.problem.empty() && !dialog.mainSource.empty();
    dialog.setting = true;
    for (const auto& [id, value] : {std::pair{IDC_OPTIONS_TITLE, &start.title}, {IDC_OPTIONS_HELP, &start.helpFile}}) {
        SetDlgItemTextW(hwnd, id, value->text.c_str());
        EnableWindow(Item(hwnd, id), editable && !value->fixed);
    }
    EnableWindow(Item(hwnd, IDC_OPTIONS_HELP_LOAD), editable && !start.helpFile.fixed);
    EnableWindow(Item(hwnd, IDC_OPTIONS_STYLES), IsVcl(dialog));
    EnableWindow(Item(hwnd, IDC_OPTIONS_STYLE), editable && !start.style.fixed && IsVcl(dialog));
    ShowForms(hwnd, dialog);
    dialog.setting = false;
}

// --- Runtime packages ---

/// One on each line, as the list is long.
void ShowImports(HWND hwnd, const Dialog& dialog)
{
    std::wstring text;
    for (const std::wstring& entry : msbuild::SplitList(ShownValue(dialog, kImports))) {
        text += entry + L"\r\n";
    }
    SetDlgItemTextW(hwnd, IDC_OPTIONS_IMPORTS, text.c_str());
}

/// A semicolon separates them as well, so that a list can be pasted.
void ReadImports(HWND hwnd, Dialog& dialog)
{
    std::wstring text = TextOf(Item(hwnd, IDC_OPTIONS_IMPORTS));
    std::ranges::replace_if(text, [](wchar_t c) { return c == L'\r' || c == L'\n'; }, L';');
    std::wstring value;
    for (const std::wstring& entry : msbuild::SplitList(text)) {
        value += (value.empty() ? L"" : L";") + entry;
    }
    dialog.editor.Set(dialog.level, kImports, value);
}

// --- Levels and pages ---

void SetCommands(HWND hwnd, int index, const std::wstring& commands)
{
    std::wstring text;
    for (const wchar_t c : commands) {
        text += c == L'\n' ? L"\r\n" : std::wstring(1, c);
    }
    SetDlgItemTextW(hwnd, IDC_OPTIONS_COMMANDS + index, text.c_str());
}

/// Fills the controls with the values of the level.
void ShowLevel(HWND hwnd, Dialog& dialog)
{
    const Editor& editor = dialog.editor;
    const auto get = [&](const std::wstring& name) { return editor.Get(dialog.level, name); };
    const auto check = [&](int id, const std::wstring& name) {
        CheckDlgButton(hwnd, id, IsTrue(get(name)) ? BST_CHECKED : BST_UNCHECKED);
    };
    dialog.setting = true;
    for (int i = 0; i < kEventCount; ++i) {
        const wchar_t* event = options::kEvents[static_cast<size_t>(i)];
        const std::optional<std::wstring> own = editor.Own(dialog.level, event);
        const options::Commands commands = own ? options::SplitCommands(*own, event) : options::Commands{};
        SetCommands(hwnd, i, commands.text);
        CheckDlgButton(hwnd, IDC_OPTIONS_MERGE + i, commands.inherited ? BST_CHECKED : BST_UNCHECKED);
        std::wstring inherited =
            options::SplitCommands(editor.Inherited(dialog.level, event), event).text; // without a rest of the macro
        for (size_t at = inherited.find(L'\n'); at != std::wstring::npos; at = inherited.find(L'\n', at)) {
            inherited.replace(at, 1, L" && ");
        }
        SetDlgItemTextW(hwnd, IDC_OPTIONS_INHERITED + i, inherited.empty() ? L"" : (L"Inherited: " + inherited).c_str());
        check(IDC_OPTIONS_CANCEL + i, std::wstring(event) + L"CancelOnError");
    }
    ComboBox_SetCurSel(Item(hwnd, IDC_OPTIONS_WHEN), EqualNoCase(get(kExecuteWhen), L"TargetOutOfDate") ? 1 : 0);

    for (int i = 0; i < 3; ++i) {
        SetDlgItemTextW(hwnd, IDC_OPTIONS_ICON_PATH + i, get(kPictures[i]).c_str());
        LoadPicture(hwnd, dialog, i);
    }

    check(IDC_OPTIONS_INCLUDE, kInclude);
    for (int i = 0; i < 4; ++i) {
        SetDlgItemTextW(hwnd, IDC_OPTIONS_NUMBER + i, get(options::kVersionNames[static_cast<size_t>(i)]).c_str());
    }
    ComboBox_SetCurSel(Item(hwnd, IDC_OPTIONS_BUILD), IsTrue(get(kAutoIncrement)) ? 2 : IsTrue(get(kAutoGenerate)) ? 1 : 0);
    for (int i = 0; i < 5; ++i) {
        check(IDC_OPTIONS_FLAG + i, kFlags[i]);
    }
    ShowLocale(hwnd, get(kLocale));
    dialog.keys.Show(options::SplitPairs(get(kKeys)));

    ShowManifest(hwnd, dialog);
    ShowStyles(hwnd, dialog);
    for (const TextOption& option : kTexts) {
        SetDlgItemTextW(hwnd, option.id, ShownValue(dialog, option.name).c_str());
    }
    for (const CheckOption& option : kChecks) {
        check(option.id, option.name);
    }
    for (const ChoiceOption& option : kChoices) {
        ShowChoice(hwnd, option, get(option.name));
    }
    ShowImports(hwnd, dialog);
    dialog.symbolTables.Show(options::SplitPairs(ShownValue(dialog, kSymbolTables)));
    dialog.environment.Show(options::SplitPairs(ShownValue(dialog, kEnvironment)));
    dialog.setting = false;
    ShowState(hwnd, dialog);
}

void ShowPage(HWND hwnd, Dialog& dialog)
{
    for (int page = 0; page < Pages; ++page) {
        for (int id = kPages[page].first; id <= kPages[page].last; ++id) {
            if (const HWND control = Item(hwnd, id)) {
                ShowWindow(control, page == dialog.page ? SW_SHOW : SW_HIDE);
            }
        }
    }
    ShowState(hwnd, dialog);
}

void CloseCells(Dialog& dialog, bool apply)
{
    for (PairList* list : {&dialog.keys, &dialog.symbolTables, &dialog.environment}) {
        list->Close(apply);
    }
}

/// Takes over the keys of the version that were changed in their list.
void ReadKeys(HWND hwnd, Dialog& dialog)
{
    dialog.editor.SetKeys(dialog.level, dialog.keys.Pairs());
    dialog.setting = true;
    for (int i = 0; i < 4; ++i) { // FileVersion may have changed them
        const std::wstring number = dialog.editor.Get(dialog.level, options::kVersionNames[static_cast<size_t>(i)]);
        SetDlgItemTextW(hwnd, IDC_OPTIONS_NUMBER + i, number.c_str());
    }
    dialog.setting = false;
    ShowState(hwnd, dialog);
}

// --- Dialog ---

void FillLocales(HWND combo)
{
    ComboBox_SetItemData(combo, ComboBox_AddString(combo, L"Language neutral ($0000)"), 0);
    EnumSystemLocalesEx(
        [](LPWSTR name, DWORD, LPARAM data) -> BOOL {
            const auto combo = reinterpret_cast<HWND>(data);
            const LCID id = LocaleNameToLCID(name, 0);
            wchar_t text[200]{};
            DWORD neutral = 0; // a language without a country
            if (id != 0 && id != LOCALE_CUSTOM_UNSPECIFIED &&
                GetLocaleInfoEx(name, LOCALE_INEUTRAL | LOCALE_RETURN_NUMBER, reinterpret_cast<LPWSTR>(&neutral),
                                sizeof(neutral) / sizeof(wchar_t)) > 0 && !neutral &&
                GetLocaleInfoEx(name, LOCALE_SENGLISHDISPLAYNAME, text, ARRAYSIZE(text)) > 0) {
                const int index = ComboBox_AddString(combo, std::format(L"{} (${:04X})", text, id).c_str());
                ComboBox_SetItemData(combo, index, static_cast<LPARAM>(id));
            }
            return TRUE;
        },
        LOCALE_WINDOWS, reinterpret_cast<LPARAM>(combo), nullptr);
}

void OnInit(HWND hwnd, Dialog& dialog)
{
    SetWindowTextW(hwnd, (L"Project Options - " + dialog.project.filename().wstring()).c_str());
    dialog.normal = GetWindowFont(hwnd);
    LOGFONTW font{};
    GetObjectW(dialog.normal, sizeof(font), &font);
    font.lfWeight = FW_BOLD;
    dialog.bold   = CreateFontIndirectW(&font);

    const auto scale = [dpi = static_cast<int>(GetDpiForWindow(hwnd))](int value) {
        return MulDiv(value, dpi, USER_DEFAULT_SCREEN_DPI);
    };
    dialog.setting = true;
    const HWND pages = Item(hwnd, IDC_OPTIONS_PAGES);
    ListBox_SetItemHeight(pages, 0, scale(24));
    for (const PageControls& page : kPages) {
        ListBox_AddString(pages, page.title);
    }
    ListBox_SetCurSel(pages, dialog.page);

    const HWND configurations = Item(hwnd, IDC_OPTIONS_CONFIGURATION);
    for (const ProjectLevels::Configuration& configuration : dialog.editor.Levels().configurations) {
        const int index = ComboBox_AddString(configurations, ConfigurationText(configuration).c_str());
        if (configuration.key == dialog.level.configuration) {
            ComboBox_SetCurSel(configurations, index);
        }
    }
    const HWND platforms = Item(hwnd, IDC_OPTIONS_PLATFORM);
    ComboBox_AddString(platforms, L"All platforms");
    ComboBox_SetCurSel(platforms, 0);
    for (const std::wstring& platform : Platforms(dialog)) {
        const int index = ComboBox_AddString(platforms, PlatformDisplayName(platform).c_str());
        if (platform == dialog.level.platform) {
            ComboBox_SetCurSel(platforms, index);
        }
    }

    for (int i = 0; i < kEventCount; ++i) {
        SendDlgItemMessageW(hwnd, IDC_OPTIONS_COMMANDS + i, EM_SETLIMITTEXT, 0, 0);
    }
    SendDlgItemMessageW(hwnd, IDC_OPTIONS_IMPORTS, EM_SETLIMITTEXT, 0, 0);
    for (const wchar_t* text : {L"Always", L"Target is out of date"}) {
        ComboBox_AddString(Item(hwnd, IDC_OPTIONS_WHEN), text);
    }
    for (int i = 0; i < 4; ++i) {
        const HWND number = Item(hwnd, IDC_OPTIONS_NUMBER + i);
        const HWND spin   = Item(hwnd, IDC_OPTIONS_SPIN + i);
        Edit_LimitText(number, 5);
        SendMessageW(spin, UDM_SETBUDDY, reinterpret_cast<WPARAM>(number), 0);
        SendMessageW(spin, UDM_SETRANGE32, 0, 0xFFFF);
    }
    for (const wchar_t* text :
         {L"Do not change build number", L"Auto generate build number", L"Auto increment build number"}) {
        ComboBox_AddString(Item(hwnd, IDC_OPTIONS_BUILD), text);
    }
    FillLocales(Item(hwnd, IDC_OPTIONS_LOCALE));

    for (const ChoiceOption& option : kChoices) {
        for (const auto& [value, text] : option.values) {
            ComboBox_AddString(Item(hwnd, option.id), text);
        }
    }
    for (const wchar_t* text : {L"None", L"Generated by C++Builder", L"Custom"}) {
        ComboBox_AddString(Item(hwnd, IDC_OPTIONS_MANIFEST), text);
    }
    for (const int id : {IDC_OPTIONS_CREATED, IDC_OPTIONS_OTHERS}) {
        ListBox_SetItemHeight(Item(hwnd, id), 0, scale(18));
    }

    dialog.keys.Attach(Item(hwnd, IDC_OPTIONS_KEYS), Item(hwnd, IDC_OPTIONS_KEY_DELETE), {L"Key", L"Value"},
                       [hwnd, &dialog] { ReadKeys(hwnd, dialog); });
    const auto set = [hwnd, &dialog](const PairList& list, const wchar_t* name) {
        dialog.editor.Set(dialog.level, name, options::JoinPairs(list.Pairs()));
        ShowState(hwnd, dialog);
    };
    dialog.symbolTables.Attach(Item(hwnd, IDC_OPTIONS_SYMTABS), Item(hwnd, IDC_OPTIONS_SYMTAB_DELETE),
                               {L"Module", L"Path of the symbol table"},
                               [&dialog, set] { set(dialog.symbolTables, kSymbolTables); });
    dialog.environment.Attach(Item(hwnd, IDC_OPTIONS_ENV), Item(hwnd, IDC_OPTIONS_ENV_DELETE), {L"Variable", L"Value"},
                              [&dialog, set] { set(dialog.environment, kEnvironment); });
    const HWND styles = Item(hwnd, IDC_OPTIONS_STYLES);
    ListView_SetExtendedListViewStyle(styles, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    RECT client{};
    GetClientRect(styles, &client);
    LVCOLUMNW column{};
    column.mask = LVCF_WIDTH;
    column.cx   = client.right - GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(hwnd));
    ListView_InsertColumn(styles, 0, &column);

    Theme::ApplyToDialog(hwnd);
    Theme::ApplyToCheckBoxes(styles);
    ShowMainSource(hwnd, dialog);
    ShowLevel(hwnd, dialog);
    ShowPage(hwnd, dialog);
    SetFocus(pages);
}

void OnLevel(HWND hwnd, Dialog& dialog)
{
    CloseCells(dialog, true); // for the level that was shown
    const int configuration = ComboBox_GetCurSel(Item(hwnd, IDC_OPTIONS_CONFIGURATION));
    const int platform      = ComboBox_GetCurSel(Item(hwnd, IDC_OPTIONS_PLATFORM));
    const std::vector<std::wstring> platforms = Platforms(dialog);
    const auto& configurations = dialog.editor.Levels().configurations;
    if (configuration < 0 || static_cast<size_t>(configuration) >= configurations.size()) {
        return;
    }
    dialog.level = {configurations[static_cast<size_t>(configuration)].key,
                    platform > 0 && static_cast<size_t>(platform) <= platforms.size()
                        ? platforms[static_cast<size_t>(platform) - 1]
                        : std::wstring()};
    ShowLevel(hwnd, dialog);
}

void ReadCommands(HWND hwnd, Dialog& dialog, int index)
{
    const wchar_t* event = options::kEvents[static_cast<size_t>(index)];
    const options::Commands commands{TextOf(Item(hwnd, IDC_OPTIONS_COMMANDS + index)),
                                     IsDlgButtonChecked(hwnd, IDC_OPTIONS_MERGE + index) == BST_CHECKED};
    if (const std::wstring value = options::JoinCommands(commands, event);
        commands.inherited && options::SplitCommands(value, event).text.empty()) {
        dialog.editor.Reset(dialog.level, event);
    } else {
        dialog.editor.Set(dialog.level, event, value);
    }
}

/// The commands of the level in a window of their own, where they can be tried out.
void OpenScript(HWND hwnd, Dialog& dialog, int index)
{
    const auto& configurations = dialog.editor.Levels().configurations;
    const auto it = std::ranges::find(configurations, dialog.level.configuration, &ProjectLevels::Configuration::key);
    const bool base = it == configurations.end() || it->parent.empty(); // which cannot be built
    const wchar_t* event = options::kEvents[static_cast<size_t>(index)];
    std::wstring commands = TextOf(Item(hwnd, IDC_OPTIONS_COMMANDS + index));
    std::erase(commands, L'\r');
    const tools::Values values = dialog.values(base ? std::wstring() : it->name, dialog.level.platform);
    const Script script{std::wstring(kEventTexts[index]) + L", tried out for " + values(L"Config").value_or(L"") + L", " +
                            PlatformDisplayName(values(L"Platform").value_or(L"")),
                        Language::Batch,
                        commands,
                        events::Macros(),
                        values,
                        [&values](const std::wstring& text) { return events::Resolve(text, values); },
                        [&values, event](const std::wstring& text) { return events::Prepare(text, values, event); }};
    if (const std::optional<std::wstring> text = EditScript(hwnd, script)) {
        SetCommands(hwnd, index, *text);
        ReadCommands(hwnd, dialog, index); // a field with several lines does not tell that it was set
        ShowState(hwnd, dialog);
    }
    SetFocus(Item(hwnd, IDC_OPTIONS_COMMANDS + index));
}

void ReadNumbers(HWND hwnd, Dialog& dialog)
{
    options::Version version{};
    for (int i = 0; i < 4; ++i) {
        const std::wstring text = TextOf(Item(hwnd, IDC_OPTIONS_NUMBER + i));
        if (text.empty()) { // while it is being typed
            return;
        }
        version[static_cast<size_t>(i)] = std::min(_wtoi(text.c_str()), 0xFFFF);
    }
    dialog.editor.SetVersion(dialog.level, version);
    dialog.keys.Show(options::SplitPairs(dialog.editor.Get(dialog.level, kKeys)));
}

/// Likewise for the pages that have nothing but a property behind each control, and for the main source.
bool OnSimpleValue(HWND hwnd, Dialog& dialog, int id, int code)
{
    const HWND control = Item(hwnd, id);
    if (code == EN_CHANGE) {
        if (id == IDC_OPTIONS_TITLE || id == IDC_OPTIONS_HELP) {
            (id == IDC_OPTIONS_TITLE ? dialog.start.title : dialog.start.helpFile).text = TrimmedText(control);
            return true;
        }
        if (id == IDC_OPTIONS_CUSTOM) {
            dialog.editor.Set(dialog.level, kManifest, TrimmedText(control));
            ShowManifestState(hwnd, dialog);
            return true;
        }
        if (id == IDC_OPTIONS_IMPORTS) {
            ReadImports(hwnd, dialog);
            return true;
        }
        const auto it = std::ranges::find(kTexts, id, &TextOption::id);
        if (it != std::end(kTexts)) {
            dialog.editor.Set(dialog.level, it->name, TrimmedText(control));
        }
        return it != std::end(kTexts);
    }
    if (code == BN_CLICKED) {
        const auto it = std::ranges::find(kChecks, id, &CheckOption::id);
        if (it != std::end(kChecks)) {
            dialog.editor.Set(dialog.level, it->name, Button_GetCheck(control) == BST_CHECKED ? L"true" : L"false");
            return true;
        }
    }
    if (code != CBN_SELCHANGE) { // LBN_SELCHANGE is the same
        return false;
    }
    if (id == IDC_OPTIONS_STYLE) {
        const std::wstring style = TextOf(control);
        dialog.start.style.text = EqualNoCase(style, kWindowsStyle) ? L"" : style;
        return true;
    }
    if (id == IDC_OPTIONS_MAIN) {
        const std::wstring form = TextOf(control);
        dialog.start.SetMainForm(form);
        ShowForms(hwnd, dialog, form);
        return true;
    }
    if (id == IDC_OPTIONS_MANIFEST) {
        const int kind = ComboBox_GetCurSel(control);
        if (kind == CustomManifest) {
            BrowseManifest(hwnd, dialog);
        } else {
            dialog.editor.Set(dialog.level, kManifest, kind == AutoManifest ? kAutoManifest : kNoManifest);
        }
        dialog.setting = true;
        ShowManifest(hwnd, dialog);
        dialog.setting = false;
        return true;
    }
    for (const ChoiceOption& option : kChoices) {
        const int chosen = ComboBox_GetCurSel(control);
        if (option.id == id && chosen >= 0 && static_cast<size_t>(chosen) < option.values.size()) {
            dialog.editor.Set(dialog.level, option.name, option.values[static_cast<size_t>(chosen)].first);
            return true;
        }
    }
    return false;
}

/// Takes over the change in a control. Returns false if it is none with a value.
bool OnValue(HWND hwnd, Dialog& dialog, int id, int code)
{
    Editor& editor = dialog.editor;
    const auto within = [id](int first, int count) { return id >= first && id < first + count; };
    const auto setCheck = [&](const std::wstring& name) {
        editor.Set(dialog.level, name, IsDlgButtonChecked(hwnd, id) == BST_CHECKED ? L"true" : L"false");
    };
    if (code == EN_CHANGE && within(IDC_OPTIONS_COMMANDS, kEventCount)) {
        ReadCommands(hwnd, dialog, id - IDC_OPTIONS_COMMANDS);
    } else if (code == EN_CHANGE && within(IDC_OPTIONS_ICON_PATH, 3)) {
        const int index = id - IDC_OPTIONS_ICON_PATH;
        editor.Set(dialog.level, kPictures[index], TrimmedText(Item(hwnd, id)));
        LoadPicture(hwnd, dialog, index);
    } else if (code == EN_CHANGE && within(IDC_OPTIONS_NUMBER, 4)) {
        ReadNumbers(hwnd, dialog);
    } else if (code == BN_CLICKED && within(IDC_OPTIONS_MERGE, kEventCount)) {
        ReadCommands(hwnd, dialog, id - IDC_OPTIONS_MERGE);
    } else if (code == BN_CLICKED && within(IDC_OPTIONS_CANCEL, kEventCount)) {
        setCheck(std::wstring(options::kEvents[static_cast<size_t>(id - IDC_OPTIONS_CANCEL)]) + L"CancelOnError");
    } else if (code == BN_CLICKED && id == IDC_OPTIONS_INCLUDE) {
        setCheck(kInclude);
    } else if (code == BN_CLICKED && within(IDC_OPTIONS_FLAG, 5)) {
        setCheck(kFlags[id - IDC_OPTIONS_FLAG]);
    } else if (code == CBN_SELCHANGE && id == IDC_OPTIONS_WHEN) {
        editor.Set(dialog.level, kExecuteWhen, ComboBox_GetCurSel(Item(hwnd, id)) == 1 ? L"TargetOutOfDate" : L"Always");
    } else if (code == CBN_SELCHANGE && id == IDC_OPTIONS_BUILD) {
        const int chosen = ComboBox_GetCurSel(Item(hwnd, id));
        editor.Set(dialog.level, kAutoGenerate, chosen == 1 ? L"true" : L"false");
        editor.Set(dialog.level, kAutoIncrement, chosen == 2 ? L"true" : L"false");
    } else if (code == CBN_SELCHANGE && id == IDC_OPTIONS_LOCALE) {
        const HWND combo = Item(hwnd, id);
        editor.Set(dialog.level, kLocale, std::to_wstring(ComboBox_GetItemData(combo, ComboBox_GetCurSel(combo))));
    } else if (!OnSimpleValue(hwnd, dialog, id, code)) {
        return false;
    }
    ShowState(hwnd, dialog);
    return true;
}

void OnCommand(HWND hwnd, Dialog& dialog, int id, int code)
{
    if (dialog.setting || OnValue(hwnd, dialog, id, code)) {
        return;
    }
    // The texts of the check boxes are on their own, as a check box draws its text black in dark mode.
    if (code == STN_CLICKED || code == STN_DBLCLK) {
        for (const auto& [text, box, count] : {std::tuple{IDC_OPTIONS_CANCEL_TEXT, IDC_OPTIONS_CANCEL, kEventCount},
                                               std::tuple{IDC_OPTIONS_MERGE_TEXT, IDC_OPTIONS_MERGE, kEventCount},
                                               std::tuple{IDC_OPTIONS_INCLUDE_TEXT, IDC_OPTIONS_INCLUDE, 1},
                                               std::tuple{IDC_OPTIONS_FLAG_TEXT, IDC_OPTIONS_FLAG, 5}}) {
            if (id >= text && id < text + count) {
                SendDlgItemMessageW(hwnd, box + id - text, BM_CLICK, 0, 0);
                return;
            }
        }
        if (const auto it = std::ranges::find(kChecks, id, &CheckOption::label); it != std::end(kChecks)) {
            SendDlgItemMessageW(hwnd, it->id, BM_CLICK, 0, 0);
            return;
        }
        if (id >= IDC_OPTIONS_SCRIPT && id < IDC_OPTIONS_SCRIPT + kEventCount) {
            OpenScript(hwnd, dialog, id - IDC_OPTIONS_SCRIPT);
            return;
        }
        if (id >= IDC_OPTIONS_ICON_LOAD && id < IDC_OPTIONS_ICON_LOAD + 3) {
            BrowsePicture(hwnd, dialog, id - IDC_OPTIONS_ICON_LOAD);
            return;
        }
        if (id >= IDC_OPTIONS_ICON_DEFAULT && id < IDC_OPTIONS_ICON_DEFAULT + 3) {
            const int index = id - IDC_OPTIONS_ICON_DEFAULT;
            SetDlgItemTextW(hwnd, IDC_OPTIONS_ICON_PATH + index, options::StandardPicture(kPictures[index]).c_str());
            return;
        }
        if (const auto it = std::ranges::find(kTexts, id, &TextOption::load); id != 0 && it != std::end(kTexts)) {
            BrowseText(hwnd, dialog, *it);
            return;
        }
        if (OnFormCommand(hwnd, dialog, id)) {
            return;
        }
    }
    switch (id) {
    case IDC_OPTIONS_CREATED:
    case IDC_OPTIONS_OTHERS:
        if (code == LBN_SELCHANGE) {
            ListBox_SetCurSel(Item(hwnd, id == IDC_OPTIONS_CREATED ? IDC_OPTIONS_OTHERS : IDC_OPTIONS_CREATED), -1);
            ShowFormCommands(hwnd, dialog);
        } else if (code == LBN_DBLCLK && IsWindowEnabled(Item(hwnd, IDC_OPTIONS_MAIN))) {
            OnFormCommand(hwnd, dialog, id == IDC_OPTIONS_CREATED ? IDC_OPTIONS_FORM_REMOVE : IDC_OPTIONS_FORM_ADD);
        }
        break;
    case IDC_OPTIONS_CUSTOM_LOAD:
        BrowseManifest(hwnd, dialog);
        dialog.setting = true;
        ShowManifest(hwnd, dialog);
        dialog.setting = false;
        ShowState(hwnd, dialog);
        break;
    case IDC_OPTIONS_HELP_LOAD: {
        constexpr COMDLG_FILTERSPEC type{L"Help files (*.chm; *.hlp)", L"*.chm;*.hlp"};
        if (const std::filesystem::path file = BrowsePath(hwnd, dialog, {}, &type); !file.empty()) {
            // The program looks for a relative path from its own place on, so only a name makes sense.
            SetDlgItemTextW(hwnd, IDC_OPTIONS_HELP, file.filename().c_str());
        }
        break;
    }
    case IDC_OPTIONS_SYMTAB_ADD:
        dialog.symbolTables.Add();
        break;
    case IDC_OPTIONS_SYMTAB_DELETE:
        dialog.symbolTables.Delete();
        break;
    case IDC_OPTIONS_SYMTAB_UP:
        dialog.symbolTables.Move(-1);
        break;
    case IDC_OPTIONS_SYMTAB_DOWN:
        dialog.symbolTables.Move(1);
        break;
    case IDC_OPTIONS_ENV_ADD:
        dialog.environment.Add();
        break;
    case IDC_OPTIONS_ENV_DELETE:
        dialog.environment.Delete();
        break;
    case IDC_OPTIONS_PAGES:
        if (code == LBN_SELCHANGE) {
            CloseCells(dialog, true);
            dialog.page = static_cast<Page>(ListBox_GetCurSel(Item(hwnd, id)));
            ShowPage(hwnd, dialog);
        }
        break;
    case IDC_OPTIONS_CONFIGURATION:
    case IDC_OPTIONS_PLATFORM:
        if (code == CBN_SELCHANGE) {
            OnLevel(hwnd, dialog);
        }
        break;
    case IDC_OPTIONS_KEY_ADD:
        dialog.keys.Add();
        break;
    case IDC_OPTIONS_KEY_DELETE:
        dialog.keys.Delete();
        break;
    case IDC_OPTIONS_RESET:
        CloseCells(dialog, false);
        for (const Field& field : dialog.fields) {
            for (const std::wstring& name : field.names) {
                if (field.page == dialog.page) {
                    dialog.editor.Reset(dialog.level, name);
                }
            }
        }
        SetFocus(Item(hwnd, IDC_OPTIONS_PAGES)); // the button gets disabled
        ShowLevel(hwnd, dialog);
        break;
    case IDOK:
        CloseCells(dialog, true);
        EndDialog(hwnd, IDOK);
        break;
    case IDCANCEL:
        EndDialog(hwnd, IDCANCEL);
        break;
    default:
        break;
    }
}

/// On a bold name: back to the inherited value.
bool OnContextMenu(HWND hwnd, Dialog& dialog, POINT point)
{
    for (const Field& field : dialog.fields) {
        RECT rect{};
        GetWindowRect(Item(hwnd, field.label), &rect);
        if (field.page != dialog.page || !PtInRect(&rect, point)) {
            continue;
        }
        const bool own = std::ranges::any_of(
            field.names, [&dialog](const std::wstring& name) { return dialog.editor.Own(dialog.level, name).has_value(); });
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING | (own ? MF_ENABLED : MF_GRAYED), 1, L"Use the &Inherited Value");
        const int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd, nullptr);
        DestroyMenu(menu);
        if (chosen == 1) {
            for (const std::wstring& name : field.names) {
                dialog.editor.Reset(dialog.level, name);
            }
            ShowLevel(hwnd, dialog);
        }
        return true;
    }
    return false;
}

bool OnNotify(HWND hwnd, Dialog& dialog, NMHDR& header, LRESULT& result)
{
    if (header.code == NM_CUSTOMDRAW) {
        return Theme::DrawListView(reinterpret_cast<LPARAM>(&header), result);
    }
    switch (header.idFrom) {
    case IDC_OPTIONS_KEYS:
        return dialog.keys.OnNotify(header);
    case IDC_OPTIONS_SYMTABS:
        return dialog.symbolTables.OnNotify(header);
    case IDC_OPTIONS_ENV:
        return dialog.environment.OnNotify(header);
    case IDC_OPTIONS_STYLES:
        if (header.code == LVN_ITEMCHANGED) {
            const auto& change = reinterpret_cast<const NMLISTVIEW&>(header);
            const auto item = static_cast<size_t>(change.iItem);
            if (change.iItem >= 0 && item < dialog.styles.size() &&
                ((change.uNewState ^ change.uOldState) & LVIS_STATEIMAGEMASK) != 0) {
                SetStyle(hwnd, dialog, dialog.styles[item], ListView_GetCheckState(header.hwndFrom, change.iItem));
            }
            return true;
        }
        return false;
    default:
        return false;
    }
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG:
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        OnInit(hwnd, *reinterpret_cast<Dialog*>(lParam));
        return FALSE; // the focus is set
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return Theme::ColorText(wParam);
    case WM_DRAWITEM: {
        const auto& draw = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (draw.CtlType == ODT_STATIC && dialog) {
            DrawPicture(draw, dialog->pictures[std::clamp(static_cast<int>(draw.CtlID) - IDC_OPTIONS_ICON_PICTURE, 0, 2)]);
        } else {
            DrawListLine(draw);
        }
        return TRUE;
    }
    case WM_COMMAND:
        if (dialog) {
            OnCommand(hwnd, *dialog, LOWORD(wParam), HIWORD(wParam));
            return TRUE;
        }
        break;
    case WM_NOTIFY: {
        LRESULT result = 0;
        if (dialog && !dialog->setting && OnNotify(hwnd, *dialog, *reinterpret_cast<NMHDR*>(lParam), result)) {
            SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, result);
            return TRUE;
        }
        break;
    }
    case WM_CONTEXTMENU:
        return dialog && OnContextMenu(hwnd, *dialog, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
    case WM_DESTROY:
        if (dialog) {
            for (const Field& field : dialog->fields) {
                SetWindowFont(Item(hwnd, field.label), dialog->normal, FALSE);
            }
            DeleteObject(std::exchange(dialog->bold, nullptr));
        }
        break;
    default:
        break;
    }
    return FALSE;
}

} // namespace

std::optional<ProjectOptions> EditOptions(HWND owner, const std::filesystem::path& project,
                                          const std::filesystem::path& mainSource, ProjectOptions options,
                                          const Editor::Level& level, const EventValues& values, OptionsPage page)
{
    Dialog dialog{project, mainSource, std::move(options.editor), std::move(options.start), level, values};
    dialog.page = page == OptionsPage::RuntimePackages ? Packages : Events;
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_OPTIONS), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return ProjectOptions{std::move(dialog.editor), std::move(dialog.start)};
}
