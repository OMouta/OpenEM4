#include "model_view.hpp"
#include "content/error.hpp"
#include "scene/mesh.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <numbers>
#include <stdexcept>

namespace {
struct DrawUniforms {
    scene::Mat4 clip_from_model;
    scene::Mat4 world_from_model;
};

SDL_GPUTextureFormat block_format(const std::string& four_cc) {
    if (four_cc == "DXT1") return SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM;
    if (four_cc == "DXT3") return SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM;
    return SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM;
}
}

ModelView::ModelView(const Gpu& gpu, SDL_GPUTextureFormat color_format, const content::PrototypeTree& tree) : device_(gpu.device) {
    depth_format_ = SDL_GPUTextureSupportsFormat(device_, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)
                        ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT
                        : SDL_GPU_TEXTUREFORMAT_D24_UNORM;

    SDL_GPUShader* vertex = gpu.shader("model", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader* fragment = gpu.shader("model", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
    const SDL_GPUVertexBufferDescription buffer{.slot = 0, .pitch = sizeof(scene::Vertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX, .instance_step_rate = 0};
    const SDL_GPUVertexAttribute attributes[]{
        {.location = 0, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(scene::Vertex, position)},
        {.location = 1, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(scene::Vertex, normal)},
        {.location = 2, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof(scene::Vertex, uv)},
    };
    SDL_GPUColorTargetDescription target{};
    target.format = color_format;
    SDL_GPUGraphicsPipelineCreateInfo desc{};
    desc.vertex_shader = vertex;
    desc.fragment_shader = fragment;
    desc.vertex_input_state.vertex_buffer_descriptions = &buffer;
    desc.vertex_input_state.num_vertex_buffers = 1;
    desc.vertex_input_state.vertex_attributes = attributes;
    desc.vertex_input_state.num_vertex_attributes = 3;
    desc.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    // Models wind counter-clockwise seen from outside, in the right-handed space the camera uses.
    desc.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
    desc.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    desc.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
    desc.depth_stencil_state.enable_depth_test = true;
    desc.depth_stencil_state.enable_depth_write = true;
    desc.target_info.color_target_descriptions = &target;
    desc.target_info.num_color_targets = 1;
    desc.target_info.depth_stencil_format = depth_format_;
    desc.target_info.has_depth_stencil_target = true;
    pipeline_ = SDL_CreateGPUGraphicsPipeline(device_, &desc);
    SDL_ReleaseGPUShader(device_, vertex);
    SDL_ReleaseGPUShader(device_, fragment);
    require(pipeline_, "Create model pipeline");

    SDL_GPUSamplerCreateInfo sampler{};
    sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_LINEAR;
    sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    sampler.max_lod = 16;
    sampler_ = SDL_CreateGPUSampler(device_, &sampler);
    require(sampler_, "Create model sampler");

    const Uint8 grey[4]{160, 160, 160, 255};
    fallback_texture_ = upload_texture(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, 1, {{grey, 4}});

    scene::Vec3 low{1e30f, 1e30f, 1e30f}, high{-1e30f, -1e30f, -1e30f};
    add_part(tree.root, scene::Mat4{}, low, high);
    for (const content::PrototypeChild& child : tree.children) add_part(child.assets, scene::child_transform(child), low, high);

    const scene::Vec3 size{high[0] - low[0], high[1] - low[1], high[2] - low[2]};
    framing_.target = {(low[0] + high[0]) / 2, (low[1] + high[1]) / 2, (low[2] + high[2]) / 2};
    framing_.distance = 1.6f * std::sqrt(scene::dot(size, size));
}

ModelView::~ModelView() {
    SDL_WaitForGPUIdle(device_);
    for (const Part& part : parts_) {
        SDL_ReleaseGPUBuffer(device_, part.vertices);
        SDL_ReleaseGPUBuffer(device_, part.indices);
    }
    for (const auto& [file, texture] : textures_) SDL_ReleaseGPUTexture(device_, texture);
    if (fallback_texture_) SDL_ReleaseGPUTexture(device_, fallback_texture_);
    if (depth_) SDL_ReleaseGPUTexture(device_, depth_);
    if (sampler_) SDL_ReleaseGPUSampler(device_, sampler_);
    if (pipeline_) SDL_ReleaseGPUGraphicsPipeline(device_, pipeline_);
}

void ModelView::add_part(const content::PrototypeAssets& assets, const scene::Mat4& world_from_model, scene::Vec3& low, scene::Vec3& high) {
    const scene::Mesh mesh = scene::build_mesh(assets.model);
    if (mesh.indices.empty()) return;
    for (const scene::Vertex& vertex : mesh.vertices) {
        const scene::Vec3 world = world_from_model.transform_point({vertex.position[0], vertex.position[1], vertex.position[2]});
        for (int axis = 0; axis < 3; ++axis) {
            low[axis] = std::min(low[axis], world[axis]);
            high[axis] = std::max(high[axis], world[axis]);
        }
    }

    Part part;
    part.world_from_model = world_from_model;
    part.vertices = upload_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, mesh.vertices.data(), static_cast<Uint32>(mesh.vertices.size() * sizeof(scene::Vertex)));
    part.indices = upload_buffer(SDL_GPU_BUFFERUSAGE_INDEX, mesh.indices.data(), static_cast<Uint32>(mesh.indices.size() * sizeof(std::uint32_t)));
    for (const scene::MeshGroup& group : mesh.groups) {
        part.groups.push_back({.texture = texture_for(assets.textures[group.surface]), .first_index = group.first_index, .index_count = group.index_count});
    }
    parts_.push_back(std::move(part));
}

SDL_GPUBuffer* ModelView::upload_buffer(SDL_GPUBufferUsageFlags usage, const void* data, Uint32 size) {
    SDL_GPUBufferCreateInfo info{};
    info.usage = usage;
    info.size = size;
    SDL_GPUBuffer* buffer = SDL_CreateGPUBuffer(device_, &info);
    require(buffer, "Create mesh buffer");
    SDL_GPUTransferBufferCreateInfo staging_info{};
    staging_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    staging_info.size = size;
    SDL_GPUTransferBuffer* staging = SDL_CreateGPUTransferBuffer(device_, &staging_info);
    require(staging, "Create mesh staging buffer");
    void* memory = SDL_MapGPUTransferBuffer(device_, staging, false);
    require(memory, "Map mesh staging buffer");
    std::memcpy(memory, data, size);
    SDL_UnmapGPUTransferBuffer(device_, staging);

    SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(device_);
    require(commands, "Acquire mesh upload commands");
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    const SDL_GPUTransferBufferLocation source{.transfer_buffer = staging, .offset = 0};
    const SDL_GPUBufferRegion destination{.buffer = buffer, .offset = 0, .size = size};
    SDL_UploadToGPUBuffer(copy, &source, &destination, false);
    SDL_EndGPUCopyPass(copy);
    require(SDL_SubmitGPUCommandBuffer(commands), "Submit mesh upload");
    SDL_ReleaseGPUTransferBuffer(device_, staging);
    return buffer;
}

SDL_GPUTexture* ModelView::texture_for(const content::TextureFile& file) {
    const std::string key = file.file.generic_string();
    if (const auto found = textures_.find(key); found != textures_.end()) return found->second;

    SDL_GPUTexture* texture = fallback_texture_;
    try {
        const std::vector<std::byte> data = content::read_file(file.file);
        const content::DdsImage image = content::read_dds(data);
        const SDL_GPUTextureFormat format = block_format(image.info.four_cc);
        if (!SDL_GPUTextureSupportsFormat(device_, format, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
            throw content::Error("this GPU cannot sample " + image.info.four_cc);
        }
        // Block-compressed levels narrower than one block are left out.
        std::vector<std::pair<const void*, Uint32>> levels;
        for (const content::DdsImage::Level& level : image.levels) {
            if (!levels.empty() && (level.width < 4 || level.height < 4)) break;
            levels.push_back({data.data() + level.offset, static_cast<Uint32>(level.size)});
        }
        texture = upload_texture(format, image.info.width, image.info.height, levels);
        textures_[key] = texture;
    } catch (const content::Error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Drawing %s in grey: %s", key.c_str(), error.what());
    }
    return texture;
}

SDL_GPUTexture* ModelView::upload_texture(SDL_GPUTextureFormat format, Uint32 width, Uint32 height, const std::vector<std::pair<const void*, Uint32>>& levels) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = 1;
    info.num_levels = static_cast<Uint32>(levels.size());
    SDL_GPUTexture* texture = SDL_CreateGPUTexture(device_, &info);
    require(texture, "Create model texture");

    Uint32 total = 0;
    for (const auto& [data, size] : levels) total += size;
    SDL_GPUTransferBufferCreateInfo staging_info{};
    staging_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    staging_info.size = total;
    SDL_GPUTransferBuffer* staging = SDL_CreateGPUTransferBuffer(device_, &staging_info);
    require(staging, "Create texture staging buffer");
    auto* memory = static_cast<Uint8*>(SDL_MapGPUTransferBuffer(device_, staging, false));
    require(memory, "Map texture staging buffer");
    Uint32 offset = 0;
    for (const auto& [data, size] : levels) {
        std::memcpy(memory + offset, data, size);
        offset += size;
    }
    SDL_UnmapGPUTransferBuffer(device_, staging);

    SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(device_);
    require(commands, "Acquire texture upload commands");
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    offset = 0;
    for (Uint32 level = 0; level < levels.size(); ++level) {
        SDL_GPUTextureTransferInfo source{};
        source.transfer_buffer = staging;
        source.offset = offset;
        SDL_GPUTextureRegion destination{};
        destination.texture = texture;
        destination.mip_level = level;
        destination.w = std::max<Uint32>(1, width >> level);
        destination.h = std::max<Uint32>(1, height >> level);
        destination.d = 1;
        SDL_UploadToGPUTexture(copy, &source, &destination, false);
        offset += levels[level].second;
    }
    SDL_EndGPUCopyPass(copy);
    require(SDL_SubmitGPUCommandBuffer(commands), "Submit texture upload");
    SDL_ReleaseGPUTransferBuffer(device_, staging);
    return texture;
}

void ModelView::draw(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* color, Uint32 width, Uint32 height, const OrbitCamera& camera) {
    if (!depth_ || depth_width_ != width || depth_height_ != height) {
        if (depth_) SDL_ReleaseGPUTexture(device_, depth_);
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = depth_format_;
        info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
        info.width = depth_width_ = width;
        info.height = depth_height_ = height;
        info.layer_count_or_depth = info.num_levels = 1;
        depth_ = SDL_CreateGPUTexture(device_, &info);
        require(depth_, "Create depth target");
    }

    const float yaw = camera.yaw_degrees * std::numbers::pi_v<float> / 180;
    const float pitch = camera.pitch_degrees * std::numbers::pi_v<float> / 180;
    const scene::Vec3 eye{camera.target[0] + camera.distance * std::cos(pitch) * std::cos(yaw),
                          camera.target[1] + camera.distance * std::cos(pitch) * std::sin(yaw),
                          camera.target[2] + camera.distance * std::sin(pitch)};
    const scene::Mat4 clip_from_world =
        scene::perspective(35 * std::numbers::pi_v<float> / 180, static_cast<float>(width) / static_cast<float>(height),
                           camera.distance / 100, camera.distance * 10) *
        scene::look_at(eye, camera.target, {0, 0, 1});

    SDL_GPUColorTargetInfo target{};
    target.texture = color;
    target.clear_color = {0.18f, 0.20f, 0.23f, 1};
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = depth_;
    depth.clear_depth = 1;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &target, 1, &depth);
    SDL_BindGPUGraphicsPipeline(pass, pipeline_);
    for (const Part& part : parts_) {
        const DrawUniforms uniforms{.clip_from_model = clip_from_world * part.world_from_model, .world_from_model = part.world_from_model};
        SDL_PushGPUVertexUniformData(commands, 0, &uniforms, sizeof uniforms);
        const SDL_GPUBufferBinding vertices{.buffer = part.vertices, .offset = 0};
        const SDL_GPUBufferBinding indices{.buffer = part.indices, .offset = 0};
        SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
        SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
        for (const Group& group : part.groups) {
            const SDL_GPUTextureSamplerBinding binding{.texture = group.texture, .sampler = sampler_};
            SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
            SDL_DrawGPUIndexedPrimitives(pass, group.index_count, 1, group.first_index, 0, 0);
        }
    }
    SDL_EndGPURenderPass(pass);
}
