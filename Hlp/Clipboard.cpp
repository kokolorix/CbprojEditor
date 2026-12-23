#include "Clipboard.h"

#include <cstring>

bool CopyToClipboard(HWND owner, const std::wstring& text)
{
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) {
        return false;
    }
    if (void* target = GlobalLock(memory)) {
        std::memcpy(target, text.c_str(), bytes);
        GlobalUnlock(memory);
        // Clipboard managers open it for a moment after each change.
        for (int attempt = 0; attempt < 10; ++attempt) {
            if (OpenClipboard(owner)) {
                EmptyClipboard();
                const bool copied = SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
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
