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
// caller chooses the order. The last root is the base installation, the only one searched for
// "base:" names.
using Roots = std::span<const std::filesystem::path>;

// Maps "mod:Dir/file.ext" or "base:Dir/file.ext" onto one root. Throws Error for other prefixes
// and for paths that would leave the root. Does not check that the file exists.
std::filesystem::path resolve_logical(const std::filesystem::path& root, std::string_view logical);

// Whether file, looked for under root, is a regular file. Throws Error naming the logical file if
// symbolic links or junctions take it outside the root.
bool is_file_in_root(const std::filesystem::path& root, const std::filesystem::path& file, std::string_view logical);

struct Candidate {
    std::filesystem::path root;
    std::filesystem::path file;
    bool exists;
};

// Where a logical name was looked for: one candidate per root in search order, each checked,
// and the first that exists. Throws Error for names resolve_logical rejects and for a candidate
// that links outside its root.
struct Lookup {
    std::vector<Candidate> candidates;
    std::filesystem::path selected;  // Empty if no candidate exists.
};
Lookup trace_logical(Roots roots, std::string_view logical);

// The file trace_logical selects. Throws Error naming the logical path and every candidate if
// none exists.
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
