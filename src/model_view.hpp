#pragma once
#include "content/map.hpp"
#include "content/prototype.hpp"
#include "gpu.hpp"
#include "scene/math.hpp"
#include "scene/mesh.hpp"
#include <cstddef>
#include <map>
#include <string>
#include <utility>
#include <vector>

// An orbiting camera. Z is up; yaw turns about Z and pitch lifts the eye above the horizon.
struct OrbitCamera {
    scene::Vec3 target{0, 0, 0};
    float distance = 500;
    float yaw_degrees = 35;
    float pitch_degrees = 25;
};

// Draws prototypes placed in a scene, and a map's terrain under them.
class ModelView {
public:
    ModelView(const Gpu& gpu, SDL_GPUTextureFormat color_format);
    ~ModelView();
    ModelView(const ModelView&) = delete;
    ModelView& operator=(const ModelView&) = delete;

    // Uploads a prototype with its direct children. Returns a handle for place().
    std::size_t add_model(const content::PrototypeTree& tree);
    void place(std::size_t model, const scene::Mat4& world_from_model);
    // Uploads every terrain tile of a map, shaped by the map's height grid.
    void add_terrain(const content::MapTerrain& map);

    // A camera that frames everything placed so far.
    OrbitCamera framing_camera() const;
    void draw(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* color, Uint32 width, Uint32 height, const OrbitCamera& camera);

private:
    struct Group {
        SDL_GPUTexture* texture;
        SDL_GPUSampler* sampler;
        Uint32 first_index;
        Uint32 index_count;
    };
    struct Part {
        SDL_GPUBuffer* vertices{};
        SDL_GPUBuffer* indices{};
        std::vector<Group> groups;
        scene::Mat4 model_from_part;
    };
    struct Model {
        std::vector<Part> parts;
        scene::Vec3 low{1e30f, 1e30f, 1e30f}, high{-1e30f, -1e30f, -1e30f};
    };
    struct Instance {
        std::size_t model;
        scene::Mat4 world_from_model;
    };

    void add_part(Model& model, const scene::Mesh& mesh, const scene::Mat4& model_from_part, std::vector<Group> groups);
    SDL_GPUBuffer* upload_buffer(SDL_GPUBufferUsageFlags usage, const void* data, Uint32 size);
    SDL_GPUTexture* texture_for(const content::TextureFile& file);
    SDL_GPUTexture* upload_texture(SDL_GPUTextureFormat format, Uint32 width, Uint32 height, const std::vector<std::pair<const void*, Uint32>>& levels);

    SDL_GPUDevice* device_;
    SDL_GPUGraphicsPipeline* pipeline_{};
    SDL_GPUSampler* repeat_sampler_{};
    SDL_GPUSampler* clamp_sampler_{};
    SDL_GPUTexture* fallback_texture_{};
    SDL_GPUTexture* depth_{};
    SDL_GPUTextureFormat depth_format_{};
    Uint32 depth_width_{}, depth_height_{};
    std::map<std::string, SDL_GPUTexture*> textures_;  // By file path, shared between parts.
    std::vector<SDL_GPUTexture*> terrain_textures_;
    std::vector<Model> models_;
    std::vector<Instance> instances_;
    scene::Vec3 low_{1e30f, 1e30f, 1e30f}, high_{-1e30f, -1e30f, -1e30f};
};
