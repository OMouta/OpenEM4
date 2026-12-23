#include "loader.hpp"
#include "content/error.hpp"
#include "content/files.hpp"
#include "content/jpeg.hpp"
#include "content/map.hpp"
#include "content/packed.hpp"
#include "content/tga.hpp"
#include "scene/animation.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <exception>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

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

// A JPEG image, a TGA image, which only its file's name tells apart, or a PNG or BMP image, the
// formats SDL reads.
Image read_image(std::span<const std::byte> data, const std::filesystem::path& file) {
    if (content::is_jpeg(data)) {
        content::JpegImage image = content::read_jpeg(data);
        return {.width = image.width, .height = image.height, .pixels = std::move(image.pixels)};
    }
    std::string extension = file.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (extension == ".tga") {
        content::TgaImage image = content::read_tga(data);
        if (image.width > 16384 || image.height > 16384) throw content::Error("image is larger than 16384 pixels a side");
        return {.width = image.width, .height = image.height, .pixels = std::move(image.pixels)};
    }
    SDL_Surface* loaded = SDL_LoadSurface_IO(SDL_IOFromConstMem(data.data(), data.size()), true);
    SDL_Surface* rgba = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
    if (loaded) SDL_DestroySurface(loaded);
    if (!rgba) throw content::Error(std::string("not a DDS, JPEG or TGA image, nor a PNG or BMP image SDL can read: ") + SDL_GetError());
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
std::shared_ptr<const SharedAnimations> load_shared_animations(content::Roots roots) {
    const std::filesystem::path file = content::trace_logical(roots, content::adult_animations).selected;
    if (file.empty()) return nullptr;
    return std::make_shared<const SharedAnimations>(content::reading(content::adult_animations, [&] { return content::read_vmo(content::read_file(file)); }),
                                                    content::adult_animations_once(roots));
}

// moves holds the poses an animated part takes besides the mesh's own.
void add_part(Model& model, const scene::Mesh& mesh, std::size_t vertices, std::size_t indices, const scene::Mat4& model_from_part, std::vector<Group> groups,
              Animate animate = {}, std::vector<Light> lights = {}, const scene::Box& moves = {}) {
    Part part;
    for (const scene::Vertex& vertex : mesh.vertices) {
        part.bounds.add({vertex.position[0], vertex.position[1], vertex.position[2]});
        const scene::Vec3 point = model_from_part.transform_point({vertex.position[0], vertex.position[1], vertex.position[2]});
        for (int axis = 0; axis < 3; ++axis) {
            model.low[axis] = std::min(model.low[axis], point[axis]);
            model.high[axis] = std::max(model.high[axis], point[axis]);
        }
    }
    part.shape = part.bounds;
    part.bounds.merge(moves);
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

// Values computed once per key by whichever job asks for one first. Jobs asking meanwhile wait for
// it; what the computation throws is thrown to each of them.
template <typename Value>
class Once {
public:
    template <typename Compute>
    Value get(const std::string& key, Compute&& compute) {
        std::promise<Value> promise;
        std::shared_future<Value> value;
        bool first;
        {
            const std::lock_guard lock(mutex_);
            auto [found, inserted] = values_.try_emplace(key);
            if (inserted) found->second = promise.get_future().share();
            value = found->second;
            first = inserted;
        }
        if (first) {
            try {
                promise.set_value(compute());
            } catch (...) {
                promise.set_exception(std::current_exception());
            }
        }
        return value.get();
    }

    // Forgets every value. A job asking again computes it again.
    void clear() {
        const std::lock_guard lock(mutex_);
        values_.clear();
    }

private:
    std::mutex mutex_;
    std::map<std::string, std::shared_future<Value>> values_;
};

// A texture file decoded for every model that names it. The job that queues it moves texture out;
// decoders read only the other members.
struct DecodedTexture {
    Texture texture;
    scene::TextureAlpha alpha;
    std::size_t bytes = 0;  // Of the texture's data.
    bool failed = false;
};
using Assets = std::shared_ptr<const content::PrototypeAssets>;

// A texture or buffer a decoded model refers to, in the order the model first uses it.
struct Resource {
    std::string key;                         // Shared by what has the same key; empty for a part's own buffer.
    std::shared_ptr<DecodedTexture> texture;  // Set for a texture.
    Buffer buffer;
};

// A model decoded before its turn to be queued. Its parts refer to its resources by their index in
// resources, where queued items refer to numbers.
struct Decoded {
    std::vector<Resource> resources;
    std::optional<Model> model;  // Empty when it failed.
    std::vector<std::string> unloaded_children;
    std::string error;            // Why content left the model out.
    std::exception_ptr failure;   // Anything else, which ends the load, cancelling included.
    std::size_t bytes = 0;        // Of the buffers and textures it decoded itself.
};

struct Child {
    content::ChildPlacement placement;
    Assets assets;
};
struct Tree {
    Assets root;
    std::vector<Child> children;
    std::vector<std::string> unloaded_children;  // One message per child that failed to load.
};
}

// What the jobs of one scene's load share. The job that queues sets shared_animations and models
// before it starts decoded; decoders read them after claiming.
struct Load {
    Load(Request request, Queue& queue, std::uint64_t generation, std::size_t ahead_limit)
        : request(std::move(request)), queue(queue), generation(generation), decoded(ahead_limit) {}

    const Request request;
    Queue& queue;
    const std::uint64_t generation;
    scene::OrderedWork<Decoded> decoded;
    std::shared_ptr<const SharedAnimations> shared_animations;
    std::vector<std::pair<std::string, std::string>> models;  // Prototype and animation, in the order the map first places them.
    // Attached prototypes are loaded once: on LA Mod's freeplay 1,975 children name 630 of them,
    // such as wheels, doors and effects. Placed ones are loaded for each animation they are
    // placed with; few are.
    Once<Assets> children;
    Once<std::shared_ptr<DecodedTexture>> textures;  // By kind and file.

    void check() const {
        if (!queue.current(generation)) throw Cancelled{};
    }
};

namespace {
std::shared_ptr<DecodedTexture> decode_image(const Load& load, const std::filesystem::path& file) {
    load.check();
    auto decoded = std::make_shared<DecodedTexture>();
    Texture& texture = decoded->texture;
    try {
        std::vector<std::byte> data = content::read_file(file);
        if (content::is_packed(data)) data = content::inflate_packed(data);
        if (data.size() < 4 || std::memcmp(data.data(), "DDS ", 4) != 0) {
            // Models also name JPEG, TGA, PNG and BMP images. They get no mip levels.
            const Image image = read_image(data, file);
            std::vector<std::uint8_t> texel_alpha;
            texel_alpha.reserve(image.pixels.size() / 4);
            for (std::size_t i = 3; i < image.pixels.size(); i += 4) texel_alpha.push_back(image.pixels[i]);
            decoded->alpha = scene::measure_alpha(texel_alpha);
            texture = {.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .width = image.width, .height = image.height,
                       .level_sizes = {static_cast<Uint32>(image.pixels.size())}, .data = bytes_of(image.pixels)};
        } else {
            const content::DdsImage image = content::read_dds(data);
            const bool blocks = image.info.pixel_bytes == 0;
            const SDL_GPUTextureFormat format = blocks ? block_format(image.info.four_cc) : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            if (blocks && std::ranges::find(load.request.sampled, format) == load.request.sampled.end()) throw content::Error("this GPU cannot sample " + image.info.four_cc);
            texture = {.format = format, .width = image.info.width, .height = image.info.height, .level_sizes = {}, .data = {}};
            for (std::size_t i = 0; i < image.levels.size(); ++i) {
                const content::DdsImage::Level& level = image.levels[i];
                if (!blocks) {
                    const std::vector<std::byte> rgba = bytes_of(content::read_dds_rgba(data, image, i));
                    texture.level_sizes.push_back(static_cast<Uint32>(rgba.size()));
                    texture.data.insert(texture.data.end(), rgba.begin(), rgba.end());
                    continue;
                }
                // Block-compressed levels narrower than one block are left out.
                if (!texture.level_sizes.empty() && (level.width < 4 || level.height < 4)) break;
                texture.level_sizes.push_back(static_cast<Uint32>(level.size));
                texture.data.insert(texture.data.end(), data.begin() + static_cast<std::ptrdiff_t>(level.offset),
                                    data.begin() + static_cast<std::ptrdiff_t>(level.offset + level.size));
            }
            decoded->alpha = scene::measure_alpha(content::read_dds_alpha(data, image));
            decoded->alpha.one_bit = image.info.four_cc == "DXT1";
        }
    } catch (const content::Error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Drawing %s in grey: %s", file.generic_string().c_str(), error.what());
        decoded->failed = true;
        return decoded;
    }
    texture.file = file;
    decoded->bytes = texture.data.size();
    return decoded;
}

std::shared_ptr<DecodedTexture> decode_tga(const Load& load, const std::filesystem::path& file) {
    load.check();
    auto decoded = std::make_shared<DecodedTexture>();
    try {
        const content::TgaImage image = content::read_tga(content::read_file(file));
        if (image.width > 16384 || image.height > 16384) throw content::Error("image is larger than 16384 pixels a side");
        decoded->texture = {.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .width = image.width, .height = image.height,
                            .level_sizes = {static_cast<Uint32>(image.pixels.size())}, .data = bytes_of(image.pixels)};
    } catch (const content::Error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Leaving out what %s draws: %s", file.generic_string().c_str(), error.what());
        decoded->failed = true;
        return decoded;
    }
    decoded->bytes = decoded->texture.data.size();
    return decoded;
}

// As content::load_prototype_tree, with children loaded once.
Tree load_tree(Load& load, const std::string& logical) {
    load.check();
    Tree tree{.root = std::make_shared<const content::PrototypeAssets>(content::load_prototype(load.request.roots, logical)), .children = {}, .unloaded_children = {}};
    for (content::ChildPlacement& placement : content::child_placements(tree.root->prototype, logical)) {
        try {
            Assets assets = load.children.get(placement.reference, [&] {
                load.check();
                return std::make_shared<const content::PrototypeAssets>(content::load_prototype(load.request.roots, placement.reference));
            });
            tree.children.push_back({.placement = std::move(placement), .assets = std::move(assets)});
        } catch (const content::Error& error) {
            tree.unloaded_children.push_back(logical + ": " + placement.group + " child " + error.what());
        }
    }
    return tree;
}

// Decodes one model, recording the textures and buffers it refers to in the order a single job
// would queue them.
struct ModelDecoder {
    Load& load;
    Decoded& decoded;
    Model model;
    std::map<std::string, std::size_t> indices;  // Resources by key.

    struct TextureUse {
        std::size_t index;  // A resource index or grey.
        scene::TextureAlpha alpha;
    };

    std::size_t texture(const std::string& key, const std::shared_ptr<DecodedTexture>& texture, bool decoded_here) {
        if (const auto found = indices.find(key); found != indices.end()) return found->second;
        if (decoded_here) decoded.bytes += texture->bytes;
        decoded.resources.push_back({.key = key, .texture = texture, .buffer = {}});
        return indices.emplace(key, decoded.resources.size() - 1).first->second;
    }
    TextureUse texture_for(const content::TextureFile& file) {
        if (file.file.empty()) return {.index = grey, .alpha = {}};
        const std::string key = "image|" + file.file.generic_string();
        bool decoded_here = false;
        const std::shared_ptr<DecodedTexture> found = load.textures.get(key, [&] {
            decoded_here = true;
            return decode_image(load, file.file);
        });
        if (found->failed) return {.index = grey, .alpha = {}};
        return {.index = texture(key, found, decoded_here), .alpha = found->alpha};
    }
    std::size_t tga_texture(const std::filesystem::path& file) {
        const std::string key = "tga|" + file.generic_string();
        bool decoded_here = false;
        const std::shared_ptr<DecodedTexture> found = load.textures.get(key, [&] {
            decoded_here = true;
            return decode_tga(load, file);
        });
        return found->failed ? none : texture(key, found, decoded_here);
    }
    // A buffer with values, shared by every part with the same key unless the key is empty.
    template <typename T>
    std::size_t buffer(const std::string& key, SDL_GPUBufferUsageFlags usage, const std::vector<T>& values) {
        if (!key.empty()) {
            if (const auto found = indices.find(key); found != indices.end()) return found->second;
        }
        decoded.resources.push_back({.key = key, .texture = nullptr, .buffer = {.usage = usage, .data = bytes_of(values)}});
        decoded.bytes += decoded.resources.back().buffer.data.size();
        if (!key.empty()) indices.emplace(key, decoded.resources.size() - 1);
        return decoded.resources.size() - 1;
    }

    void add(const Assets& source, std::string_view name, const scene::Mat4& model_from_part);
};

// Adds a part for a prototype: it plays the named animation, or none when the name is empty.
// Skeletal models take their animations from the .vmo beside them, then from the shared ones.
void ModelDecoder::add(const Assets& source, std::string_view name, const scene::Mat4& model_from_part) {
    const content::PrototypeAssets& assets = *source;
    if (assets.effect) {
        Part part;
        part.model_from_part = model_from_part;
        part.effect = assets.effect;
        for (std::size_t i = 0; i < assets.effect->layers.size(); ++i) {
            const content::EffectLayer& layer = assets.effect->layers[i];
            part.effect_textures.push_back(assets.effect_textures[i].file.empty() ? none : texture_for(assets.effect_textures[i]).index);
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
    std::shared_ptr<Rig> rig;
    scene::Box moves;
    // Parts share their vertices with every part drawn from the same file in the same pose, or
    // playing the same animation the same way.
    std::string pose = assets.model_file.generic_string();
    if (!assets.model.bones.empty()) {
        rig = std::make_shared<Rig>(source, load.shared_animations, scene::skin_weights(assets.model));
        const content::VmoAnimation* found = scene::find_skeletal_animation(assets.model, rig->own_file(), rig->shared_file(), name);
        if (!found) throw content::Error(assets.model_reference + ": no animation file names its bones");
        const bool repeat = !content::plays_once(assets.prototype, found->name);
        pose += '|' + found->name;
        scene::skin(mesh.vertices, rig->weights, scene::pose_bones(assets.model, *found, 0, repeat));
        rig->vertices = mesh.vertices;
        if (found->times.size() > 1) {
            pose += repeat ? "|repeats" : "|once";
            moves = scene::skeletal_bounds(assets.model, rig->weights, *found);
            animate = [rig, found, repeat](float seconds, std::span<scene::Vertex> vertices) {
                scene::skin(vertices, rig->weights, scene::pose_bones(rig->assets->model, *found, seconds, repeat));
            };
        }
    } else if (const bool repeat = !content::plays_once(assets.prototype, name);
               !name.empty() && name != "none" && scene::play_vertex_animation(mesh.vertices, assets.model, name, 0, repeat)) {
        pose += '|' + std::string(name) + (repeat ? "|repeats" : "|once");
        moves = scene::vertex_animation_bounds(assets.model);
        animate = [source = assets.model, clip = std::string(name), repeat](float seconds, std::span<scene::Vertex> vertices) {
            scene::play_vertex_animation(vertices, source, clip, seconds, repeat);
        };
    }
    std::vector<Group> groups;
    for (const scene::MeshGroup& group : mesh.groups) {
        // The colour table only dummies wear, models that stand in for something's size. The one
        // Data places, for the kidnapper in the film of the tutorial's last house, would be a plain
        // board in the middle of its floor. Not drawing them is chosen without evidence.
        if (assets.model.surfaces[group.surface].texture == "VColors_nos3tc.tex") continue;
        const TextureUse texture = texture_for(assets.textures[group.surface]);
        groups.push_back({.texture = texture.index,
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
    const std::size_t vertices = buffer("vertices|" + pose, SDL_GPU_BUFFERUSAGE_VERTEX, mesh.vertices);
    const std::size_t indices = buffer("indices|" + assets.model_file.generic_string(), SDL_GPU_BUFFERUSAGE_INDEX, mesh.indices);
    add_part(model, mesh, vertices, indices, model_from_part, std::move(groups), std::move(animate), std::move(lights), moves);
    model.parts.back().rig = std::move(rig);
}

// Decodes a prototype with its direct children, the model load.models names at piece. The
// prototype plays the named animation, or its default when the name is empty; each child plays
// its own default. Never throws: a failure is recorded in the result.
Decoded decode_model(Load& load, std::size_t piece) {
    const auto& [prototype, animation] = load.models[piece];
    Decoded decoded;
    try {
        Tree tree = load_tree(load, prototype);
        decoded.unloaded_children = std::move(tree.unloaded_children);
        ModelDecoder decoder{.load = load, .decoded = decoded, .model = {}, .indices = {}};
        decoder.add(tree.root, animation.empty() ? std::string_view(tree.root->default_animation) : animation, scene::Mat4{});
        for (const Child& child : tree.children) {
            const std::size_t parts = decoder.model.parts.size();
            decoder.add(child.assets, child.assets->default_animation, scene::placement(child.placement.position, child.placement.rotation));
            if (decoder.model.parts.size() > parts) decoder.model.parts.back().child = child.placement;
        }
        decoded.model = std::move(decoder.model);
    } catch (const content::Error& error) {
        decoded.error = error.what();
    } catch (...) {
        decoded.failure = std::current_exception();
    }
    return decoded;
}

// A decoder's job: decodes models until none is left to claim or the load stops.
void decode_models(Load& load) {
    while (load.queue.current(load.generation)) {
        const std::optional<std::size_t> piece = load.decoded.claim();
        if (!piece) return;
        Decoded decoded = decode_model(load, *piece);
        const std::size_t bytes = decoded.bytes;
        load.decoded.finish(*piece, std::move(decoded), bytes);
    }
}

// The queuing job's side of a load: the numbers handed out so far and what is shared.
struct Loader {
    Load& load;
    std::size_t textures = 0, buffers = 0, models = 0;
    std::map<std::string, std::size_t> numbers;  // Textures and shared buffers queued, by key.

    void emit(Item item) {
        const std::size_t bytes = upload_bytes(item);
        if (!load.queue.push(load.generation, std::move(item), bytes)) throw Cancelled{};
    }
    std::size_t texture(Texture texture) {
        emit(std::move(texture));
        return textures++;
    }
    std::size_t buffer(SDL_GPUBufferUsageFlags usage, std::vector<std::byte> data) {
        emit(Buffer{.usage = usage, .data = std::move(data)});
        return buffers++;
    }
    // The next model, decoded by a decoder or, if none has claimed it, here.
    Decoded take() {
        return load.decoded.take([&](std::size_t piece) { return decode_model(load, piece); });
    }

    std::size_t add(Decoded decoded);
    void add_terrain(const content::MapTerrain& map);
    void add_map();
};

// Queues what a decoded model refers to that is not queued yet, then the model, and returns the
// model's number. Returns none, with only the resources queued, for a model that failed partway.
std::size_t Loader::add(Decoded decoded) {
    if (decoded.failure) std::rethrow_exception(decoded.failure);
    std::vector<std::size_t> numbered;
    for (Resource& resource : decoded.resources) {
        if (const auto found = numbers.find(resource.key); !resource.key.empty() && found != numbers.end()) {
            numbered.push_back(found->second);
            continue;
        }
        const std::size_t number = resource.texture ? texture(std::move(resource.texture->texture)) : buffer(resource.buffer.usage, std::move(resource.buffer.data));
        if (!resource.key.empty()) numbers.emplace(resource.key, number);
        numbered.push_back(number);
    }
    if (!decoded.model) return none;
    const auto number = [&](std::size_t index) { return index == none || index == grey ? index : numbered.at(index); };
    for (Part& part : decoded.model->parts) {
        part.vertices = number(part.vertices);
        part.indices = number(part.indices);
        for (Group& group : part.groups) group.texture = number(group.texture);
        for (Light& light : part.lights) light.corona = number(light.corona);
        for (std::size_t& texture : part.effect_textures) texture = number(texture);
    }
    emit(std::move(*decoded.model));
    return models++;
}

// Every terrain tile of a map, shaped by the map's height grid, as one placed model.
void Loader::add_terrain(const content::MapTerrain& map) {
    // The file is read again here. It must still hold the tiles the layout checked at load.
    const std::vector<std::byte> file = content::read_terrain_tiles(map, load.request.map);
    if (std::ranges::find(load.request.sampled, SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM) == load.request.sampled.end()) {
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
    emit(Place{.model = models++, .world_from_model = scene::Mat4{}, .ground = true});
}

// A map's terrain and every object whose prototype loads. Objects that do not load are counted by
// reason and reported, so a partial scene is never shown as a whole one. An object plays the
// animation the map gives it, or its prototype's default where the map gives none.
void Loader::add_map() {
    const Request& request = load.request;
    const content::MapTerrain map = content::load_map_terrain(request.roots, request.map);
    // The models, each prototype with each animation it is placed with, numbered in the order the
    // map first places them. Decoders start on them while the terrain is queued.
    std::vector<std::size_t> model_of(map.map.objects.size());
    {
        std::map<std::string, std::size_t> by_key;
        for (std::size_t i = 0; i < map.map.objects.size(); ++i) {
            const content::E4mObject& object = map.map.objects[i];
            std::string animation = !request.animation.empty() ? request.animation : object.animation == "none" ? std::string() : object.animation;
            const auto [found, added] = by_key.try_emplace(object.prototype + '|' + animation, load.models.size());
            if (added) load.models.emplace_back(object.prototype, std::move(animation));
            model_of[i] = found->second;
        }
    }
    load.decoded.start(load.models.size());
    add_terrain(map);

    // Groups errors by their cause, without the file names and line numbers in front of it.
    const auto cause = [](const std::string& message) {
        const std::size_t colon = message.rfind(": ");
        return colon == std::string::npos ? message : message.substr(colon + 2);
    };
    std::vector<std::size_t> numbers;  // Model numbers in the order taken, none where they do not load.
    std::set<std::string> prototypes;
    std::map<std::string, std::size_t> skipped, skipped_children;
    std::size_t placed = 0;
    for (std::size_t i = 0; i < map.map.objects.size(); ++i) {
        const content::E4mObject& object = map.map.objects[i];
        if (model_of[i] == numbers.size()) {
            Decoded decoded = take();
            if (decoded.failure) std::rethrow_exception(decoded.failure);
            // A prototype placed with several animations is loaded for each, and counted once.
            const bool first = prototypes.insert(object.prototype).second;
            if (first) {
                for (const std::string& message : decoded.unloaded_children) ++skipped_children[cause(message)];
            }
            if (!decoded.error.empty()) {
                if (first) ++skipped[cause(decoded.error)];
                SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION, "%s", decoded.error.c_str());
            }
            numbers.push_back(add(std::move(decoded)));
        }
        if (numbers[model_of[i]] == none) continue;
        emit(Place{.model = numbers[model_of[i]], .world_from_model = scene::placement(object.position, object.rotation), .object = i});
        ++placed;
    }
    SDL_Log("%s: placed %zu of %zu objects from %zu prototypes", request.map.c_str(), placed, map.map.objects.size(), prototypes.size());
    for (const auto& [reason, count] : skipped) SDL_Log("  %zu prototypes not drawn: %s", count, reason.c_str());
    for (const auto& [reason, count] : skipped_children) SDL_Log("  %zu attached children not drawn: %s", count, reason.c_str());
}

// The queuing job: reads what the scene is made of, starts the decoders and queues every item in
// order, ending with Finished unless the load was cancelled.
void queue_scene(Load& load) {
    // Decoders wait for the work to start; whatever ends this job ends theirs.
    struct Stop {
        Load& load;
        ~Stop() { load.decoded.stop(); }
    } stop{load};
    const Numbers& first = load.request.first;
    Loader loader{.load = load, .textures = first.textures, .buffers = first.buffers, .models = first.models, .numbers = {}};
    std::string error;
    try {
        load.shared_animations = load_shared_animations(load.request.roots);
        if (load.request.map.empty() && load.request.prototype.empty()) {
            for (const std::string& prototype : load.request.prototypes) load.models.emplace_back(prototype, std::string());
            load.decoded.start(load.models.size());
            for (const std::string& prototype : load.request.prototypes) {
                Decoded decoded = loader.take();
                if (!decoded.error.empty()) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Not drawing %s: %s", prototype.c_str(), decoded.error.c_str());
                // An empty model keeps the numbers of the ones after it.
                if (loader.add(std::move(decoded)) == none) {
                    loader.emit(Model{});
                    ++loader.models;
                }
            }
        } else if (load.request.map.empty()) {
            load.models.emplace_back(load.request.prototype, load.request.animation);
            load.decoded.start(1);
            Decoded decoded = loader.take();
            if (!decoded.error.empty()) throw content::Error(decoded.error);
            loader.emit(Place{.model = loader.add(std::move(decoded)), .world_from_model = scene::Mat4{}});
        } else {
            loader.add_map();
        }
    } catch (const Cancelled&) {
        return;
    } catch (const std::exception& failure) {
        error = failure.what();
    }
    // The scene stays shown until the next one, its load with it.
    load.children.clear();
    load.textures.clear();
    try {
        loader.emit(Finished{.error = error});
    } catch (const Cancelled&) {
    }
}
}

std::size_t upload_bytes(const Item& item) {
    if (const Texture* texture = std::get_if<Texture>(&item)) return texture->data.size();
    if (const Buffer* buffer = std::get_if<Buffer>(&item)) return buffer->data.size();
    return 0;
}

SceneLoad::SceneLoad(jobs::Scheduler& scheduler, Request request, Queue& queue, std::uint64_t generation, std::size_t ahead_limit)
    : scheduler_(scheduler), load_(std::make_shared<Load>(std::move(request), queue, generation, ahead_limit)) {
    if (scheduler.workers() == 0) throw std::logic_error("a scene load needs a worker");
    jobs_.push_back(scheduler.submit([load = load_] { queue_scene(*load); }));
    for (std::size_t i = 1; i < scheduler.workers(); ++i) jobs_.push_back(scheduler.submit([load = load_] { decode_models(*load); }));
}

SceneLoad::~SceneLoad() {
    load_->decoded.stop();
    for (const jobs::Job& job : jobs_) scheduler_.cancel(job);
    for (const jobs::Job& job : jobs_) {
        try {
            scheduler_.wait(job);
        } catch (const jobs::Cancelled&) {
        }
    }
}

std::size_t SceneLoad::peak_ahead() const { return load_->decoded.peak_bytes(); }

std::size_t SceneLoad::ahead_waits() const { return load_->decoded.waits(); }
}
