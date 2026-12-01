#include "loader.hpp"
#include "content/error.hpp"
#include "content/files.hpp"
#include "content/map.hpp"
#include "content/packed.hpp"
#include "content/tga.hpp"
#include "scene/animation.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstring>
#include <exception>
#include <map>
#include <memory>
#include <set>
#include <string_view>
#include <utility>
#include <variant>

namespace load {
namespace {
// Thrown inside a load whose generation is no longer current, to stop it.
struct Cancelled {};

SDL_GPUTextureFormat block_format(const std::string& four_cc) {
    if (four_cc == "DXT1") return SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM;
    if (four_cc == "DXT3") return SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM;
    return SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM;
}

struct Image {
    Uint32 width, height;
    std::vector<Uint8> pixels;  // RGBA, row by row.
};

// A PNG or BMP image, the formats SDL reads.
Image read_image(std::span<const std::byte> data) {
    SDL_Surface* loaded = SDL_LoadSurface_IO(SDL_IOFromConstMem(data.data(), data.size()), true);
    SDL_Surface* rgba = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
    if (loaded) SDL_DestroySurface(loaded);
    if (!rgba) throw content::Error(std::string("not a DDS, PNG or BMP image SDL can read: ") + SDL_GetError());
    Image image{.width = static_cast<Uint32>(rgba->w), .height = static_cast<Uint32>(rgba->h), .pixels = {}};
    if (image.width > 16384 || image.height > 16384) {
        SDL_DestroySurface(rgba);
        throw content::Error("image of " + std::to_string(image.width) + " by " + std::to_string(image.height) + " pixels is larger than 16384");
    }
    const std::size_t row = std::size_t{image.width} * 4;
    image.pixels.resize(row * image.height);
    for (Uint32 y = 0; y < image.height; ++y) std::memcpy(image.pixels.data() + y * row, static_cast<const Uint8*>(rgba->pixels) + y * rgba->pitch, row);
    SDL_DestroySurface(rgba);
    return image;
}

template <typename T>
std::vector<std::byte> bytes_of(const std::vector<T>& values) {
    const std::span<const std::byte> bytes = std::as_bytes(std::span(values));
    return {bytes.begin(), bytes.end()};
}

// The animations persons with the adult skeleton share, if a root holds them.
std::optional<content::VmoFile> load_shared_animations(content::Roots roots) {
    const std::filesystem::path file = content::trace_logical(roots, content::adult_animations).selected;
    if (file.empty()) return std::nullopt;
    return content::reading(content::adult_animations, [&] { return content::read_vmo(content::read_file(file)); });
}

void add_part(Model& model, const scene::Mesh& mesh, std::size_t vertices, std::size_t indices, const scene::Mat4& model_from_part, std::vector<Group> groups,
              Animate animate = {}, std::vector<Light> lights = {}) {
    for (const scene::Vertex& vertex : mesh.vertices) {
        const scene::Vec3 point = model_from_part.transform_point({vertex.position[0], vertex.position[1], vertex.position[2]});
        for (int axis = 0; axis < 3; ++axis) {
            model.low[axis] = std::min(model.low[axis], point[axis]);
            model.high[axis] = std::max(model.high[axis], point[axis]);
        }
    }
    Part part;
    part.vertices = vertices;
    part.indices = indices;
    part.groups = std::move(groups);
    part.model_from_part = model_from_part;
    part.lights = std::move(lights);
    if (animate) {
        part.animate = std::move(animate);
        part.posed = mesh.vertices;
    }
    model.parts.push_back(std::move(part));
}

// One scene's load: the numbers handed out so far and what is shared.
struct Loader {
    const Request& request;
    Queue& queue;
    std::uint64_t generation;
    std::size_t textures = 0, buffers = 0, models = 0;
    struct Decoded {
        std::size_t number;  // A texture number or grey.
        scene::TextureAlpha alpha;
    };
    std::map<std::string, Decoded> textures_by_file;
    std::set<std::string> failed_textures;
    std::map<std::string, std::size_t> index_buffers;   // By model file.
    std::map<std::string, std::size_t> vertex_buffers;  // By model file and pose, for parts that do not move.

    void check() const {
        if (!queue.current(generation)) throw Cancelled{};
    }
    void emit(Item item) {
        const std::size_t bytes = upload_bytes(item);
        if (!queue.push(generation, std::move(item), bytes)) throw Cancelled{};
    }
    std::size_t texture(Texture texture) {
        emit(std::move(texture));
        return textures++;
    }
    std::size_t buffer(SDL_GPUBufferUsageFlags usage, std::vector<std::byte> data) {
        emit(Buffer{.usage = usage, .data = std::move(data)});
        return buffers++;
    }
    template <typename T>
    std::size_t shared_buffer(std::map<std::string, std::size_t>& by_key, const std::string& key, SDL_GPUBufferUsageFlags usage, const std::vector<T>& values) {
        if (const auto found = by_key.find(key); found != by_key.end()) return found->second;
        const std::size_t number = buffer(usage, bytes_of(values));
        by_key.emplace(key, number);
        return number;
    }

    // Attached prototypes by logical path, each loaded once: on LA Mod's freeplay 1,975 children
    // name 630 prototypes, such as wheels, doors and effects. One that fails is kept as its message.
    // Placed prototypes are loaded for each animation they are placed with; few are.
    using Assets = std::shared_ptr<const content::PrototypeAssets>;
    std::map<std::string, std::variant<Assets, std::string>> children;
    struct Child {
        content::ChildPlacement placement;
        Assets assets;
    };
    struct Tree {
        Assets root;
        std::vector<Child> children;
        std::vector<std::string> unloaded_children;  // One message per child that failed to load.
    };

    Assets child(const std::string& logical);
    Tree tree(const std::string& logical);
    Decoded texture_for(const content::TextureFile& file);
    std::size_t tga_texture(const std::filesystem::path& file);
    std::size_t add_model(const Tree& tree, const content::VmoFile* shared, std::string_view animation);
    void add_terrain(const content::MapTerrain& map);
    void add_map(const content::VmoFile* shared);
};

Loader::Decoded Loader::texture_for(const content::TextureFile& file) {
    if (file.file.empty()) return {.number = grey, .alpha = {}};
    const std::string key = file.file.generic_string();
    if (const auto found = textures_by_file.find(key); found != textures_by_file.end()) return found->second;
    if (failed_textures.contains(key)) return {.number = grey, .alpha = {}};
    check();

    Texture texture{};
    scene::TextureAlpha alpha;
    try {
        std::vector<std::byte> data = content::read_file(file.file);
        if (content::is_packed(data)) data = content::inflate_packed(data);
        if (data.size() < 4 || std::memcmp(data.data(), "DDS ", 4) != 0) {
            // Mod models also name PNG and BMP images. They get no mip levels.
            const Image image = read_image(data);
            std::vector<std::uint8_t> texel_alpha;
            texel_alpha.reserve(image.pixels.size() / 4);
            for (std::size_t i = 3; i < image.pixels.size(); i += 4) texel_alpha.push_back(image.pixels[i]);
            alpha = scene::measure_alpha(texel_alpha);
            texture = {.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .width = image.width, .height = image.height,
                       .level_sizes = {static_cast<Uint32>(image.pixels.size())}, .data = bytes_of(image.pixels)};
        } else {
            const content::DdsImage image = content::read_dds(data);
            const SDL_GPUTextureFormat format = block_format(image.info.four_cc);
            if (std::ranges::find(request.sampled, format) == request.sampled.end()) throw content::Error("this GPU cannot sample " + image.info.four_cc);
            texture = {.format = format, .width = image.info.width, .height = image.info.height, .level_sizes = {}, .data = {}};
            // Block-compressed levels narrower than one block are left out.
            for (const content::DdsImage::Level& level : image.levels) {
                if (!texture.level_sizes.empty() && (level.width < 4 || level.height < 4)) break;
                texture.level_sizes.push_back(static_cast<Uint32>(level.size));
                texture.data.insert(texture.data.end(), data.begin() + static_cast<std::ptrdiff_t>(level.offset),
                                    data.begin() + static_cast<std::ptrdiff_t>(level.offset + level.size));
            }
            alpha = scene::measure_alpha(content::read_dds_alpha(data, image));
            alpha.one_bit = image.info.four_cc == "DXT1";
        }
    } catch (const content::Error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Drawing %s in grey: %s", key.c_str(), error.what());
        failed_textures.insert(key);
        return {.number = grey, .alpha = {}};
    }
    const Decoded decoded{.number = this->texture(std::move(texture)), .alpha = alpha};
    textures_by_file.emplace(key, decoded);
    return decoded;
}

std::size_t Loader::tga_texture(const std::filesystem::path& file) {
    const std::string key = file.generic_string();
    if (const auto found = textures_by_file.find(key); found != textures_by_file.end()) return found->second.number;
    if (failed_textures.contains(key)) return none;
    check();

    Texture texture{};
    try {
        const content::TgaImage image = content::read_tga(content::read_file(file));
        if (image.width > 16384 || image.height > 16384) throw content::Error("image is larger than 16384 pixels a side");
        texture = {.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .width = image.width, .height = image.height,
                   .level_sizes = {static_cast<Uint32>(image.pixels.size())}, .data = bytes_of(image.pixels)};
    } catch (const content::Error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Leaving out what %s draws: %s", key.c_str(), error.what());
        failed_textures.insert(key);
        return none;
    }
    const std::size_t number = this->texture(std::move(texture));
    textures_by_file.emplace(key, Decoded{.number = number, .alpha = {}});
    return number;
}

Loader::Assets Loader::child(const std::string& logical) {
    auto found = children.find(logical);
    if (found == children.end()) {
        check();
        try {
            found = children.emplace(logical, std::make_shared<const content::PrototypeAssets>(content::load_prototype(request.roots, logical))).first;
        } catch (const content::Error& error) {
            found = children.emplace(logical, std::string(error.what())).first;
        }
    }
    if (const std::string* error = std::get_if<std::string>(&found->second)) throw content::Error(*error);
    return std::get<Assets>(found->second);
}

// As content::load_prototype_tree, with children loaded once.
Loader::Tree Loader::tree(const std::string& logical) {
    Tree tree{.root = std::make_shared<const content::PrototypeAssets>(content::load_prototype(request.roots, logical)), .children = {}, .unloaded_children = {}};
    for (content::ChildPlacement& placement : content::child_placements(tree.root->prototype, logical)) {
        try {
            Assets assets = child(placement.reference);
            tree.children.push_back({.placement = std::move(placement), .assets = std::move(assets)});
        } catch (const content::Error& error) {
            tree.unloaded_children.push_back(logical + ": " + placement.group + " child " + error.what());
        }
    }
    return tree;
}

// Adds a prototype with its direct children and returns its model's number. The prototype plays
// the named animation, or its default when the name is empty; each child plays its own default.
// Skeletal models take their animations from the .vmo beside them, then from shared.
std::size_t Loader::add_model(const Tree& tree, const content::VmoFile* shared, std::string_view animation) {
    Model model;
    const auto add = [&](const content::PrototypeAssets& assets, std::string_view name, const scene::Mat4& model_from_part) {
        if (assets.effect) {
            Part part;
            part.model_from_part = model_from_part;
            part.effect = assets.effect;
            for (std::size_t i = 0; i < assets.effect->layers.size(); ++i) {
                const content::EffectLayer& layer = assets.effect->layers[i];
                part.effect_textures.push_back(assets.effect_textures[i].file.empty() ? none : texture_for(assets.effect_textures[i]).number);
                // For framing: the box particles start in, widened by their largest size.
                const float reach = std::ranges::max(layer.size.values);
                for (const float side : {-1.0f, 1.0f}) {
                    const scene::Vec3 corner = model_from_part.transform_point(
                        {layer.centre[0] + side * (layer.radius[0] + reach), layer.centre[1] + side * (layer.radius[1] + reach), layer.centre[2] + side * (layer.radius[2] + reach)});
                    for (int axis = 0; axis < 3; ++axis) {
                        model.low[axis] = std::min(model.low[axis], corner[axis]);
                        model.high[axis] = std::max(model.high[axis], corner[axis]);
                    }
                }
            }
            model.parts.push_back(std::move(part));
            return;
        }
        scene::Mesh mesh = scene::build_mesh(assets.model);
        if (mesh.indices.empty()) return;
        Animate animate;
        // Parts that do not move share their vertices with every part drawn from the same file in
        // the same pose.
        std::string pose = assets.model_file.generic_string();
        if (!assets.model.bones.empty()) {
            const content::VmoAnimation* found = scene::find_skeletal_animation(assets.model, assets.animations ? &*assets.animations : nullptr, shared, name);
            if (!found) throw content::Error(assets.model_reference + ": no animation file names its bones");
            const bool repeat = !content::plays_once(assets.prototype, found->name);
            pose += '|' + found->name;
            scene::skin(mesh.vertices, assets.model, scene::pose_bones(assets.model, *found, 0, repeat));
            if (found->times.size() > 1) {
                animate = [source = assets.model, clip = *found, repeat](float seconds, std::span<scene::Vertex> vertices) {
                    scene::skin(vertices, source, scene::pose_bones(source, clip, seconds, repeat));
                };
            }
        } else if (const bool repeat = !content::plays_once(assets.prototype, name);
                   !name.empty() && name != "none" && scene::play_vertex_animation(mesh.vertices, assets.model, name, 0, repeat)) {
            animate = [source = assets.model, clip = std::string(name), repeat](float seconds, std::span<scene::Vertex> vertices) {
                scene::play_vertex_animation(vertices, source, clip, seconds, repeat);
            };
        }
        std::vector<Group> groups;
        for (const scene::MeshGroup& group : mesh.groups) {
            const Decoded texture = texture_for(assets.textures[group.surface]);
            groups.push_back({.texture = texture.number,
                              .clamp = false,
                              .first_index = group.first_index,
                              .index_count = group.index_count,
                              .material = scene::surface_material(assets.model.surfaces[group.surface], texture.alpha, assets.prototype),
                              .centre = scene::group_centre(mesh, group)});
        }
        std::vector<Light> lights;
        for (const content::PrototypeLight& light : assets.lights) {
            lights.push_back({.light = light, .corona = light.corona && !light.corona_file.empty() ? tga_texture(light.corona_file) : none});
        }
        const std::size_t vertices = animate ? buffer(SDL_GPU_BUFFERUSAGE_VERTEX, bytes_of(mesh.vertices))
                                             : shared_buffer(vertex_buffers, pose, SDL_GPU_BUFFERUSAGE_VERTEX, mesh.vertices);
        const std::size_t indices = shared_buffer(index_buffers, assets.model_file.generic_string(), SDL_GPU_BUFFERUSAGE_INDEX, mesh.indices);
        add_part(model, mesh, vertices, indices, model_from_part, std::move(groups), std::move(animate), std::move(lights));
    };
    add(*tree.root, animation.empty() ? std::string_view(tree.root->default_animation) : animation, scene::Mat4{});
    for (const Child& child : tree.children) {
        add(*child.assets, child.assets->default_animation, scene::placement(child.placement.position, child.placement.rotation));
    }
    emit(std::move(model));
    return models++;
}

// Every terrain tile of a map, shaped by the map's height grid, as one placed model.
void Loader::add_terrain(const content::MapTerrain& map) {
    const std::vector<std::byte> file = content::read_file(map.terrain_file);
    if (std::ranges::find(request.sampled, SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM) == request.sampled.end()) {
        throw content::Error("this GPU cannot sample DXT1 terrain");
    }
    Model model;
    // Tiles with the same triangles share an index buffer; on the installed maps that is every tile.
    std::map<std::vector<std::uint32_t>, std::size_t> index_buffers;
    for (std::uint32_t row = 0; row < map.terrain.rows; ++row) {
        for (std::uint32_t column = 0; column < map.terrain.columns; ++column) {
            const scene::Mesh mesh = scene::build_terrain_tile(map.map, map.terrain, column, row);
            if (mesh.indices.empty()) continue;
            const auto tile = std::span(file).subspan(map.terrain.tile_offset(column, row), content::EftLayout::tile_bytes);
            const std::size_t texture = this->texture({.format = SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM,
                                                       .width = content::EftLayout::tile_pixels,
                                                       .height = content::EftLayout::tile_pixels,
                                                       .level_sizes = {static_cast<Uint32>(content::EftLayout::tile_bytes)},
                                                       .data = {tile.begin(), tile.end()}});
            auto indices = index_buffers.find(mesh.indices);
            if (indices == index_buffers.end()) indices = index_buffers.emplace(mesh.indices, buffer(SDL_GPU_BUFFERUSAGE_INDEX, bytes_of(mesh.indices))).first;
            add_part(model, mesh, buffer(SDL_GPU_BUFFERUSAGE_VERTEX, bytes_of(mesh.vertices)), indices->second, scene::Mat4{},
                     {{.texture = texture, .clamp = true, .first_index = 0, .index_count = static_cast<Uint32>(mesh.indices.size()), .material = {}, .centre = {}}});
        }
    }
    emit(std::move(model));
    emit(Place{.model = models++, .world_from_model = scene::Mat4{}});
}

// A map's terrain and every object whose prototype loads. Objects that do not load are counted by
// reason and reported, so a partial scene is never shown as a whole one. An object plays the
// animation the map gives it, or its prototype's default where the map gives none.
void Loader::add_map(const content::VmoFile* shared) {
    const content::MapTerrain map = content::load_map_terrain(request.roots, request.map);
    add_terrain(map);

    // Groups errors by their cause, without the file names and line numbers in front of it.
    const auto cause = [](const std::string& message) {
        const std::size_t colon = message.rfind(": ");
        return colon == std::string::npos ? message : message.substr(colon + 2);
    };
    std::map<std::string, std::size_t> numbers;  // Models by prototype and animation, none where they do not load.
    std::set<std::string> prototypes;
    std::map<std::string, std::size_t> skipped, skipped_children;
    std::size_t placed = 0;
    for (const content::E4mObject& object : map.map.objects) {
        const std::string animation = !request.animation.empty() ? request.animation : object.animation == "none" ? std::string() : object.animation;
        const std::string key = object.prototype + '|' + animation;
        auto found = numbers.find(key);
        if (found == numbers.end()) {
            check();
            // A prototype placed with several animations is loaded for each, and counted once.
            const bool first = prototypes.insert(object.prototype).second;
            std::size_t number = none;
            try {
                const Tree tree = this->tree(object.prototype);
                if (first) {
                    for (const std::string& message : tree.unloaded_children) ++skipped_children[cause(message)];
                }
                number = add_model(tree, shared, animation);
            } catch (const content::Error& error) {
                if (first) ++skipped[cause(error.what())];
                SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION, "%s", error.what());
            }
            found = numbers.emplace(key, number).first;
        }
        if (found->second == none) continue;
        emit(Place{.model = found->second, .world_from_model = scene::placement(object.position, object.rotation)});
        ++placed;
    }
    SDL_Log("%s: placed %zu of %zu objects from %zu prototypes", request.map.c_str(), placed, map.map.objects.size(), prototypes.size());
    for (const auto& [reason, count] : skipped) SDL_Log("  %zu prototypes not drawn: %s", count, reason.c_str());
    for (const auto& [reason, count] : skipped_children) SDL_Log("  %zu attached children not drawn: %s", count, reason.c_str());
}
}

std::size_t upload_bytes(const Item& item) {
    if (const Texture* texture = std::get_if<Texture>(&item)) return texture->data.size();
    if (const Buffer* buffer = std::get_if<Buffer>(&item)) return buffer->data.size();
    return 0;
}

void load_scene(const Request& request, Queue& queue, std::uint64_t generation) {
    Loader loader{.request = request, .queue = queue, .generation = generation};
    std::string error;
    try {
        const std::optional<content::VmoFile> shared = load_shared_animations(request.roots);
        if (request.map.empty()) {
            const std::size_t model = loader.add_model(loader.tree(request.prototype), shared ? &*shared : nullptr, request.animation);
            loader.emit(Place{.model = model, .world_from_model = scene::Mat4{}});
        } else {
            loader.add_map(shared ? &*shared : nullptr);
        }
    } catch (const Cancelled&) {
        return;
    } catch (const std::exception& failure) {
        error = failure.what();
    }
    try {
        loader.emit(Finished{.error = error});
    } catch (const Cancelled&) {
    }
}
}
