#include "SettingsBackup.h"

#include <windows.h>
#include <shellapi.h>

#include <format>
#include <system_error>

#include "Settings.h"

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")

namespace fs = std::filesystem;

namespace SettingsBackup {

namespace {

constexpr const wchar_t* kExtensions[]{L".ini", L".tools", L".colors", L".searches", L".starts"};
constexpr wchar_t kVisualizers[] = L"Visualizers";

std::wstring ComputerName()
{
    wchar_t name[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD length = ARRAYSIZE(name);
    return GetComputerNameW(name, &length) ? std::wstring(name, length) : std::wstring();
}

std::wstring Failure(const fs::path& path, const std::error_code& error)
{
    return std::format(L"{} cannot be written (error {}).", path.native(), error.value());
}

std::wstring RegistryText(HKEY root, const std::wstring& key, const wchar_t* value, DWORD view)
{
    wchar_t text[1024]{};
    DWORD size = sizeof(text);
    return RegGetValueW(root, key.c_str(), value, RRF_RT_REG_SZ | view, nullptr, text, &size) == ERROR_SUCCESS
               ? std::wstring(text)
               : std::wstring();
}

/// The newest version, or an empty path.
fs::path FindBeyondCompare()
{
    std::error_code error;
    for (const wchar_t* version : {L"5", L"4"}) {
        const std::wstring key = std::wstring(L"SOFTWARE\\Scooter Software\\Beyond Compare ") + version;
        for (HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
            for (const DWORD view : {RRF_SUBKEY_WOW6464KEY, RRF_SUBKEY_WOW6432KEY}) {
                if (fs::path file = RegistryText(root, key, L"ExePath", view); fs::is_regular_file(file, error)) {
                    return file;
                }
            }
        }
        for (const wchar_t* variable : {L"ProgramW6432", L"ProgramFiles", L"ProgramFiles(x86)"}) {
            wchar_t folder[MAX_PATH]{};
            const DWORD length = GetEnvironmentVariableW(variable, folder, ARRAYSIZE(folder));
            if (length == 0 || length >= ARRAYSIZE(folder)) {
                continue;
            }
            fs::path file = fs::path(folder) / (std::wstring(L"Beyond Compare ") + version) / L"BCompare.exe";
            if (fs::is_regular_file(file, error)) {
                return file;
            }
        }
    }
    return {};
}

} // namespace

fs::path Folder()
{
    return Settings::LoadBackupFolder() / ComputerName();
}

std::wstring Save()
{
    if (ComputerName().empty()) {
        return L"The name of this computer is not known.";
    }
    const fs::path source = Settings::File().parent_path();
    const fs::path shared = Settings::LoadBackupFolder();
    const fs::path target = Folder();
    std::error_code error;
    // Only the last folder is made, so that a wrong path or a missing drive is noticed.
    if (!fs::is_directory(shared, error) && !fs::is_directory(shared.parent_path(), error)) {
        return shared.parent_path().native() + L" is not reachable.";
    }
    fs::create_directories(target, error);
    if (error) {
        return Failure(target, error);
    }
    for (const wchar_t* extension : kExtensions) {
        const fs::path name = Settings::File().filename().replace_extension(extension);
        if (!fs::exists(source / name, error)) {
            continue;
        }
        if (!CopyFileW((source / name).c_str(), (target / name).c_str(), FALSE)) {
            return Failure(target / name, {static_cast<int>(GetLastError()), std::system_category()});
        }
    }
    if (fs::is_directory(source / kVisualizers, error)) {
        fs::copy(source / kVisualizers, target / kVisualizers,
                 fs::copy_options::recursive | fs::copy_options::overwrite_existing, error);
        if (error) {
            return Failure(target / kVisualizers, error);
        }
    }
    return {};
}

std::wstring Compare()
{
    const fs::path backup = Folder();
    std::error_code error;
    if (!fs::is_directory(backup, error)) {
        return L"There is no backup in " + backup.native() + L", or it is not reachable.";
    }
    const fs::path program = FindBeyondCompare();
    if (program.empty()) {
        return L"Beyond Compare 5 or 4 is not installed.";
    }
    // Without the files that are not in the backup, above all the many ones of the chat.
    std::wstring filters = L"-WebView2\\;*.natvis";
    for (const wchar_t* extension : kExtensions) {
        filters += L";" + Settings::File().filename().replace_extension(extension).native();
    }
    const std::wstring arguments =
        std::format(LR"(/filters="{}" "{}" "{}")", filters, backup.native(), Settings::File().parent_path().native());
    const auto result = reinterpret_cast<INT_PTR>(
        ShellExecuteW(nullptr, L"open", program.c_str(), arguments.c_str(), nullptr, SW_SHOWNORMAL));
    return result > 32 ? std::wstring() : std::format(L"{} cannot be started (error {}).", program.native(), result);
}

} // namespace SettingsBackup
