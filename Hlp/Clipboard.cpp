#include "Clipboard.h"

#include <shlobj.h>

#include <cstring>

namespace {

bool SetClipboard(HWND owner, UINT format, const void* data, size_t bytes)
{
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) {
        return false;
    }
    if (void* target = GlobalLock(memory)) {
        std::memcpy(target, data, bytes);
        GlobalUnlock(memory);
        // Clipboard managers open it for a moment after each change.
        for (int attempt = 0; attempt < 10; ++attempt) {
            if (OpenClipboard(owner)) {
                EmptyClipboard();
                const bool copied = SetClipboardData(format, memory) != nullptr;
                CloseClipboard();
                if (copied) {
                    return true; // the clipboard owns the memory now
                }
                break;
            }
            Sleep(20);
        }
    }
    GlobalFree(memory);
    return false;
}

} // namespace

bool CopyToClipboard(HWND owner, const std::wstring& text)
{
    return SetClipboard(owner, CF_UNICODETEXT, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
}

bool CopyFilesToClipboard(HWND owner, const std::vector<std::filesystem::path>& files)
{
    std::wstring names; // each one ends with a null character, and so does the list
    for (const std::filesystem::path& file : files) {
        names += file.native();
        names += L'\0';
    }
    if (names.empty()) {
        return false;
    }
    names += L'\0';
    DROPFILES header{};
    header.pFiles = sizeof(header);
    header.fWide  = TRUE;
    std::string data(reinterpret_cast<const char*>(&header), sizeof(header));
    data.append(reinterpret_cast<const char*>(names.data()), names.size() * sizeof(wchar_t));
    return SetClipboard(owner, CF_HDROP, data.data(), data.size());
}
