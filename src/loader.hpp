#pragma once
#include "content/effect.hpp"
#include "content/prototype.hpp"
#include "scene/loading.hpp"
#include "scene/material.hpp"
#include "scene/math.hpp"
#include "scene/mesh.hpp"
#include <SDL3/SDL_gpu.h>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

// Reading and decoding a scene on a thread of its own. What it decodes reaches the thread that
// uploads it as a sequence of items, applied in order. Textures, buffers and models are numbered
// in the order they arrive, from 0 in each world, and later items refer to them by number.
namespace load {
constexpr std::size_t none = static_cast<std::size_t>(-1);  // Draws nothing.
constexpr std::size_t grey = none - 1;                      // Draws a texture that failed to load in grey.

struct Texture {
    SDL_GPUTextureFormat format;
    Uint32 width, height;
    std::vector<Uint32> level_sizes;  // Largest level first.
    std::vector<std::byte> data;      // The levels one after another.
};

struct Buffer {
    SDL_GPUBufferUsageFlags usage;
    std::vector<std::byte> data;
};

// A run of a part's indices drawn with one texture.
struct Group {
    std::size_t texture;  // A texture number or grey.
    bool clamp;           // Terrain tiles meet edge to edge, so their texture must not wrap.
    Uint32 first_index;
    Uint32 index_count;
    scene::Material material;
    scene::Vec3 centre;  // In the part's space, where blended draws are sorted from.
};

struct Light {
    content::PrototypeLight light;
    std::size_t corona;  // A texture number, or none when the light has no corona or it was not found.
};

using Animate = std::function<void(float seconds, std::span<scene::Vertex> vertices)>;

struct Part {
    std::size_t vertices = none, indices = none;  // Buffer numbers.
    std::vector<Group> groups;
    scene::Mat4 model_from_part;
    Animate animate;                    // Set for parts that move. Poses the vertices at a time.
    std::vector<scene::Vertex> posed;  // The vertices animate writes before they are uploaded.
    std::vector<Light> lights;
    // A particle effect has no mesh. Its layers' textures are none where no file was found.
    std::optional<content::Effect> effect;
    std::vector<std::size_t> effect_textures;
};

struct Model {
    std::vector<Part> parts;
    scene::Vec3 low{1e30f, 1e30f, 1e30f}, high{-1e30f, -1e30f, -1e30f};
};

struct Place {
    std::size_t model;
    scene::Mat4 world_from_model;
};

// The last item of a load. A load that failed carries the error.
struct Finished {
    std::string error;
};

using Item = std::variant<Texture, Buffer, Model, Place, Finished>;
using Queue = scene::LoadQueue<Item>;

struct Request {
    std::string prototype;  // Logical path of a prototype to show, or empty.
    std::string map;        // Logical path of a map to show, or empty.
    std::vector<std::filesystem::path> roots;
    std::string animation;  // Played instead of each object's default when set.
    std::vector<SDL_GPUTextureFormat> sampled;  // The block-compressed formats the GPU can sample.
};

// The bytes of GPU data an item carries.
std::size_t upload_bytes(const Item& item);

// Loads a prototype with its children, or a map's terrain and every object whose prototype loads,
// into the queue for generation, ending with Finished. Each texture file is read once, and one that
// fails is reported once. Parts that do not move share buffers with every part drawn from the same
// model file in the same pose, and terrain tiles with the same triangles share an index buffer.
// Returns early, without Finished, once generation is no longer current.
void load_scene(const Request& request, Queue& queue, std::uint64_t generation);
}
