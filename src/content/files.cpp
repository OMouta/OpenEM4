#include "content/files.hpp"
#include <algorithm>
#include <fstream>

namespace content {
namespace {
// Whether text is UTF-8 without overlong forms, surrogates or values above U+10FFFF.
bool valid_utf8(std::string_view text) {
    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i]);
        const std::size_t length = lead < 0x80 ? 1 : (lead >> 5) == 0x6 ? 2 : (lead >> 4) == 0xE ? 3 : (lead >> 3) == 0x1E ? 4 : 0;
        if (length == 0 || length > text.size() - i) return false;
        char32_t code = length == 1 ? lead : lead & (0x7Fu >> length);
        for (std::size_t k = 1; k < length; ++k) {
            const auto next = static_cast<unsigned char>(text[i + k]);
            if ((next & 0xC0) != 0x80) return false;
            code = (code << 6) | (next & 0x3Fu);
        }
        constexpr char32_t smallest[]{0, 0, 0x80, 0x800, 0x10000};
        if (code < smallest[length] || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) return false;
        i += length;
    }
    return true;
}
}

std::filesystem::path resolve_logical(const std::filesystem::path& root, std::string_view logical) {
    std::string_view rest;
    if (logical.starts_with("mod:")) rest = logical.substr(4);
    else if (logical.starts_with("base:")) rest = logical.substr(5);
    else throw Error("'" + std::string(logical) + "' has no supported prefix");

    std::filesystem::path file = root;
    while (!rest.empty()) {
        const std::size_t slash = std::min(rest.find_first_of("/\\"), rest.size());
        const std::string_view part = rest.substr(0, slash);
        rest.remove_prefix(std::min(slash + 1, rest.size()));
        if (part.empty()) continue;  // The base game writes "mod:/Emitter/..." in places.
        if (part == "." || part == ".." || part.find_first_of(std::string_view(":\0", 2)) != std::string_view::npos) {
            throw Error("'" + std::string(logical) + "' leaves the content root");
        }
        // Windows turns a name into UTF-16 and rejects one that is not UTF-8 with an exception of
        // its own; macOS passes the bytes on. Both reject it here alike.
        if (!valid_utf8(part)) throw Error("'" + std::string(logical) + "' is not UTF-8");
        file /= std::filesystem::path(std::u8string(part.begin(), part.end()));
    }
    return file;
}

bool is_file_in_root(const std::filesystem::path& root, const std::filesystem::path& file, std::string_view logical) {
    // Only a missing file means there is none. A name too long for the system or links that loop
    // are errors of their own, which std::filesystem would throw as its own exception.
    std::error_code looked_up;
    const std::filesystem::file_status status = std::filesystem::status(file, looked_up);
    if (status.type() == std::filesystem::file_type::not_found) return false;
    if (looked_up) throw Error("'" + std::string(logical) + "' cannot be looked up");
    if (!std::filesystem::is_regular_file(status)) return false;
    // Both sides are compared with every link followed, so a root reached through a link still
    // holds its own files.
    std::error_code error;
    const std::filesystem::path real_root = std::filesystem::canonical(root, error);
    const std::filesystem::path real_file = error ? std::filesystem::path() : std::filesystem::canonical(file, error);
    if (error) throw Error("'" + std::string(logical) + "': cannot follow the links to " + file.generic_string());
    if (std::mismatch(real_root.begin(), real_root.end(), real_file.begin(), real_file.end()).first != real_root.end()) {
        throw Error("'" + std::string(logical) + "' links to " + real_file.generic_string() + ", outside the content root " +
                    real_root.generic_string());
    }
    return true;
}

Lookup trace_logical(Roots roots, std::string_view logical) {
    Lookup lookup;
    // The original game opened Data's copy of a "base:" name even where the mod held one.
    const Roots searched = logical.starts_with("base:") && !roots.empty() ? roots.last(1) : roots;
    for (const std::filesystem::path& root : searched) {
        std::filesystem::path file = resolve_logical(root, logical);
        const bool exists = is_file_in_root(root, file, logical);
        if (exists && lookup.selected.empty()) lookup.selected = file;
        lookup.candidates.push_back({root, std::move(file), exists});
    }
    return lookup;
}

std::filesystem::path find_logical(Roots roots, std::string_view logical) {
    Lookup lookup = trace_logical(roots, logical);
    if (!lookup.selected.empty()) return std::move(lookup.selected);
    std::string tried;
    for (const Candidate& candidate : lookup.candidates) tried += (tried.empty() ? "" : ", ") + candidate.file.generic_string();
    throw Error("'" + std::string(logical) + "' not found (tried " + tried + ")");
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
