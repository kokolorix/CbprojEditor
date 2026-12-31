#pragma once

#include <string>

/// The API key for Claude. It is in the Credential Manager of Windows, encrypted for the user, and in no file of
/// CbprojEditor.
namespace claude {

/// Cheap enough for each update of a menu.
bool HasKey();
/// Empty if there is none.
std::wstring LoadKey();
/// An empty key removes the present one. Returns the reason if that fails, otherwise an empty string.
std::wstring SaveKey(const std::wstring& key);

} // namespace claude
