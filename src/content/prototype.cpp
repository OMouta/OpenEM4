#include "content/prototype.hpp"
#include "content/packed.hpp"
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
    assets.model = reading(logical, [&] { return reading(assets.model_reference, [&] { return read_v3o(read_file(model_file)); }); });
    const std::vector<Candidate> model_candidates = trace_logical(roots, assets.model_reference).candidates;

    for (const V3oSurface& surface : assets.model.surfaces) {
        // The original looked beside the model in each root, then at the top of each root, then in
        // the base installation's basedata. It never opened a mod's basedata.
        const std::string texture_logical = assets.model_reference + " surface '" + surface.name + "' texture '" + surface.texture + "'";
        assets.textures.push_back(reading(texture_logical, [&] {
            TextureFile texture;
            // 13 mod models name a texture with bytes above 127, such as 0xE4 for an a-umlaut. Model
            // text has no established encoding, so such a name is not looked for.
            const bool plain_name = !surface.texture.empty() && surface.texture != "." && surface.texture != ".." &&
                                    surface.texture.find_first_of(std::string_view("/\\:\0", 4)) == std::string::npos &&
                                    std::ranges::all_of(surface.texture, [](unsigned char c) { return c < 0x80; });
            if (!plain_name) return texture;

            const std::filesystem::path name(std::u8string(surface.texture.begin(), surface.texture.end()));
            std::vector<std::pair<std::filesystem::path, std::filesystem::path>> candidates;  // Root and file.
            for (const Candidate& model : model_candidates) candidates.emplace_back(model.root, model.file.parent_path() / name);
            for (const std::filesystem::path& root : roots) candidates.emplace_back(root, root / name);
            candidates.emplace_back(roots.back(), roots.back() / "basedata" / name);
            for (const auto& [root, candidate] : candidates) {
                if (!is_file_in_root(root, candidate, surface.texture)) continue;
                texture.file = candidate;
                if (has_dds_extension(surface.texture)) {
                    // Mods store some images in the packed container that models use.
                    std::vector<std::byte> head = read_file_start(candidate, 128);
                    if (is_packed(head)) head = inflate_packed(read_file(candidate));
                    texture.dds = read_dds_header(head);
                }
                break;
            }
            return texture;
        }));
    }

    for (const E4pElement& element : assets.prototype.root.children) {
        const E4pValue* name = element.name == "defanim" ? element.attribute("name") : nullptr;
        if (const std::string* text = name ? std::get_if<std::string>(name) : nullptr) assets.default_animation = *text;
    }
    if (!assets.model.bones.empty()) {
        const std::size_t dot = assets.model_reference.rfind('.');
        const bool extension = dot != std::string::npos && assets.model_reference.find_first_of("/\\:", dot) == std::string::npos;
        const std::string vmo = assets.model_reference.substr(0, extension ? dot : std::string::npos) + ".vmo";
        const std::filesystem::path file = reading(logical, [&] { return trace_logical(roots, vmo).selected; });
        if (!file.empty()) assets.animations = reading(logical, [&] { return reading(vmo, [&] { return read_vmo(read_file(file)); }); });
    }
    return assets;
}
}

namespace content {
namespace {
// Plain decimals such as "-1.000". std::from_chars for float is missing from Apple's libc++.
bool parse_decimal(std::string_view text, float& value) {
    std::size_t i = 0;
    const bool negative = i < text.size() && text[i] == '-';
    if (i < text.size() && (text[i] == '-' || text[i] == '+')) ++i;
    double number = 0, scale = 1;
    std::size_t digits = 0;
    for (; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i, ++digits) number = number * 10 + (text[i] - '0');
    if (i < text.size() && text[i] == '.') {
        for (++i; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i, ++digits) number += (text[i] - '0') * (scale /= 10);
    }
    if (digits == 0 || i != text.size()) return false;
    value = static_cast<float>(negative ? -number : number);
    return true;
}

float number_attribute(const E4pElement& element, std::string_view name, std::string_view context) {
    const E4pValue* value = element.attribute(name);
    if (value && std::holds_alternative<float>(*value)) return std::get<float>(*value);
    if (value && std::holds_alternative<std::int32_t>(*value)) return static_cast<float>(std::get<std::int32_t>(*value));
    throw Error(std::string(context) + " has no numeric " + std::string(name));
}
}

bool plays_once(const E4pFile& prototype, std::string_view animation) {
    for (const E4pElement& group : prototype.root.children) {
        if (group.name != "animations") continue;
        for (const E4pElement& entry : group.children) {
            const E4pValue* name = entry.attribute("name");
            const E4pValue* mode = entry.attribute("mode");
            if (entry.name == "animation" && name && *name == E4pValue(std::string(animation)) && mode && *mode == E4pValue(0)) return true;
        }
    }
    return false;
}

PrototypeTree load_prototype_tree(Roots roots, std::string_view logical) {
    PrototypeTree tree{.root = load_prototype(roots, logical), .children = {}, .unloaded_children = {}};
    for (const E4pElement& group : tree.root.prototype.root.children) {
        for (const E4pElement& entry : group.children) {
            const E4pValue* filename = entry.name == "Child" ? entry.attribute("Filename") : nullptr;
            const std::string* reference = filename ? std::get_if<std::string>(filename) : nullptr;
            if (!reference || reference->empty()) continue;

            const std::string context = std::string(logical) + ": " + group.name + " child " + *reference;
            PrototypeChild child{.group = group.name, .reference = *reference, .position = {}, .rotation = {}, .assets = {}};
            child.position = {number_attribute(entry, "PosX", context), number_attribute(entry, "PosY", context),
                              number_attribute(entry, "PosZ", context)};

            const E4pValue* rotation = entry.attribute("Rotation");
            const std::string* text = rotation ? std::get_if<std::string>(rotation) : nullptr;
            std::size_t count = 0;
            for (std::string_view rest = text ? std::string_view(*text) : std::string_view(); !rest.empty();) {
                const std::size_t space = std::min(rest.find(' '), rest.size());
                const std::string_view part = rest.substr(0, space);
                rest.remove_prefix(std::min(space + 1, rest.size()));
                if (part.empty()) continue;
                if (count == child.rotation.size() || !parse_decimal(part, child.rotation[count])) count = child.rotation.size() + 1;
                if (count > child.rotation.size()) break;
                ++count;
            }
            if (count != child.rotation.size()) throw Error(context + " has no Rotation of nine numbers");

            // A child that cannot be loaded, such as a particle effect named without a path, is
            // recorded and left out. The parent still loads.
            try {
                child.assets = load_prototype(roots, *reference);
            } catch (const Error& error) {
                tree.unloaded_children.push_back(std::string(logical) + ": " + group.name + " child " + error.what());
                continue;
            }
            tree.children.push_back(std::move(child));
        }
    }
    return tree;
}
}
