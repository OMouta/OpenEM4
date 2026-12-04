#pragma once
#include <cstddef>
#include <span>
#include <string>

namespace install {
// SHA-256 of data as 64 lower-case hexadecimal digits, the form the installation study records
// executables in.
std::string sha256(std::span<const std::byte> data);
}
