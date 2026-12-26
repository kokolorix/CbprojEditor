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
#include "ProjectEdit.h"
#include "ScriptDialog.h"
#include "TextFile.h"
#include "Theme.h"
#include "resource.h"

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")

using Microsoft::WRL::ComPtr;
using options::Editor;

namespace {

enum Page { Events, Icons, Version, Pages };

struct PageControls {
    const wchar_t* title;
    int first;
    int last;
};
constexpr PageControls kPages[]{{L"Build Events", IDC_OPTIONS_EVENT_LABEL, IDC_OPTIONS_SCRIPT + 2},
                                {L"Icons", IDC_OPTIONS_ICON_LABEL, IDC_OPTIONS_ICON_INFO + 2},
                                {L"Version Info", IDC_OPTIONS_INCLUDE, IDC_OPTIONS_KEY_DELETE}};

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
    Editor editor;
    Editor::Level level;
    const EventValues& values;
    std::vector<Field> fields = MakeFields();
    Page page     = Events;
    bool setting  = false; ///< The controls change without the user.
    HFONT normal  = nullptr;
    HFONT bold    = nullptr;
    Picture pictures[3];
    std::vector<options::VersionKey> keys;
    HWND cell       = nullptr; ///< Edits a key or its value, within the list.
    int cellRow     = -1;
    int cellColumn  = 0;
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
    const std::wstring path =
        dialog.editor.Expand(dialog.level, dialog.editor.Get(dialog.level, kPictures[index]));
    return path.empty() ? std::filesystem::path() : (dialog.project.parent_path() / path).lexically_normal();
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

void BrowsePicture(HWND hwnd, const Dialog& dialog, int index)
{
    ComPtr<IFileOpenDialog> open;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&open)))) {
        return;
    }
    const COMDLG_FILTERSPEC icon[]{{L"Icons (*.ico)", L"*.ico"}, {L"All files (*.*)", L"*.*"}};
    const COMDLG_FILTERSPEC logo[]{{L"Pictures (*.png)", L"*.png"}, {L"All files (*.*)", L"*.*"}};
    open->SetFileTypes(2, kPictureSizes[index] == 0 ? icon : logo);
    ComPtr<IShellItem> start;
    std::error_code error;
    std::filesystem::path folder = PicturePath(dialog, index).parent_path();
    if (folder.empty() || !std::filesystem::is_directory(folder, error)) {
        folder = dialog.project.parent_path();
    }
    if (SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&start)))) {
        open->SetFolder(start.Get());
    }
    ComPtr<IShellItem> item;
    wchar_t* path = nullptr;
    if (open->Show(hwnd) == S_OK && SUCCEEDED(open->GetResult(&item)) &&
        SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        SetDlgItemTextW(hwnd, IDC_OPTIONS_ICON_PATH + index, StoredPath(dialog, path).c_str()); // EN_CHANGE sets it
        CoTaskMemFree(path);
    }
}

// --- State ---

/// Where the program gets another version than the one of the numbers: that is the FileVersion of the keys, which can be
/// on another level.
std::wstring VersionNote(const Dialog& dialog)
{
    const Editor& editor = dialog.editor;
    const ProjectLevels& levels = editor.Levels();
    std::wstring places;
    std::wstring version;
    for (const ProjectLevels::Configuration& configuration : levels.configurations) {
        for (const ProjectLevels::Platform& platform : levels.platforms) {
            const Editor::Level built{configuration.key, platform.name};
            const std::vector<std::wstring> applied = options::LevelsOf(levels, built.configuration, built.platform);
            if (configuration.parent.empty() || !platform.enabled ||
                std::ranges::find(applied, dialog.level.Key()) == applied.end()) {
                continue;
            }
            options::Version numbers{};
            for (size_t i = 0; i < numbers.size(); ++i) {
                numbers[i] = _wtoi(editor.Get(built, options::kVersionNames[i]).c_str());
            }
            for (const options::VersionKey& key : options::SplitKeys(editor.Get(built, kKeys))) {
                if (EqualNoCase(key.name, L"FileVersion") && options::ParseVersion(key.value) != numbers) {
                    places += (places.empty() ? L"" : L" / ") + LevelText(dialog, built);
                    version = key.value;
                }
            }
        }
    }
    return places.empty() ? places
                          : L"\nThe program gets its version from FileVersion of the keys. That is not the one of the "
                            L"numbers, but " + version + L", for " + places + L'.';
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

void FillKeys(HWND hwnd, const Dialog& dialog)
{
    const HWND list = Item(hwnd, IDC_OPTIONS_KEYS);
    const int selected = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    SetWindowRedraw(list, FALSE);
    ListView_DeleteAllItems(list);
    for (size_t i = 0; i < dialog.keys.size(); ++i) {
        LVITEMW item{};
        item.mask    = LVIF_TEXT;
        item.iItem   = static_cast<int>(i);
        item.pszText = const_cast<wchar_t*>(dialog.keys[i].name.c_str());
        ListView_InsertItem(list, &item);
        ListView_SetItemText(list, item.iItem, 1, const_cast<wchar_t*>(dialog.keys[i].value.c_str()));
    }
    if (selected >= 0) {
        const int row = std::min(selected, static_cast<int>(dialog.keys.size()) - 1);
        ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, row, FALSE);
    }
    SetWindowRedraw(list, TRUE);
    InvalidateRect(list, nullptr, TRUE);
    EnableWindow(Item(hwnd, IDC_OPTIONS_KEY_DELETE), ListView_GetNextItem(list, -1, LVNI_SELECTED) >= 0);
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
    dialog.keys = options::SplitKeys(get(kKeys));
    FillKeys(hwnd, dialog);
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

// --- Keys ---

void SetKeys(HWND hwnd, Dialog& dialog)
{
    dialog.editor.SetKeys(dialog.level, dialog.keys);
    dialog.setting = true;
    for (int i = 0; i < 4; ++i) { // FileVersion may have changed them
        const std::wstring number = dialog.editor.Get(dialog.level, options::kVersionNames[static_cast<size_t>(i)]);
        SetDlgItemTextW(hwnd, IDC_OPTIONS_NUMBER + i, number.c_str());
    }
    FillKeys(hwnd, dialog);
    dialog.setting = false;
    ShowState(hwnd, dialog);
}

/// Applies what is typed into the list.
void CloseCell(HWND hwnd, Dialog& dialog, bool apply)
{
    if (dialog.cellRow < 0) {
        return;
    }
    const auto row = static_cast<size_t>(std::exchange(dialog.cellRow, -1)); // hiding it takes the focus away
    std::wstring text = TrimmedText(dialog.cell);
    if (GetFocus() == dialog.cell) {
        SetFocus(Item(hwnd, IDC_OPTIONS_KEYS));
    }
    ShowWindow(dialog.cell, SW_HIDE);
    if (row >= dialog.keys.size()) {
        return;
    }
    options::VersionKey& key = dialog.keys[row];
    // Nothing in the file could tell these characters from those between the keys.
    std::erase(text, L';');
    if (dialog.cellColumn == 0) {
        std::erase(text, L'=');
        if (key.name.empty() && (!apply || text.empty())) { // a new one that did not get a name
            dialog.keys.erase(dialog.keys.begin() + static_cast<std::ptrdiff_t>(row));
            SetKeys(hwnd, dialog);
            return;
        }
        if (!apply || text.empty() || text == key.name) {
            return;
        }
        key.name = std::move(text);
    } else {
        if (!apply || text == key.value) {
            return;
        }
        key.value = std::move(text);
        key.plain = false;
    }
    SetKeys(hwnd, dialog);
}

void OpenCell(HWND hwnd, Dialog& dialog, int row, int column)
{
    CloseCell(hwnd, dialog, true);
    if (row < 0 || static_cast<size_t>(row) >= dialog.keys.size()) {
        return;
    }
    const HWND list = Item(hwnd, IDC_OPTIONS_KEYS);
    ListView_EnsureVisible(list, row, FALSE);
    RECT cell{};
    ListView_GetSubItemRect(list, row, column, LVIR_LABEL, &cell);
    if (column == 0) {
        cell.right = cell.left + ListView_GetColumnWidth(list, 0);
    }
    const options::VersionKey& key = dialog.keys[static_cast<size_t>(row)];
    dialog.cellRow    = row;
    dialog.cellColumn = column;
    SetWindowFont(dialog.cell, dialog.normal, FALSE);
    SetWindowTextW(dialog.cell, (column == 0 ? key.name : key.value).c_str());
    SetWindowPos(dialog.cell, HWND_TOP, cell.left, cell.top, cell.right - cell.left, cell.bottom - cell.top, SWP_SHOWWINDOW);
    SetFocus(dialog.cell);
    Edit_SetSel(dialog.cell, 0, -1);
}

void AddKey(HWND hwnd, Dialog& dialog)
{
    CloseCell(hwnd, dialog, true);
    dialog.keys.push_back({});
    FillKeys(hwnd, dialog); // without setting it, as it has no name yet
    const int row = static_cast<int>(dialog.keys.size()) - 1;
    ListView_SetItemState(Item(hwnd, IDC_OPTIONS_KEYS), row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    OpenCell(hwnd, dialog, row, 0);
}

void DeleteKey(HWND hwnd, Dialog& dialog)
{
    CloseCell(hwnd, dialog, false);
    const int row = ListView_GetNextItem(Item(hwnd, IDC_OPTIONS_KEYS), -1, LVNI_SELECTED);
    if (row >= 0 && static_cast<size_t>(row) < dialog.keys.size()) {
        dialog.keys.erase(dialog.keys.begin() + row);
        SetKeys(hwnd, dialog);
        SetFocus(Item(hwnd, IDC_OPTIONS_KEYS));
    }
}

LRESULT CALLBACK CellProc(HWND cell, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto& dialog = *reinterpret_cast<Dialog*>(data);
    const HWND hwnd = GetParent(GetParent(cell));
    switch (msg) {
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS;
    case WM_KEYDOWN:
        if (wParam == VK_RETURN || wParam == VK_ESCAPE) {
            CloseCell(hwnd, dialog, wParam == VK_RETURN);
            return 0;
        }
        if (wParam == VK_TAB) { // from the name to the value, then to the next one
            const bool back = GetKeyState(VK_SHIFT) < 0;
            const int place = dialog.cellRow * 2 + dialog.cellColumn + (back ? -1 : 1);
            CloseCell(hwnd, dialog, true);
            OpenCell(hwnd, dialog, place < 0 ? -1 : place / 2, place & 1);
            return 0;
        }
        break;
    case WM_CHAR:
        if (wParam == VK_RETURN || wParam == VK_ESCAPE || wParam == VK_TAB) {
            return 0; // would only beep
        }
        if (wParam == L';' || (wParam == L'=' && dialog.cellColumn == 0)) {
            EDITBALLOONTIP tip{sizeof(tip), L"Not possible here", L"C++Builder separates the keys with it.", TTI_NONE};
            Edit_ShowBalloonTip(cell, &tip);
            MessageBeep(MB_OK);
            return 0;
        }
        break;
    case WM_KILLFOCUS:
        CloseCell(hwnd, dialog, true);
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(cell, CellProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(cell, msg, wParam, lParam);
}

LRESULT CALLBACK KeysProc(HWND list, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    switch (msg) {
    case WM_VSCROLL:
    case WM_HSCROLL:
    case WM_MOUSEWHEEL:
        CloseCell(GetParent(list), *reinterpret_cast<Dialog*>(data), true);
        break;
    case WM_CTLCOLOREDIT:
        return Theme::ColorText(wParam);
    case WM_NCDESTROY:
        RemoveWindowSubclass(list, KeysProc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(list, msg, wParam, lParam);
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

    const HWND list = Item(hwnd, IDC_OPTIONS_KEYS);
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    RECT client{};
    GetClientRect(list, &client);
    LVCOLUMNW column{};
    column.mask    = LVCF_TEXT | LVCF_WIDTH;
    column.pszText = const_cast<wchar_t*>(L"Key");
    column.cx      = scale(150);
    ListView_InsertColumn(list, 0, &column);
    column.pszText = const_cast<wchar_t*>(L"Value");
    column.cx      = client.right - column.cx - GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(hwnd));
    ListView_InsertColumn(list, 1, &column);
    dialog.cell = CreateWindowExW(0, WC_EDITW, nullptr, WS_CHILD | WS_BORDER | ES_AUTOHSCROLL, 0, 0, 0, 0, list, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    SetWindowSubclass(list, KeysProc, 0, reinterpret_cast<DWORD_PTR>(&dialog));
    SetWindowSubclass(dialog.cell, CellProc, 0, reinterpret_cast<DWORD_PTR>(&dialog));

    Theme::ApplyToDialog(hwnd);
    ShowLevel(hwnd, dialog);
    ShowPage(hwnd, dialog);
    SetFocus(pages);
}

void OnLevel(HWND hwnd, Dialog& dialog)
{
    CloseCell(hwnd, dialog, true); // for the level that was shown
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
    dialog.keys = options::SplitKeys(dialog.editor.Get(dialog.level, kKeys));
    FillKeys(hwnd, dialog);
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
    } else {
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
    }
    switch (id) {
    case IDC_OPTIONS_PAGES:
        if (code == LBN_SELCHANGE) {
            CloseCell(hwnd, dialog, true);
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
        AddKey(hwnd, dialog);
        break;
    case IDC_OPTIONS_KEY_DELETE:
        DeleteKey(hwnd, dialog);
        break;
    case IDC_OPTIONS_RESET:
        CloseCell(hwnd, dialog, false);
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
        CloseCell(hwnd, dialog, true);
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
    if (header.idFrom != IDC_OPTIONS_KEYS) {
        return false;
    }
    switch (header.code) {
    case NM_CUSTOMDRAW:
        return Theme::DrawListView(reinterpret_cast<LPARAM>(&header), result);
    case NM_CLICK:
        if (const auto& click = reinterpret_cast<const NMITEMACTIVATE&>(header); click.iSubItem == 1) {
            OpenCell(hwnd, dialog, click.iItem, 1);
        }
        return true;
    case NM_DBLCLK: {
        const auto& click = reinterpret_cast<const NMITEMACTIVATE&>(header);
        OpenCell(hwnd, dialog, click.iItem, click.iSubItem);
        return true;
    }
    case LVN_ITEMCHANGED:
        EnableWindow(Item(hwnd, IDC_OPTIONS_KEY_DELETE), ListView_GetNextItem(header.hwndFrom, -1, LVNI_SELECTED) >= 0);
        return true;
    case LVN_KEYDOWN: {
        const WORD key = reinterpret_cast<const NMLVKEYDOWN&>(header).wVKey;
        if (key == VK_F2) {
            OpenCell(hwnd, dialog, ListView_GetNextItem(header.hwndFrom, -1, LVNI_SELECTED), 1);
        } else if (key == VK_DELETE) {
            DeleteKey(hwnd, dialog);
        } else if (key == VK_INSERT) {
            AddKey(hwnd, dialog);
        }
        return true;
    }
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

std::optional<Editor> EditOptions(HWND owner, const std::filesystem::path& project, Editor editor,
                                  const Editor::Level& level, const EventValues& values)
{
    Dialog dialog{project, std::move(editor), level, values};
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_OPTIONS), owner, DialogProc,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
        return std::nullopt;
    }
    return std::move(dialog.editor);
}
