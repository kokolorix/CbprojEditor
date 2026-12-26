#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

/// The styles of the VCL that C++Builder has installed.

struct VclStyle {
    std::wstring name; ///< Such as "Iceberg Classico".
    std::filesystem::path file;
};

/// The name in the bytes of a .vsf, of which the start is enough; empty if it is none.
std::wstring StyleName(std::string_view bytes);

/// By name. They are looked up once.
const std::vector<VclStyle>& InstalledStyles();
