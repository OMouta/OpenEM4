#pragma once
#include "content/error.hpp"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace content {
// Content roots in the order they are searched, for example a mod directory then the base Data
// directory. Which one the original picks when both hold a file is not confirmed, so the
// caller chooses the order.
using Roots = std::span<const std::filesystem::path>;

// Maps "mod:Dir/file.ext" onto one root. Throws Error for other prefixes and for paths that
// would leave the root. Does not check that the file exists.
std::filesystem::path resolve_logical(const std::filesystem::path& root, std::string_view logical);

// The file in the first root that holds it. Throws Error naming the logical path if none does.
std::filesystem::path find_logical(Roots roots, std::string_view logical);

// Reads a whole file. Throws Error if it is larger than 256 MiB.
std::vector<std::byte> read_file(const std::filesystem::path& file);
// Reads the first bytes of a file, or all of it if it is shorter.
std::vector<std::byte> read_file_start(const std::filesystem::path& file, std::size_t bytes);

// Runs a reader and prefixes any Error with the logical file it was reading.
template <typename Read>
auto reading(std::string_view logical, Read&& read) {
    try {
        return read();
    } catch (const Error& error) {
        throw Error(std::string(logical) + ": " + error.what());
    }
}
}
