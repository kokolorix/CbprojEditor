#pragma once

#include <string_view>

namespace symbols {

/// The header of the standard library for a name, such as "memory" for "unique_ptr"; empty if it is unknown. The libraries
/// declare most names in headers of their own that nobody should include, so this cannot be read from their files.
///
/// @param qualifier  What is before the name, such as "std" or "std::chrono". Without it only the functions of C count.
/// @param open       The file has "using namespace std", so that the name needs no qualifier.
std::string_view StandardHeader(std::string_view name, std::string_view qualifier, bool open);

} // namespace symbols
