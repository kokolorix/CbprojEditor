#include "VclStyles.h"

#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <fstream>

#include "BdsLib.h"
#include "ZipArchive.h"

namespace fs = std::filesystem;

std::wstring StyleName(std::string_view bytes)
{
    // Behind the signature there is a stream of zlib. It has the length of the name, the name, and more.
    constexpr std::string_view signature = "VCL_STYLE 2.0";
    constexpr size_t zlibHeader = 2;
    constexpr size_t longest = 200;
    if (!bytes.starts_with(signature) || bytes.size() < signature.size() + zlibHeader) {
        return {};
    }
    std::vector<uint8_t> data;
    Zip::Inflate(bytes.substr(signature.size() + zlibHeader), 4 + 2 * longest, data); // false, as there is more
    if (data.size() < 4) {
        return {};
    }
    const size_t length = data[0] + 256U * data[1];
    if (data[2] != 0 || data[3] != 0 || length > longest || data.size() < 4 + 2 * length) {
        return {};
    }
    std::wstring name;
    for (size_t i = 0; i < length; ++i) {
        name += static_cast<wchar_t>(data[4 + 2 * i] + 256U * data[5 + 2 * i]);
    }
    return name;
}

const std::vector<VclStyle>& InstalledStyles()
{
    static const std::vector<VclStyle> styles = [] {
        std::vector<VclStyle> result;
        std::error_code error;
        const fs::path common = BdsCommonFolder();
        if (common.empty()) {
            return result;
        }
        for (fs::directory_iterator it(common / L"Styles", error), end; !error && it != end; it.increment(error)) {
            if (_wcsicmp(it->path().extension().c_str(), L".vsf") != 0) {
                continue;
            }
            std::string bytes(0x10000, '\0'); // enough for the tables of the compression
            std::ifstream file(it->path(), std::ios::binary);
            file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            bytes.resize(static_cast<size_t>(file.gcount()));
            if (std::wstring name = StyleName(bytes); !name.empty()) {
                result.push_back({std::move(name), it->path()});
            }
        }
        std::ranges::sort(result, [](const VclStyle& a, const VclStyle& b) {
            return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
        });
        return result;
    }();
    return styles;
}
