#pragma once
#include "content/prototype.hpp"
#include "gpu.hpp"
#include "scene/math.hpp"
#include <map>
#include <string>
#include <vector>

// An orbiting camera. Z is up; yaw turns about Z and pitch lifts the eye above the horizon.
struct OrbitCamera {
    scene::Vec3 target{0, 0, 0};
    float distance = 500;
    float yaw_degrees = 35;
    float pitch_degrees = 25;
};

// Draws one prototype with its direct children.
class ModelView {
public:
    ModelView(const Gpu& gpu, SDL_GPUTextureFormat color_format, const content::PrototypeTree& tree);
    ~ModelView();
    ModelView(const ModelView&) = delete;
    ModelView& operator=(const ModelView&) = delete;

    // A camera that frames the whole prototype.
    OrbitCamera framing_camera() const { return framing_; }
    void draw(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* color, Uint32 width, Uint32 height, const OrbitCamera& camera);

private:
    struct Group {
        SDL_GPUTexture* texture;
        Uint32 first_index;
        Uint32 index_count;
    };
    struct Part {
        SDL_GPUBuffer* vertices{};
        SDL_GPUBuffer* indices{};
        std::vector<Group> groups;
        scene::Mat4 world_from_model;
    };

    void add_part(const content::PrototypeAssets& assets, const scene::Mat4& world_from_model, scene::Vec3& low, scene::Vec3& high);
    SDL_GPUBuffer* upload_buffer(SDL_GPUBufferUsageFlags usage, const void* data, Uint32 size);
    SDL_GPUTexture* texture_for(const content::TextureFile& file);
    SDL_GPUTexture* upload_texture(SDL_GPUTextureFormat format, Uint32 width, Uint32 height, const std::vector<std::pair<const void*, Uint32>>& levels);

    SDL_GPUDevice* device_;
    SDL_GPUGraphicsPipeline* pipeline_{};
    SDL_GPUSampler* sampler_{};
    SDL_GPUTexture* fallback_texture_{};
    SDL_GPUTexture* depth_{};
    SDL_GPUTextureFormat depth_format_{};
    Uint32 depth_width_{}, depth_height_{};
    std::map<std::string, SDL_GPUTexture*> textures_;  // By file path, shared between parts.
    std::vector<Part> parts_;
    OrbitCamera framing_;
};
