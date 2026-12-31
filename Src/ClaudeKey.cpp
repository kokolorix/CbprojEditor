#include "ClaudeKey.h"

#include <windows.h>
#include <wincred.h>

#include <atomic>
#include <format>
#include <optional>

#pragma comment(lib, "advapi32.lib")

namespace claude {

namespace {

constexpr wchar_t kTarget[] = L"CbprojEditor/Claude API key"; ///< As the Credential Manager lists it.

/// 1 with a key and 0 without one; before the first question, or after it was changed, -1.
std::atomic<int> known = -1;

} // namespace

bool HasKey()
{
    if (known < 0) {
        std::wstring key = LoadKey();
        known = key.empty() ? 0 : 1;
        SecureZeroMemory(key.data(), key.size() * sizeof(wchar_t));
    }
    return known > 0;
}

std::wstring LoadKey()
{
    CREDENTIALW* credential = nullptr;
    if (!CredReadW(kTarget, CRED_TYPE_GENERIC, 0, &credential)) {
        return {};
    }
    std::wstring key(reinterpret_cast<const wchar_t*>(credential->CredentialBlob),
                     credential->CredentialBlobSize / sizeof(wchar_t));
    SecureZeroMemory(credential->CredentialBlob, credential->CredentialBlobSize);
    CredFree(credential);
    return key;
}

std::wstring SaveKey(const std::wstring& key)
{
    known = -1;
    BOOL done = FALSE;
    if (key.empty()) {
        done = CredDeleteW(kTarget, CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND;
    } else {
        wchar_t target[ARRAYSIZE(kTarget)];
        wcscpy_s(target, kTarget);
        wchar_t user[] = L"API key";
        CREDENTIALW credential{};
        credential.Type               = CRED_TYPE_GENERIC;
        credential.TargetName         = target;
        credential.UserName           = user;
        credential.CredentialBlob     = reinterpret_cast<BYTE*>(const_cast<wchar_t*>(key.data()));
        credential.CredentialBlobSize = static_cast<DWORD>(key.size() * sizeof(wchar_t));
        credential.Persist            = CRED_PERSIST_LOCAL_MACHINE; // not on other computers of a domain
        done = CredWriteW(&credential, 0);
    }
    return done ? std::wstring() : std::format(L"Windows cannot store the key (error {}).", GetLastError());
}

} // namespace claude
