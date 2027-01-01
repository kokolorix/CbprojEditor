#pragma once

#include <windows.h>

#include <filesystem>
#include <optional>
#include <string>

/// How a configuration gets the values of an option set.
enum class OptionSetMode {
    Reference, ///< It imports the file.
    Replace,   ///< They are copied, also over those that it sets itself.
    Keep       ///< They are copied, except those that it sets itself.
};

struct OptionSetChoice {
    std::filesystem::path file; ///< Full path.
    OptionSetMode mode = OptionSetMode::Reference;
};

/// Asks for an .optset file and for how it is applied.
///
/// @param where   What gets the values, such as "Release", for the title.
/// @param folder  That of the project. The dialog starts there, and a relative path refers to it.
/// @return Nothing if the dialog was canceled.
std::optional<OptionSetChoice> AskForOptionSet(HWND owner, const std::wstring& where, const std::filesystem::path& folder);

/// Asks for the path of a new .optset file, which can be there already.
///
/// @param name  The suggested file name.
/// @return Nothing if the dialog was canceled.
std::optional<std::filesystem::path> AskForNewOptionSet(HWND owner, const std::wstring& where, const std::filesystem::path& folder,
                                                        const std::wstring& name);
