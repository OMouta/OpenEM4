#include "content/prototype.hpp"
#include <algorithm>
#include <cctype>

namespace content {
namespace {
bool has_dds_extension(std::string_view name) {
    if (name.size() < 4) return false;
    std::string extension(name.substr(name.size() - 4));
    std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".dds";
}
}

PrototypeAssets load_prototype(Roots roots, std::string_view logical) {
    PrototypeAssets assets;
    assets.prototype = reading(logical, [&] { return read_e4p(read_file(find_logical(roots, logical))); });

    const E4pValue* model_name = assets.prototype.root.attribute("ModelName");
    const std::string* reference = model_name ? std::get_if<std::string>(model_name) : nullptr;
    if (!reference || reference->empty()) throw Error(std::string(logical) + ": prototype names no model");
    assets.model_reference = *reference;

    const std::filesystem::path model_file = reading(logical, [&] { return find_logical(roots, assets.model_reference); });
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
                texture.dds = read_dds_header(read_file_start(texture.file, 128));
            } else if (!std::filesystem::is_regular_file(texture.file)) {
                throw Error("cannot open " + texture.file.generic_string());
            }
            return texture;
        }));
    }
    return assets;
}
}
