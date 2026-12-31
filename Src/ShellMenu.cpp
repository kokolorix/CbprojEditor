#include "ShellMenu.h"

#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <array>
#include <string>
#include <utility>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

namespace {

/// For items of different folders, such as those of a search, which Windows has no menu for: seen from
/// the desktop, with the extensions for all files or for all folders. Open, Edit and Print are not in it.
ComPtr<IContextMenu> CommandsFromDesktop(const std::vector<fs::path>& files, const std::vector<PIDLIST_ABSOLUTE>& items)
{
    const auto folders = std::ranges::count_if(files, [](const fs::path& file) {
        const DWORD attributes = GetFileAttributesW(file.c_str());
        return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
    });
    std::vector<const wchar_t*> classes{L"AllFilesystemObjects"};
    if (folders == 0) {
        classes.push_back(L"*");
    } else if (static_cast<size_t>(folders) == files.size()) {
        classes.push_back(L"Directory");
        classes.push_back(L"Folder");
    }
    std::array<HKEY, 3> keys{};
    UINT count = 0;
    for (const wchar_t* name : classes) {
        if (RegOpenKeyExW(HKEY_CLASSES_ROOT, name, 0, KEY_READ, &keys[count]) == ERROR_SUCCESS) {
            ++count;
        }
    }
    std::vector<PCUITEMID_CHILD> children; // of the desktop, with their whole paths
    for (const PIDLIST_ABSOLUTE item : items) {
        children.push_back(reinterpret_cast<PCUITEMID_CHILD>(item));
    }
    ComPtr<IContextMenu> commands;
    ComPtr<IShellFolder> desktop;
    if (SUCCEEDED(SHGetDesktopFolder(&desktop))) {
        DEFCONTEXTMENU definition{};
        definition.psf   = desktop.Get();
        definition.cidl  = static_cast<UINT>(children.size());
        definition.apidl = children.data();
        definition.cKeys = count;
        definition.aKeys = keys.data();
        SHCreateDefaultContextMenu(&definition, IID_PPV_ARGS(&commands));
    }
    for (UINT i = 0; i < count; ++i) {
        RegCloseKey(keys[i]);
    }
    return commands;
}

ComPtr<IContextMenu> CommandsOf(const std::vector<fs::path>& files)
{
    std::vector<PIDLIST_ABSOLUTE> items;
    for (const fs::path& file : files) {
        PIDLIST_ABSOLUTE item = nullptr;
        if (SUCCEEDED(SHParseDisplayName(file.lexically_normal().c_str(), nullptr, &item, 0, nullptr))) {
            items.push_back(item);
        }
    }
    ComPtr<IContextMenu> commands;
    // Not for a part of them: the user would not notice that the others are left out.
    if (!items.empty() && items.size() == files.size()) {
        ComPtr<IShellItemArray> array;
        if (SUCCEEDED(SHCreateShellItemArrayFromIDLists(
                static_cast<UINT>(items.size()), const_cast<PCIDLIST_ABSOLUTE_ARRAY>(items.data()), &array))) {
            array->BindToHandler(nullptr, BHID_SFUIObject, IID_PPV_ARGS(&commands));
        }
        if (!commands) {
            commands = CommandsFromDesktop(files, items);
        }
    }
    for (const PIDLIST_ABSOLUTE item : items) {
        ILFree(item);
    }
    return commands;
}

bool Contains(HMENU menu, HMENU wanted)
{
    if (menu == wanted) {
        return true;
    }
    for (int i = 0; i < GetMenuItemCount(menu); ++i) {
        if (const HMENU below = GetSubMenu(menu, i); below && Contains(below, wanted)) {
            return true;
        }
    }
    return false;
}

} // namespace

ShellMenu::ShellMenu(HWND owner, std::vector<fs::path> files, UINT firstId)
    : owner_(owner), menu_(CreatePopupMenu()), files_(std::move(files)), firstId_(firstId)
{
    AppendMenuW(menu_, MF_STRING | MF_GRAYED, 0, L"No commands"); // an empty menu would not open
    SetWindowSubclass(owner_, OwnerProc, reinterpret_cast<UINT_PTR>(this), reinterpret_cast<DWORD_PTR>(this));
}

ShellMenu::~ShellMenu()
{
    RemoveWindowSubclass(owner_, OwnerProc, reinterpret_cast<UINT_PTR>(this));
}

void ShellMenu::Fill()
{
    filled_ = true;
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    commands_ = CommandsOf(files_);
    if (commands_) {
        // Without a default command, which a double click on the item of the submenu would run.
        const UINT flags = CMF_NORMAL | CMF_NODEFAULT | (GetKeyState(VK_SHIFT) < 0 ? CMF_EXTENDEDVERBS : 0u);
        const HRESULT added = commands_->QueryContextMenu(menu_, 1, firstId_, kLastId, flags);
        if (SUCCEEDED(added) && GetMenuItemCount(menu_) > 1) {
            DeleteMenu(menu_, 0, MF_BYPOSITION);
        }
    }
    SetCursor(previous);
}

/// Extensions fill their submenus and draw their items themselves.
bool ShellMenu::Forward(UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& result) const
{
    ComPtr<IContextMenu3> drawing3;
    ComPtr<IContextMenu2> drawing2;
    result = 0;
    if (commands_ && SUCCEEDED(commands_.As(&drawing3))) {
        return SUCCEEDED(drawing3->HandleMenuMsg2(msg, wParam, lParam, &result));
    }
    return commands_ && msg != WM_MENUCHAR && SUCCEEDED(commands_.As(&drawing2)) &&
           SUCCEEDED(drawing2->HandleMenuMsg(msg, wParam, lParam));
}

LRESULT CALLBACK ShellMenu::OwnerProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR self)
{
    auto& menu = *reinterpret_cast<ShellMenu*>(self);
    LRESULT result = 0;
    switch (msg) {
    case WM_INITMENUPOPUP: {
        const auto opened = reinterpret_cast<HMENU>(wParam);
        if (opened == menu.menu_ && !menu.filled_) {
            menu.Fill();
        }
        if (Contains(menu.menu_, opened) && menu.Forward(msg, wParam, lParam, result)) {
            return 0;
        }
        break;
    }
    case WM_MEASUREITEM:
    case WM_DRAWITEM:
        if (wParam == 0 && menu.Forward(msg, wParam, lParam, result)) { // 0 stands for a menu
            return TRUE;
        }
        break;
    case WM_MENUCHAR:
        if (Contains(menu.menu_, reinterpret_cast<HMENU>(lParam)) && menu.Forward(msg, wParam, lParam, result) &&
            result != 0) {
            return result;
        }
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

bool ShellMenu::Invoke(UINT command, POINT point)
{
    if (!commands_ || command < firstId_ || command > kLastId) {
        return false;
    }
    const std::wstring folder = files_.front().parent_path().wstring();
    CMINVOKECOMMANDINFOEX info{};
    info.cbSize = sizeof(info);
    info.fMask  = CMIC_MASK_UNICODE | CMIC_MASK_PTINVOKE | (GetKeyState(VK_SHIFT) < 0 ? CMIC_MASK_SHIFT_DOWN : 0u) |
                 (GetKeyState(VK_CONTROL) < 0 ? CMIC_MASK_CONTROL_DOWN : 0u);
    info.hwnd         = GetAncestor(owner_, GA_ROOT);
    info.lpVerb       = MAKEINTRESOURCEA(command - firstId_);
    info.lpVerbW      = MAKEINTRESOURCEW(command - firstId_);
    info.lpDirectoryW = folder.empty() ? nullptr : folder.c_str();
    info.nShow        = SW_SHOWNORMAL;
    info.ptInvoke     = point;
    commands_->InvokeCommand(reinterpret_cast<CMINVOKECOMMANDINFO*>(&info)); // tells the user about errors itself
    return true;
}
