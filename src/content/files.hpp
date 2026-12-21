#pragma once
#include "content/error.hpp"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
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

// How messages name a root: by its place in the search order, from 0, as "root 1", never by its
// path on this machine, which would make every trace that holds a message differ between machines.
std::string root_name(std::size_t index);

// Whether text is UTF-8 without overlong forms, surrogates or values above U+10FFFF.
bool valid_utf8(std::string_view text);

// Maps "mod:Dir/file.ext" or "base:Dir/file.ext" onto one root. Throws Error for other prefixes,
// for paths that would leave the root and for names that are not UTF-8. Does not check that the
// file exists.
std::filesystem::path resolve_logical(const std::filesystem::path& root, std::string_view logical);

// Whether file, looked for under root, the root at index in the search order, is a regular file.
// Throws Error naming the logical file and the root if symbolic links or junctions take it outside
// the root, or if the file system cannot look it up.
bool is_file_in_root(const std::filesystem::path& root, std::size_t index, const std::filesystem::path& file, std::string_view logical);

struct Candidate {
    std::filesystem::path root;
    std::filesystem::path file;
    bool exists;
    std::size_t index;  // The root's place in the search order, which root_name names.
};

// Where a logical name was looked for: one candidate per root in search order, each checked,
// and the first that exists. Throws Error for names resolve_logical rejects and for a candidate
// that links outside its root.
struct Lookup {
    std::vector<Candidate> candidates;
    std::filesystem::path selected;  // Empty if no candidate exists.
};
Lookup trace_logical(Roots roots, std::string_view logical);

// The file trace_logical selects, and through root the index of its root. Throws Error naming the
// logical path and every root it was looked for in if none holds it.
std::filesystem::path find_logical(Roots roots, std::string_view logical, std::size_t* root = nullptr);

// A logical name spelled as the file it finds is, where its parts may differ from the files' in
// ASCII case: in each root in search order, each part is the directory entry of that name, else
// the one whose name differs from it only in case, the first in byte order if several do. None if
// no root holds such a file. The original ran on Windows, which ignores case, and Data's lists
// name files in other case than they have: Specs/audiocommands.xml's COMMAND_05.wav is
// Lang/en/Audio/FX/voices/man/0/command_05.wav. Throws Error as trace_logical does.
std::optional<std::string> find_any_case(Roots roots, std::string_view logical);

// Reads a whole file. Throws Error if it is larger than 256 MiB. Errors name the file without its
// directory.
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

// Finds a logical file and passes its bytes to read. An Error from reading or from read is
// prefixed with the logical name and the root, as "mod:Maps/m01.e4m in root 1: ...".
template <typename Read>
auto read_logical(Roots roots, std::string_view logical, Read&& read) {
    std::size_t root = 0;
    const std::filesystem::path file = find_logical(roots, logical, &root);
    return reading(std::string(logical) + " in " + root_name(root), [&] { return read(read_file(file)); });
}
}
