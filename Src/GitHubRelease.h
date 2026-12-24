#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

/// The latest release on GitHub, for the update check, taken over from ClipWatch.
///
/// The tag of a release (Version1.0.0.240) carries its version. A release has one ZIP for each
/// platform (CbprojEditor.Version.1.0.0.240.x64.zip), made by Tools/PublishRelease.ps1.
struct GitHubRelease {
    std::wstring version;   ///< From the tag, such as "1.0.0.240".
    std::wstring page;      ///< Its page on GitHub.
    std::wstring published; ///< The date, such as "2026-12-24".

    // The ZIP for the platform; empty if the release has none.
    std::wstring assetName;
    std::wstring assetUrl;
    uint64_t assetSize = 0;
    std::wstring assetSha256; ///< In lower case; empty if GitHub does not publish it.
};

/// Reads GitHub's answer about a release. Returns nothing, and the reason, if it cannot be used.
///
/// @param platform  "x64" or "ARM64".
std::optional<GitHubRelease> ParseGitHubRelease(std::string_view answer, std::wstring_view platform,
                                                std::wstring& error);

/// Compares two versions number by number, so 1.0.0.45 comes before 1.0.0.100. The result is
/// negative, 0 or positive; missing numbers count as 0.
int CompareVersions(std::wstring_view a, std::wstring_view b);
