// The commands for the backup of the settings.

#include "MainWindow.h"

#include <shobjidl.h>
#include <wrl/client.h>

#include <format>

#include "Settings.h"
#include "SettingsBackup.h"
#include "resource.h"

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kTitle[] = L"CbprojEditor";

} // namespace

/// For the settings page: what its text for a command says at the moment, or an empty string if it is always the same.
std::wstring MainWindow::DescribeSetting(UINT command) const
{
    switch (command) {
    case IDM_SETTINGS_BACKUP:
        return backupNote_.empty() ? L"To " + SettingsBackup::Folder().native() : backupNote_;
    case IDM_SETTINGS_COMPARE:
        return L"Opens " + SettingsBackup::Folder().native() + L" against this computer in Beyond Compare";
    case IDM_SETTINGS_BACKUP_FOLDER:
        return Settings::LoadBackupFolder().native() + L", with a folder for each computer";
    default:
        return {};
    }
}

void MainWindow::BackUpSettings()
{
    const HWND owner = GetLastActivePopup(hwnd_); // the settings page, if the command comes from there
    SaveView();
    Settings::SaveWindow(hwnd_);
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT)); // the folder may be on a slow drive
    const std::wstring error = SettingsBackup::Save();
    SetCursor(previous);
    backupNote_.clear();
    if (error.empty()) {
        SYSTEMTIME now{};
        GetLocalTime(&now);
        // The page covers the status bar.
        backupNote_ = std::format(L"Backed up at {:02}:{:02} to {}", now.wHour, now.wMinute, SettingsBackup::Folder().native());
        SetStatus(backupNote_);
    } else {
        MessageBoxW(owner, (L"Cannot back up the settings\n\n" + error).c_str(), kTitle, MB_OK | MB_ICONERROR);
    }
    settingsPage_.Refresh();
}

void MainWindow::CompareSettings()
{
    const HWND owner = GetLastActivePopup(hwnd_);
    // Without saving the view first: the file would be newer than its backup, even if nothing was changed.
    const HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    const std::wstring error = SettingsBackup::Compare();
    SetCursor(previous);
    if (!error.empty()) {
        MessageBoxW(owner, (L"Cannot compare the settings\n\n" + error).c_str(), kTitle, MB_OK | MB_ICONERROR);
    }
}

void MainWindow::ChooseBackupFolder()
{
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        return;
    }
    FILEOPENDIALOGOPTIONS options{};
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dialog->SetTitle(L"Folder for the Backup of the Settings");
    ComPtr<IShellItem> item;
    if (SUCCEEDED(SHCreateItemFromParsingName(Settings::LoadBackupFolder().c_str(), nullptr, IID_PPV_ARGS(&item)))) {
        dialog->SetFolder(item.Get());
    }
    wchar_t* path = nullptr;
    if (dialog->Show(GetLastActivePopup(hwnd_)) == S_OK && SUCCEEDED(dialog->GetResult(item.ReleaseAndGetAddressOf())) &&
        SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        Settings::SaveBackupFolder(path);
        CoTaskMemFree(path);
        backupNote_.clear();
        settingsPage_.Refresh();
    }
}
