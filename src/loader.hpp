#pragma once
#include "content/effect.hpp"
#include "content/prototype.hpp"
#include "content/vmo.hpp"
#include "jobs/scheduler.hpp"
#include "scene/animation.hpp"
#include "scene/loading.hpp"
#include "scene/material.hpp"
#include "scene/math.hpp"
#include "scene/mesh.hpp"
#include <SDL3/SDL_gpu.h>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

// Reading and decoding a scene in jobs on a scheduler's workers. What they decode reaches the
// thread that uploads it as a sequence of items, applied in order. Textures, buffers and models
// are numbered in the order they arrive, from 0 in each world, and later items refer to them by
// number.
namespace load {
constexpr std::size_t none = static_cast<std::size_t>(-1);  // Draws nothing.
constexpr std::size_t grey = none - 1;                      // Draws a texture that failed to load in grey.

struct Texture {
    SDL_GPUTextureFormat format;
    Uint32 width, height;
    std::vector<Uint32> level_sizes;  // Largest level first.
    std::vector<std::byte> data;      // The levels one after another.
    std::filesystem::path file{};     // The image it was read from, if it was.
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

// The animations persons with the adult skeleton share, and the names of those that play once.
struct SharedAnimations {
    content::VmoFile file;
    std::vector<std::string> once;
};

// What it takes to pose a skeletal part in any of its animations.
struct Rig {
    std::shared_ptr<const content::PrototypeAssets> assets;
    std::shared_ptr<const SharedAnimations> shared;  // Null if no root holds them.
    scene::SkinWeights weights;
    std::vector<scene::Vertex> vertices;  // In the pose the part was built in.

    const content::VmoFile* own_file() const { return assets->animations ? &*assets->animations : nullptr; }
    const content::VmoFile* shared_file() const { return shared ? &shared->file : nullptr; }
};

struct Part {
    std::size_t vertices = none, indices = none;  // Buffer numbers.
    std::vector<Group> groups;
    scene::Mat4 model_from_part;
    // Set for parts that move. Poses the vertices at a time. Parts that share their vertex buffer
    // pose the same.
    Animate animate;
    std::vector<scene::Vertex> posed;  // The vertices animate writes before they are uploaded.
    std::shared_ptr<const Rig> rig;    // Of a skeletal part.
    scene::Box bounds;                 // In the part's space, around every pose. Empty for an effect.
    scene::Box shape;                  // In the part's space, around the pose it was built in.
    std::vector<Light> lights;
    // A particle effect has no mesh. Its layers' textures are none where no file was found.
    std::optional<content::Effect> effect;
    std::vector<std::size_t> effect_textures;
    std::optional<content::ChildPlacement> child;  // How its prototype attaches it, for a child's part.
};

struct Model {
    std::vector<Part> parts;
    scene::Vec3 low{1e30f, 1e30f, 1e30f}, high{-1e30f, -1e30f, -1e30f};
};

struct Place {
    std::size_t model;
    scene::Mat4 world_from_model;
    // The map's terrain. The camera frames it in place of the objects, which mods also park
    // far outside the map.
    bool ground = false;
    std::size_t object = none;  // The map object placed, by its index in the map's objects.
    // Its skeletal parts play what ModelView::play gives this instance, rather than the animation
    // every other instance of the model plays with them.
    bool alone = false;
};

// The last item of a load. A load that failed carries the error.
struct Finished {
    std::string error;
};

using Item = std::variant<Texture, Buffer, Model, Place, Finished>;
using Queue = scene::LoadQueue<Item>;

// How many textures, buffers and models a scene holds, which a load's numbers start from.
struct Numbers {
    std::size_t textures = 0, buffers = 0, models = 0;
};

struct Request {
    std::string prototype;  // Logical path of a prototype to show, or empty.
    std::string map;        // Logical path of a map to show, or empty.
    std::vector<std::filesystem::path> roots;
    std::string animation;  // Played instead of each object's default when set.
    std::vector<SDL_GPUTextureFormat> sampled;  // The block-compressed formats the GPU can sample.
    // Without a prototype or map: prototypes to load as models, each playing its default
    // animation and placed nowhere, for a scene that has loaded and goes on to show more. Model
    // first.models + i is prototypes[i], empty where it does not load; textures and buffers are
    // numbered after first's too, and none is shared with what the scene holds.
    std::vector<std::string> prototypes;
    Numbers first;
};

// The bytes of GPU data an item carries.
std::size_t upload_bytes(const Item& item);

struct Load;

// Loads a prototype with its children, a map's terrain and every object whose prototype loads,
// or the request's prototypes, into the queue for generation, ending with Finished. Each texture
// file is read once, and one that fails is reported once. Parts share buffers with every part
// drawn from the same model file in the same pose, or playing the same animation the same way,
// and terrain tiles with the same triangles share an index buffer.
//
// One job queues items, the others decode models: each prototype with each animation the map
// places it with, claimed in the order the map first places them. The items are those a single
// job would queue, in the same order, with the same numbers, on any number of workers. Decoders
// stop claiming while models decoded ahead of their turn hold ahead_limit bytes or more, so those
// hold at most ahead_limit bytes plus a model per worker. The load needs a worker: in serial mode
// it would wait for frames on their own thread.
class SceneLoad {
public:
    SceneLoad(jobs::Scheduler& scheduler, Request request, Queue& queue, std::uint64_t generation, std::size_t ahead_limit);
    // Stops the load and waits for its jobs, which stop at the next prototype or texture. Start
    // the queue's next world first: a job waiting for room in the queue waits until then.
    ~SceneLoad();
    SceneLoad(const SceneLoad&) = delete;
    SceneLoad& operator=(const SceneLoad&) = delete;

    // The most bytes models decoded ahead of their turn have held at once, and how many times a
    // decoder has waited for room.
    std::size_t peak_ahead() const;
    std::size_t ahead_waits() const;

private:
    jobs::Scheduler& scheduler_;
    std::shared_ptr<Load> load_;
    std::vector<jobs::Job> jobs_;
};
}
