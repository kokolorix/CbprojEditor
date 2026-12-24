#include "GitHubRelease.h"

#include <algorithm>

#include "Json.h"
#include "Project.h"
#include "TextFile.h"

namespace {

bool IsDigit(wchar_t c)
{
    return c >= L'0' && c <= L'9';
}

/// Takes the next number off the front, with the dot behind it.
uint64_t NextNumber(std::wstring_view& version)
{
    uint64_t value = 0;
    size_t i = 0;
    for (; i < version.size() && IsDigit(version[i]); ++i) {
        value = value * 10 + static_cast<uint64_t>(version[i] - L'0');
    }
    version.remove_prefix(i > 0 && i < version.size() && version[i] == L'.' ? i + 1 : version.size());
    return value;
}

/// "1.0.0.45" for "Version1.0.0.45" or "v1.0.0.45"; empty if there is no digit.
std::wstring VersionFromTag(const std::wstring& tag)
{
    const auto first = std::ranges::find_if(tag, IsDigit);
    const auto last  = std::find_if(first, tag.end(), [](wchar_t c) { return !IsDigit(c) && c != L'.'; });
    std::wstring version(first, last);
    version.resize(version.find_last_not_of(L'.') + 1);
    return version;
}

bool EndsWithNoCase(std::wstring_view text, std::wstring_view end)
{
    return text.size() >= end.size() && EqualNoCase(text.substr(text.size() - end.size()), end);
}

std::wstring Lower(std::wstring text)
{
    std::ranges::transform(text, text.begin(),
                           [](wchar_t c) { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + 32) : c; });
    return text;
}

} // namespace

std::optional<GitHubRelease> ParseGitHubRelease(std::string_view answer, std::wstring_view platform,
                                                std::wstring& error)
{
    const std::optional<json::Value> root = json::Parse(FromUtf8(answer));
    if (!root) {
        error = L"The answer of GitHub is no valid JSON.";
        return std::nullopt;
    }
    GitHubRelease release;
    const std::wstring tag = root->Text(L"tag_name");
    release.version   = VersionFromTag(tag);
    release.page      = root->Text(L"html_url");
    release.published = root->Text(L"published_at").substr(0, 10);
    if (release.version.empty()) {
        error = L"The latest release has no version in its tag \"" + tag + L"\".";
        return std::nullopt;
    }

    const json::Value* assets = root->Find(L"assets");
    if (!assets) {
        return release;
    }
    const std::wstring end = L"." + std::wstring(platform) + L".zip";
    for (const auto& [key, asset] : assets->members) {
        const std::wstring name = asset.Text(L"name");
        if (!EndsWithNoCase(name, end)) {
            continue;
        }
        release.assetName = name;
        release.assetUrl  = asset.Text(L"browser_download_url");
        release.assetSize = static_cast<uint64_t>(std::max(0.0, asset.Number(L"size")));
        constexpr std::wstring_view kSha256 = L"sha256:";
        if (const std::wstring digest = Lower(asset.Text(L"digest")); digest.starts_with(kSha256)) {
            release.assetSha256 = digest.substr(kSha256.size());
        }
        break;
    }
    return release;
}

int CompareVersions(std::wstring_view a, std::wstring_view b)
{
    while (!a.empty() || !b.empty()) {
        const uint64_t left  = NextNumber(a);
        const uint64_t right = NextNumber(b);
        if (left != right) {
            return left < right ? -1 : 1;
        }
    }
    return 0;
}
