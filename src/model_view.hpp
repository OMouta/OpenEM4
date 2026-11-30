#pragma once
#include "content/map.hpp"
#include "content/prototype.hpp"
#include "gpu.hpp"
#include "scene/camera.hpp"
#include "scene/light.hpp"
#include "scene/material.hpp"
#include "scene/math.hpp"
#include "scene/mesh.hpp"
#include "scene/particles.hpp"
#include "scene/sprite.hpp"
#include <cstddef>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Draws prototypes placed in a scene with their lights and particle effects, and a map's terrain
// under them.
class ModelView {
public:
    ModelView(const Gpu& gpu, SDL_GPUTextureFormat color_format);
    ~ModelView();
    ModelView(const ModelView&) = delete;
    ModelView& operator=(const ModelView&) = delete;

    // Uploads a prototype with its direct children. The prototype plays the named animation, or
    // its default when the name is empty; each child plays its own default. Skeletal models take
    // their animations from the .vmo beside them, then from shared. Returns a handle for place().
    std::size_t add_model(const content::PrototypeTree& tree, const content::VmoFile* shared, std::string_view animation);
    void place(std::size_t model, const scene::Mat4& world_from_model);
    // Uploads every terrain tile of a map, shaped by the map's height grid.
    void add_terrain(const content::MapTerrain& map);

    // A camera that frames everything placed so far.
    scene::OrbitCamera framing_camera() const;
    // Draws the scene with every animation and flashing light at the given time.
    void draw(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* color, Uint32 width, Uint32 height, const scene::OrbitCamera& camera, float seconds,
              const scene::LightSwitches& lights);

    // The meshes and textures uploaded so far and the staging memory used to upload them.
    struct UploadStats {
        std::size_t buffers = 0, buffer_bytes = 0;
        std::size_t textures = 0, texture_bytes = 0;
        std::size_t staging_bytes = 0, largest_staging = 0;
    };
    const UploadStats& upload_stats() const { return stats_; }

private:
    struct Group {
        SDL_GPUTexture* texture;
        SDL_GPUSampler* sampler;
        Uint32 first_index;
        Uint32 index_count;
        scene::Material material;
        scene::Vec3 centre;  // In the part's space, where blended draws are sorted from.
    };
    struct Texture {
        SDL_GPUTexture* texture;
        scene::TextureAlpha alpha;
    };
    using Animate = std::function<void(float seconds, std::span<scene::Vertex> vertices)>;
    struct Light {
        content::PrototypeLight light;
        SDL_GPUTexture* corona;  // Null when the light has no corona or its texture was not found.
    };
    struct Part {
        SDL_GPUBuffer* vertices{};
        SDL_GPUBuffer* indices{};
        std::vector<Group> groups;
        scene::Mat4 model_from_part;
        Animate animate;                    // Set for parts that move. Poses the vertices at a time.
        std::vector<scene::Vertex> posed;  // The vertices animate writes before they are uploaded.
        std::vector<Light> lights;
        // A particle effect has no mesh. Its layers' textures are null where none was found.
        std::optional<content::Effect> effect;
        std::vector<SDL_GPUTexture*> effect_textures;
    };
    struct Model {
        std::vector<Part> parts;
        scene::Vec3 low{1e30f, 1e30f, 1e30f}, high{-1e30f, -1e30f, -1e30f};
    };
    struct Instance {
        std::size_t model;
        scene::Mat4 world_from_model;
    };

    // A run of sprite vertices drawn with one texture, such as one corona.
    struct SpriteDraw {
        Uint32 first_vertex;
        Uint32 vertex_count;
        SDL_GPUTexture* texture;
        scene::Blend blend;  // alpha_blend or additive.
    };

    void add_part(Model& model, const scene::Mesh& mesh, SDL_GPUBuffer* vertices, SDL_GPUBuffer* indices, const scene::Mat4& model_from_part,
                  std::vector<Group> groups, Animate animate = {}, std::vector<Light> lights = {});
    void upload_poses(SDL_GPUCommandBuffer* commands, float seconds);
    void upload_sprites(SDL_GPUCommandBuffer* commands, std::span<const scene::SpriteVertex> vertices);
    // The buffer uploaded under key, uploading data for it the first time.
    SDL_GPUBuffer* shared_buffer(std::map<std::string, SDL_GPUBuffer*>& buffers, const std::string& key, SDL_GPUBufferUsageFlags usage, std::span<const std::byte> data);
    SDL_GPUBuffer* upload_buffer(SDL_GPUBufferUsageFlags usage, std::span<const std::byte> data);
    Texture texture_for(const content::TextureFile& file);
    SDL_GPUTexture* tga_texture(const std::filesystem::path& file);
    SDL_GPUTexture* upload_texture(SDL_GPUTextureFormat format, Uint32 width, Uint32 height, const std::vector<std::pair<const void*, Uint32>>& levels);

    SDL_GPUDevice* device_;
    // By blend, then whether the surface is two-sided.
    SDL_GPUGraphicsPipeline* pipelines_[3][2]{};
    SDL_GPUGraphicsPipeline* sprite_pipelines_[2]{};  // Mixed by alpha, then added.
    SDL_GPUTexture* white_texture_{};
    SDL_GPUBuffer* sprite_vertices_{};
    SDL_GPUTransferBuffer* sprite_staging_{};
    Uint32 sprite_capacity_{};  // In bytes, of both buffers.
    SDL_GPUSampler* repeat_sampler_{};
    SDL_GPUSampler* clamp_sampler_{};
    SDL_GPUTexture* fallback_texture_{};
    SDL_GPUTransferBuffer* pose_staging_{};
    Uint32 pose_staging_size_{};
    float posed_seconds_ = std::numeric_limits<float>::quiet_NaN();
    SDL_GPUTexture* depth_{};
    SDL_GPUTextureFormat depth_format_{};
    Uint32 depth_width_{}, depth_height_{};
    std::map<std::string, Texture> textures_;  // By file path, shared between parts.
    std::set<std::string> failed_textures_;    // By file path, each reported once.
    std::vector<SDL_GPUBuffer*> buffers_;       // Every mesh buffer, once.
    std::map<std::string, SDL_GPUBuffer*> index_buffers_;   // By model file.
    std::map<std::string, SDL_GPUBuffer*> vertex_buffers_;  // By model file and pose, for parts that do not move.
    std::vector<SDL_GPUTexture*> terrain_textures_;
    std::vector<Model> models_;
    std::vector<Instance> instances_;
    scene::Vec3 low_{1e30f, 1e30f, 1e30f}, high_{-1e30f, -1e30f, -1e30f};
    UploadStats stats_;
};
