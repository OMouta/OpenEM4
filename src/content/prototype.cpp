#include "content/prototype.hpp"
#include "content/error.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>

namespace content {
namespace {
constexpr std::uintmax_t max_file_size = 256 * 1024 * 1024;

std::vector<std::byte> read_file(const std::filesystem::path& file, std::uintmax_t limit = max_file_size) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) throw Error("cannot open " + file.generic_string());
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error) throw Error("cannot size " + file.generic_string());
    if (size > max_file_size) throw Error("file is larger than " + std::to_string(max_file_size) + " bytes");

    std::vector<std::byte> data(static_cast<std::size_t>(std::min(size, limit)));
    stream.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (static_cast<std::size_t>(stream.gcount()) != data.size()) throw Error("short read from " + file.generic_string());
    return data;
}

// Runs a reader and prefixes its error with the logical file it was reading.
template <typename Read>
auto reading(std::string_view logical, Read&& read) {
    try {
        return read();
    } catch (const Error& error) {
        throw Error(std::string(logical) + ": " + error.what());
    }
}

bool has_dds_extension(std::string_view name) {
    if (name.size() < 4) return false;
    std::string extension(name.substr(name.size() - 4));
    std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".dds";
}
}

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

PrototypeAssets load_prototype(const std::filesystem::path& root, std::string_view logical) {
    PrototypeAssets assets;
    assets.prototype = reading(logical, [&] { return read_e4p(read_file(resolve_logical(root, logical))); });

    const E4pValue* model_name = assets.prototype.root.attribute("ModelName");
    const std::string* reference = model_name ? std::get_if<std::string>(model_name) : nullptr;
    if (!reference || reference->empty()) throw Error(std::string(logical) + ": prototype names no model");
    assets.model_reference = *reference;

    const std::filesystem::path model_file = reading(logical, [&] { return resolve_logical(root, assets.model_reference); });
    assets.model = reading(assets.model_reference, [&] { return read_v3o(read_file(model_file)); });

    for (const V3oSurface& surface : assets.model.surfaces) {
        const std::string texture_logical = assets.model_reference + " surface '" + surface.name + "' texture '" + surface.texture + "'";
        assets.textures.push_back(reading(texture_logical, [&] {
            if (surface.texture.empty() || surface.texture.find_first_of(std::string_view("/\\:\0", 4)) != std::string::npos ||
                surface.texture == "." || surface.texture == "..") {
                throw Error("not a plain file name");
            }
            TextureFile texture{.file = model_file.parent_path() / std::filesystem::path(std::u8string(surface.texture.begin(), surface.texture.end())), .dds = {}};
            if (has_dds_extension(surface.texture)) {
                texture.dds = read_dds_header(read_file(texture.file, 128));
            } else if (!std::filesystem::is_regular_file(texture.file)) {
                throw Error("cannot open " + texture.file.generic_string());
            }
            return texture;
        }));
    }
    return assets;
}
}
