#include "BdsLib.h"

#include <windows.h>

#include <shlobj.h>

#include <cwchar>
#include <string>
#include <system_error>

#include "Settings.h"

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")

namespace fs = std::filesystem;

std::wstring EnvironmentVariable(const wchar_t* name)
{
    std::wstring value(GetEnvironmentVariableW(name, nullptr, 0), L'\0');
    value.resize(value.empty() ? 0 : GetEnvironmentVariableW(name, value.data(), static_cast<DWORD>(value.size())));
    return value;
}

namespace {

/// The root folder of the newest installation that still exists; empty if there is none.
fs::path InstalledRoot()
{
    fs::path newest;
    double newestVersion = 0.0;
    for (const HKEY hive : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        HKEY key = nullptr;
        // The IDE is a 32-bit program, so the entries for all users are in that part.
        if (RegOpenKeyExW(hive, L"Software\\Embarcadero\\BDS", 0, KEY_READ | KEY_WOW64_32KEY, &key) != ERROR_SUCCESS) {
            continue;
        }
        wchar_t name[256]{}; // the longest name of a key
        for (DWORD i = 0;; ++i) {
            DWORD length = ARRAYSIZE(name);
            if (RegEnumKeyExW(key, i, name, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
                break;
            }
            const double version = std::wcstod(name, nullptr); // such as "37.0"
            wchar_t root[MAX_PATH]{};
            DWORD size = sizeof(root);
            std::error_code error;
            if (version > newestVersion &&
                RegGetValueW(key, name, L"RootDir", RRF_RT_REG_SZ, nullptr, root, &size) == ERROR_SUCCESS &&
                fs::is_directory(root, error)) {
                newest = root;
                newestVersion = version;
            }
        }
        RegCloseKey(key);
    }
    return newest;
}

fs::path FindFolder()
{
    if (fs::path folder = Settings::LoadBdsLib(); !folder.empty()) {
        return folder;
    }
    if (fs::path folder = EnvironmentVariable(L"BDSLIB"); !folder.empty()) {
        return folder;
    }
    fs::path root = EnvironmentVariable(L"BDS");
    if (root.empty()) {
        root = InstalledRoot();
    }
    return root.empty() ? root : root / L"lib";
}

} // namespace

const fs::path& BdsLibFolder()
{
    static const fs::path folder = FindFolder();
    return folder;
}

fs::path BdsCommonFolder()
{
    if (fs::path folder = EnvironmentVariable(L"BDSCOMMONDIR"); !folder.empty()) {
        return folder;
    }
    if (BdsLibFolder().empty()) {
        return {};
    }
    // "...\\Studio\\37.0\\lib" has its shared files in "Public Documents\\Embarcadero\\Studio\\37.0".
    fs::path folder;
    wchar_t* documents = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_PublicDocuments, KF_FLAG_DEFAULT, nullptr, &documents))) {
        folder = fs::path(documents) / L"Embarcadero" / L"Studio" / BdsLibFolder().parent_path().filename();
    }
    CoTaskMemFree(documents);
    return folder;
}
