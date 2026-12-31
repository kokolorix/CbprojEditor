#pragma once

#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <filesystem>
#include <vector>

/// The context menu of the Windows Explorer for some files and folders, with the commands of all
/// programs that extend it, as a submenu of another menu.
///
/// It is filled when it is opened, as the extensions take their time. Until then nothing of them is
/// loaded. The menu above it must be shown with the owner window and without TPM_NONOTIFY.
class ShellMenu {
public:
    /// The commands get the ids from @p firstId to kLastId.
    ShellMenu(HWND owner, std::vector<std::filesystem::path> files, UINT firstId);
    ~ShellMenu();
    ShellMenu(const ShellMenu&) = delete;
    ShellMenu& operator=(const ShellMenu&) = delete;

    static constexpr UINT kLastId = 0x7FFF;

    /// Belongs to the menu that it is added to.
    HMENU Handle() const { return menu_; }

    /// Runs the command that was chosen at the point on the screen. Returns false if it is none of this menu.
    bool Invoke(UINT command, POINT point);

private:
    static LRESULT CALLBACK OwnerProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    void Fill();
    bool Forward(UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& result) const;

    HWND owner_;
    HMENU menu_;
    std::vector<std::filesystem::path> files_;
    UINT firstId_;
    bool filled_ = false;
    Microsoft::WRL::ComPtr<IContextMenu> commands_;
};
