#include "content/files.hpp"
#include <algorithm>
#include <fstream>

namespace content {
std::filesystem::path resolve_logical(const std::filesystem::path& root, std::string_view logical) {
    constexpr std::string_view prefix = "mod:";
    if (!logical.starts_with(prefix)) throw Error("'" + std::string(logical) + "' has no supported prefix");

    std::filesystem::path file = root;
    std::string_view rest = logical.substr(prefix.size());
    while (!rest.empty()) {
        const std::size_t slash = std::min(rest.find_first_of("/\\"), rest.size());
        const std::string_view part = rest.substr(0, slash);
        rest.remove_prefix(std::min(slash + 1, rest.size()));
        if (part.empty()) continue;  // The base game writes "mod:/Emitter/..." in places.
        if (part == "." || part == ".." || part.find_first_of(std::string_view(":\0", 2)) != std::string_view::npos) {
            throw Error("'" + std::string(logical) + "' leaves the content root");
        }
        file /= std::filesystem::path(std::u8string(part.begin(), part.end()));
    }
    return file;
}

std::filesystem::path find_logical(Roots roots, std::string_view logical) {
    for (const std::filesystem::path& root : roots) {
        std::filesystem::path file = resolve_logical(root, logical);
        if (std::filesystem::is_regular_file(file)) return file;
    }
    throw Error("'" + std::string(logical) + "' is in none of the " + std::to_string(roots.size()) + " content roots");
}

std::vector<std::byte> read_file(const std::filesystem::path& file) {
    constexpr std::uintmax_t max_file_size = 256 * 1024 * 1024;
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (!error && size > max_file_size) throw Error("file is larger than " + std::to_string(max_file_size) + " bytes");
    return read_file_start(file, max_file_size);
}

std::vector<std::byte> read_file_start(const std::filesystem::path& file, std::size_t bytes) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) throw Error("cannot open " + file.generic_string());
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error) throw Error("cannot size " + file.generic_string());

    std::vector<std::byte> data(static_cast<std::size_t>(std::min<std::uintmax_t>(size, bytes)));
    stream.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (static_cast<std::size_t>(stream.gcount()) != data.size()) throw Error("short read from " + file.generic_string());
    return data;
}
}
