#include "model_view.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {
struct DrawUniforms {
    scene::Mat4 clip_from_model;
    scene::Mat4 world_from_model;
};
}


ModelView::ModelView(const Gpu& gpu, SDL_GPUTextureFormat color_format, jobs::Scheduler& scheduler) : device_(gpu.device), scheduler_(scheduler) {
    depth_format_ = SDL_GPUTextureSupportsFormat(device_, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)
                        ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT
                        : SDL_GPU_TEXTUREFORMAT_D24_UNORM;

    SDL_GPUShader* vertex = gpu.shader("model", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader* fragment = gpu.shader("model", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
    const SDL_GPUVertexBufferDescription buffer{.slot = 0, .pitch = sizeof(scene::Vertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX, .instance_step_rate = 0};
    const SDL_GPUVertexAttribute attributes[]{
        {.location = 0, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(scene::Vertex, position)},
        {.location = 1, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(scene::Vertex, normal)},
        {.location = 2, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof(scene::Vertex, uv)},
    };
    SDL_GPUColorTargetDescription target{};
    target.format = color_format;
    target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
    target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    // The target's alpha stays at its cleared 1, so captures are opaque.
    target.blend_state.enable_color_write_mask = true;
    target.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;
    SDL_GPUGraphicsPipelineCreateInfo desc{};
    desc.vertex_shader = vertex;
    desc.fragment_shader = fragment;
    desc.vertex_input_state.vertex_buffer_descriptions = &buffer;
    desc.vertex_input_state.num_vertex_buffers = 1;
    desc.vertex_input_state.vertex_attributes = attributes;
    desc.vertex_input_state.num_vertex_attributes = 3;
    desc.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    // Models wind counter-clockwise seen from outside, in the right-handed space the camera uses.
    desc.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    desc.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
    desc.depth_stencil_state.enable_depth_test = true;
    desc.target_info.color_target_descriptions = &target;
    desc.target_info.num_color_targets = 1;
    desc.target_info.depth_stencil_format = depth_format_;
    desc.target_info.has_depth_stencil_target = true;
    for (const scene::Blend blend : {scene::Blend::opaque, scene::Blend::alpha_test, scene::Blend::alpha_blend}) {
        const bool blended = blend == scene::Blend::alpha_blend;
        desc.depth_stencil_state.enable_depth_write = !blended;
        target.blend_state.enable_blend = blended;
        for (const bool two_sided : {false, true}) {
            desc.rasterizer_state.cull_mode = two_sided ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK;
            pipelines_[static_cast<int>(blend)][two_sided] = SDL_CreateGPUGraphicsPipeline(device_, &desc);
        }
    }
    SDL_ReleaseGPUShader(device_, vertex);
    SDL_ReleaseGPUShader(device_, fragment);
    for (const auto& by_side : pipelines_) {
        for (SDL_GPUGraphicsPipeline* pipeline : by_side) require(pipeline, "Create model pipeline");
    }

    // Sprites are tested against depth but leave it alone, and show from both sides.
    vertex = gpu.shader("sprite", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    fragment = gpu.shader("sprite", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
    const SDL_GPUVertexBufferDescription sprite_buffer{.slot = 0, .pitch = sizeof(scene::SpriteVertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX, .instance_step_rate = 0};
    const SDL_GPUVertexAttribute sprite_attributes[]{
        {.location = 0, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(scene::SpriteVertex, position)},
        {.location = 1, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof(scene::SpriteVertex, uv)},
        {.location = 2, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, .offset = offsetof(scene::SpriteVertex, colour)},
    };
    desc.vertex_shader = vertex;
    desc.fragment_shader = fragment;
    desc.vertex_input_state.vertex_buffer_descriptions = &sprite_buffer;
    desc.vertex_input_state.vertex_attributes = sprite_attributes;
    desc.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    desc.depth_stencil_state.enable_depth_write = false;
    target.blend_state.enable_blend = true;
    for (const bool additive : {false, true}) {
        target.blend_state.dst_color_blendfactor = additive ? SDL_GPU_BLENDFACTOR_ONE : SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        sprite_pipelines_[additive] = SDL_CreateGPUGraphicsPipeline(device_, &desc);
    }
    SDL_ReleaseGPUShader(device_, vertex);
    SDL_ReleaseGPUShader(device_, fragment);
    for (SDL_GPUGraphicsPipeline* pipeline : sprite_pipelines_) require(pipeline, "Create sprite pipeline");

    SDL_GPUSamplerCreateInfo sampler{};
    sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_LINEAR;
    sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    sampler.max_lod = 16;
    repeat_sampler_ = SDL_CreateGPUSampler(device_, &sampler);
    require(repeat_sampler_, "Create model sampler");
    // Terrain tiles meet edge to edge, so their texture must not wrap.
    sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    clamp_sampler_ = SDL_CreateGPUSampler(device_, &sampler);
    require(clamp_sampler_, "Create terrain sampler");

    const Uint8 grey[4]{160, 160, 160, 255}, white[4]{255, 255, 255, 255};
    fallback_texture_ = solid_texture(grey);
    white_texture_ = solid_texture(white);
}

ModelView::~ModelView() {
    clear();
    // On Metal SDL frees samplers and pipelines at once, without counting the command buffers that
    // use them, so they are released only after the GPU has finished every frame.
    SDL_WaitForGPUIdle(device_);
    if (fallback_texture_) SDL_ReleaseGPUTexture(device_, fallback_texture_);
    if (white_texture_) SDL_ReleaseGPUTexture(device_, white_texture_);
    if (sprite_vertices_) SDL_ReleaseGPUBuffer(device_, sprite_vertices_);
    if (sprite_staging_) SDL_ReleaseGPUTransferBuffer(device_, sprite_staging_);
    for (SDL_GPUGraphicsPipeline* pipeline : sprite_pipelines_) {
        if (pipeline) SDL_ReleaseGPUGraphicsPipeline(device_, pipeline);
    }
    if (pose_staging_) SDL_ReleaseGPUTransferBuffer(device_, pose_staging_);
    if (depth_) SDL_ReleaseGPUTexture(device_, depth_);
    if (repeat_sampler_) SDL_ReleaseGPUSampler(device_, repeat_sampler_);
    if (clamp_sampler_) SDL_ReleaseGPUSampler(device_, clamp_sampler_);
    for (const auto& by_side : pipelines_) {
        for (SDL_GPUGraphicsPipeline* pipeline : by_side) {
            if (pipeline) SDL_ReleaseGPUGraphicsPipeline(device_, pipeline);
        }
    }
}

SDL_GPUTexture* ModelView::solid_texture(const Uint8 (&rgba)[4]) {
    const auto* bytes = reinterpret_cast<const std::byte*>(rgba);
    apply(load::Texture{.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .width = 1, .height = 1, .level_sizes = {4}, .data = {bytes, bytes + 4}});
    SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(device_);
    require(commands, "Acquire texture upload commands");
    record_uploads(commands);
    require(SDL_SubmitGPUCommandBuffer(commands), "Submit texture upload");
    SDL_GPUTexture* texture = textures_.back();
    textures_.pop_back();
    stats_ = {};
    return texture;
}

void ModelView::apply(load::Item item) {
    if (auto* texture = std::get_if<load::Texture>(&item)) {
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = texture->format;
        info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width = texture->width;
        info.height = texture->height;
        info.layer_count_or_depth = 1;
        info.num_levels = static_cast<Uint32>(texture->level_sizes.size());
        SDL_GPUTexture* created = SDL_CreateGPUTexture(device_, &info);
        require(created, "Create texture");
        copies_.push_back({.item = std::move(item), .number = textures_.size()});
        textures_.push_back(created);
        ++applied_.resources;
    } else if (auto* buffer = std::get_if<load::Buffer>(&item)) {
        SDL_GPUBufferCreateInfo info{};
        info.usage = buffer->usage;
        info.size = static_cast<Uint32>(buffer->data.size());
        SDL_GPUBuffer* created = SDL_CreateGPUBuffer(device_, &info);
        require(created, "Create mesh buffer");
        copies_.push_back({.item = std::move(item), .number = buffers_.size()});
        buffers_.push_back(created);
        ++applied_.resources;
    } else if (auto* model = std::get_if<load::Model>(&item)) {
        // Moving parts that arrive are posed at the next draw, each vertex buffer by the first part
        // that draws from it.
        for (std::size_t i = 0; i < model->parts.size(); ++i) {
            load::Part& part = model->parts[i];
            if (!part.animate) continue;
            if (part.vertices >= posed_buffers_.size()) posed_buffers_.resize(part.vertices + 1);
            if (posed_buffers_[part.vertices]) {
                part.animate = nullptr;
                part.posed = {};
                continue;
            }
            posed_buffers_[part.vertices] = true;
            posers_.push_back({.model = models_.size(), .part = i, .offset = 0});
            posed_seconds_ = std::numeric_limits<float>::quiet_NaN();
        }
        models_.push_back(std::move(*model));
    } else if (const auto* placed = std::get_if<load::Place>(&item)) {
        place(*placed);
    } else {
        applied_.finished = true;
        applied_.error = std::get<load::Finished>(item).error;
    }
}

ModelView::Uploaded ModelView::record_uploads(SDL_GPUCommandBuffer* commands) {
    // Where each item's data starts in the transfer buffer. A texture starts on 512 bytes, where
    // Direct3D 12 copies from without an extra copy of its own, a multiple of every texel and
    // block size as Metal requires.
    std::vector<std::size_t> offsets;
    std::size_t total = 0;
    for (const Copy& copy : copies_) {
        if (std::holds_alternative<load::Texture>(copy.item)) total = (total + 511) / 512 * 512;
        offsets.push_back(total);
        total += load::upload_bytes(copy.item);
    }
    if (total > 0) {
        if (total > 0xFFFFFFFFu) throw std::runtime_error("One frame of uploads is larger than 4 GiB");
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = static_cast<Uint32>(total);
        SDL_GPUTransferBuffer* staging = SDL_CreateGPUTransferBuffer(device_, &info);
        require(staging, "Create staging buffer");
        auto* memory = static_cast<std::byte*>(SDL_MapGPUTransferBuffer(device_, staging, false));
        require(memory, "Map staging buffer");
        for (std::size_t i = 0; i < copies_.size(); ++i) {
            if (const auto* texture = std::get_if<load::Texture>(&copies_[i].item)) std::memcpy(memory + offsets[i], texture->data.data(), texture->data.size());
            if (const auto* buffer = std::get_if<load::Buffer>(&copies_[i].item)) std::memcpy(memory + offsets[i], buffer->data.data(), buffer->data.size());
        }
        SDL_UnmapGPUTransferBuffer(device_, staging);
        SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(commands);
        for (std::size_t i = 0; i < copies_.size(); ++i) {
            std::size_t offset = offsets[i];
            if (const auto* texture = std::get_if<load::Texture>(&copies_[i].item)) {
                for (Uint32 level = 0; level < texture->level_sizes.size(); ++level) {
                    SDL_GPUTextureTransferInfo source{};
                    source.transfer_buffer = staging;
                    source.offset = static_cast<Uint32>(offset);
                    SDL_GPUTextureRegion destination{};
                    destination.texture = textures_[copies_[i].number];
                    destination.mip_level = level;
                    destination.w = std::max<Uint32>(1, texture->width >> level);
                    destination.h = std::max<Uint32>(1, texture->height >> level);
                    destination.d = 1;
                    SDL_UploadToGPUTexture(pass, &source, &destination, false);
                    offset += texture->level_sizes[level];
                }
                ++stats_.textures;
                stats_.texture_bytes += texture->data.size();
            } else if (const auto* buffer = std::get_if<load::Buffer>(&copies_[i].item)) {
                const SDL_GPUTransferBufferLocation source{.transfer_buffer = staging, .offset = static_cast<Uint32>(offset)};
                const SDL_GPUBufferRegion destination{.buffer = buffers_[copies_[i].number], .offset = 0, .size = static_cast<Uint32>(buffer->data.size())};
                SDL_UploadToGPUBuffer(pass, &source, &destination, false);
                ++stats_.buffers;
                stats_.buffer_bytes += buffer->data.size();
            }
        }
        SDL_EndGPUCopyPass(pass);
        // Released now, it lives until the copies recorded from it have run.
        SDL_ReleaseGPUTransferBuffer(device_, staging);
        ++stats_.frames;
        stats_.staging_bytes += total;
        stats_.largest_staging = std::max(stats_.largest_staging, total);
    }
    copies_.clear();
    return std::exchange(applied_, {});
}

void ModelView::clear() {
    for (SDL_GPUTexture* texture : textures_) SDL_ReleaseGPUTexture(device_, texture);
    for (SDL_GPUBuffer* buffer : buffers_) SDL_ReleaseGPUBuffer(device_, buffer);
    textures_.clear();
    buffers_.clear();
    copies_.clear();
    applied_ = {};
    models_.clear();
    posers_.clear();
    posed_buffers_.clear();
    layers_.clear();
    instances_.clear();
    low_ = frame_low_ = {1e30f, 1e30f, 1e30f};
    high_ = frame_high_ = {-1e30f, -1e30f, -1e30f};
    has_ground_ = false;
    posed_seconds_ = std::numeric_limits<float>::quiet_NaN();
    stats_ = {};
}

ModelView::UploadStats ModelView::upload_stats() const {
    UploadStats stats = stats_;
    stats.live_buffers = buffers_.size();
    stats.live_textures = textures_.size();
    return stats;
}

void ModelView::upload_poses(SDL_GPUCommandBuffer* commands, float seconds) {
    Uint32 total = 0;
    for (Poser& poser : posers_) {
        poser.offset = total;
        total += static_cast<Uint32>(models_[poser.model].parts[poser.part].posed.size() * sizeof(scene::Vertex));
    }
    if (total == 0) return;
    if (total > pose_staging_size_) {
        if (pose_staging_) SDL_ReleaseGPUTransferBuffer(device_, pose_staging_);
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = total;
        pose_staging_ = SDL_CreateGPUTransferBuffer(device_, &info);
        require(pose_staging_, "Create pose staging buffer");
        pose_staging_size_ = total;
    }
    // Cycling gives fresh memory and buffers while the GPU may still read the previous frame's.
    auto* memory = static_cast<Uint8*>(SDL_MapGPUTransferBuffer(device_, pose_staging_, true));
    require(memory, "Map pose staging buffer");
    jobs::parallel_for(scheduler_, posers_.size(), [&](std::size_t i) {
        load::Part& part = models_[posers_[i].model].parts[posers_[i].part];
        part.animate(seconds, part.posed);
        std::memcpy(memory + posers_[i].offset, part.posed.data(), part.posed.size() * sizeof(scene::Vertex));
    });
    SDL_UnmapGPUTransferBuffer(device_, pose_staging_);

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    for (const Poser& poser : posers_) {
        const load::Part& part = models_[poser.model].parts[poser.part];
        const SDL_GPUTransferBufferLocation source{.transfer_buffer = pose_staging_, .offset = poser.offset};
        const SDL_GPUBufferRegion destination{.buffer = buffers_[part.vertices], .offset = 0, .size = static_cast<Uint32>(part.posed.size() * sizeof(scene::Vertex))};
        SDL_UploadToGPUBuffer(copy, &source, &destination, true);
    }
    SDL_EndGPUCopyPass(copy);
}

void ModelView::place(const load::Place& place) {
    const load::Model& source = models_.at(place.model);
    if (source.parts.empty()) return;
    instances_.push_back({.model = place.model, .world_from_model = place.world_from_model});
    // The terrain replaces whatever was framed before it, and nothing placed after it widens the frame.
    if (place.ground) {
        frame_low_ = {1e30f, 1e30f, 1e30f};
        frame_high_ = {-1e30f, -1e30f, -1e30f};
    }
    const bool frames = place.ground || !has_ground_;
    has_ground_ = has_ground_ || place.ground;
    for (int corner = 0; corner < 8; ++corner) {
        const scene::Vec3 point = place.world_from_model.transform_point({(corner & 1) ? source.high[0] : source.low[0], (corner & 2) ? source.high[1] : source.low[1],
                                                                          (corner & 4) ? source.high[2] : source.low[2]});
        for (int axis = 0; axis < 3; ++axis) {
            low_[axis] = std::min(low_[axis], point[axis]);
            high_[axis] = std::max(high_[axis], point[axis]);
            if (!frames) continue;
            frame_low_[axis] = std::min(frame_low_[axis], point[axis]);
            frame_high_[axis] = std::max(frame_high_[axis], point[axis]);
        }
    }
}

scene::OrbitCamera ModelView::framing_camera() const {
    scene::OrbitCamera camera;
    if (instances_.empty()) return camera;
    const scene::Vec3 &low = frame_low_, &high = frame_high_;
    const scene::Vec3 size{high[0] - low[0], high[1] - low[1], high[2] - low[2]};
    camera.target = {(low[0] + high[0]) / 2, (low[1] + high[1]) / 2, (low[2] + high[2]) / 2};
    camera.distance = 1.6f * std::sqrt(scene::dot(size, size));
    return camera;
}

void ModelView::upload_sprites(SDL_GPUCommandBuffer* commands, std::span<const std::span<const scene::SpriteVertex>> runs) {
    std::size_t bytes = 0;
    for (const std::span<const scene::SpriteVertex> run : runs) bytes += run.size_bytes();
    const auto size = static_cast<Uint32>(bytes);
    if (size == 0) return;
    if (size > sprite_capacity_) {
        if (sprite_vertices_) SDL_ReleaseGPUBuffer(device_, sprite_vertices_);
        if (sprite_staging_) SDL_ReleaseGPUTransferBuffer(device_, sprite_staging_);
        sprite_capacity_ = std::max(size, 2 * sprite_capacity_);
        SDL_GPUBufferCreateInfo info{};
        info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
        info.size = sprite_capacity_;
        sprite_vertices_ = SDL_CreateGPUBuffer(device_, &info);
        require(sprite_vertices_, "Create sprite buffer");
        SDL_GPUTransferBufferCreateInfo staging{};
        staging.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        staging.size = sprite_capacity_;
        sprite_staging_ = SDL_CreateGPUTransferBuffer(device_, &staging);
        require(sprite_staging_, "Create sprite staging buffer");
    }
    // Cycling gives fresh memory and buffers while the GPU may still read the previous frame's.
    auto* memory = static_cast<std::byte*>(SDL_MapGPUTransferBuffer(device_, sprite_staging_, true));
    require(memory, "Map sprite staging buffer");
    for (const std::span<const scene::SpriteVertex> run : runs) {
        if (run.empty()) continue;
        std::memcpy(memory, run.data(), run.size_bytes());
        memory += run.size_bytes();
    }
    SDL_UnmapGPUTransferBuffer(device_, sprite_staging_);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    const SDL_GPUTransferBufferLocation source{.transfer_buffer = sprite_staging_, .offset = 0};
    const SDL_GPUBufferRegion destination{.buffer = sprite_vertices_, .offset = 0, .size = size};
    SDL_UploadToGPUBuffer(copy, &source, &destination, true);
    SDL_EndGPUCopyPass(copy);
}

void ModelView::draw(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* color, Uint32 width, Uint32 height, const scene::OrbitCamera& camera, float seconds,
                     const scene::LightSwitches& lights) {
    times_ = {};
    Uint64 mark = SDL_GetTicksNS();
    // Adds the time since the last mark to a part.
    const auto lap = [&](Uint64& part) {
        const Uint64 now = SDL_GetTicksNS();
        part += now - mark;
        mark = now;
    };
    if (seconds != posed_seconds_) {
        upload_poses(commands, seconds);
        posed_seconds_ = seconds;
    }
    lap(times_.pose);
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

    drawn_ = {.objects = instances_.size() - (has_ground_ ? 1 : 0)};
    using scene::operator-;  // Vec3 is a std::array, so lookup does not find it in scene.
    const scene::Vec3 eye = camera.eye();
    const scene::ClipPlanes planes = scene::clip_planes(camera, low_, high_);
    const scene::Mat4 clip_from_world =
        scene::perspective(scene::OrbitCamera::vertical_fov_degrees * std::numbers::pi_v<float> / 180, static_cast<float>(width) / static_cast<float>(height),
                           planes.near_plane, planes.far_plane) *
        scene::look_at(eye, camera.target, {0, 0, 1});
    // The camera's axes, which sprites face along.
    const scene::Vec3 forward = scene::normalized(camera.target - eye);
    const scene::Vec3 right = scene::normalized(scene::cross(forward, {0, 0, 1}));
    const scene::Vec3 up = scene::cross(right, forward);
    // Moves a point toward the eye, at most half way.
    const auto toward_eye = [&](scene::Vec3 point, float units) {
        const scene::Vec3 offset = eye - point;
        const float distance = std::sqrt(scene::dot(offset, offset));
        const float step = std::min(units, distance / 2) / distance;
        return scene::Vec3{point[0] + offset[0] * step, point[1] + offset[1] * step, point[2] + offset[2] * step};
    };

    // One draw per surface of each placed part. Blended ones are sorted by the centre of their
    // surface, the smallest unit drawn in one call; their triangles keep the file's order. Each
    // corona and each light's lit polygons are one more draw.
    struct PartDraw {
        const load::Part* part;
        DrawUniforms uniforms;
    };
    struct Draw {
        std::size_t part_draw;  // The sprite draw instead, for a draw without a group.
        const load::Group* group;
    };
    // Particle layers are simulated on the workers first, in the order they are drawn. Each placed
    // layer has its own seed, so that copies of an effect do not move in step.
    std::size_t layer_count = 0;
    for (std::size_t n = 0; n < instances_.size(); ++n) {
        const std::vector<load::Part>& parts = models_[instances_[n].model].parts;
        for (std::size_t p = 0; p < parts.size(); ++p) {
            for (std::size_t i = 0; parts[p].effect && i < parts[p].effect->layers.size(); ++i) {
                if (parts[p].effect_textures[i] == load::none) continue;
                if (layer_count == layers_.size()) layers_.emplace_back();
                ParticleLayer& layer = layers_[layer_count++];
                layer.layer = &parts[p].effect->layers[i];
                layer.world_from_effect = instances_[n].world_from_model * parts[p].model_from_part;
                layer.seed = static_cast<std::uint32_t>((n * 64 + p) * 16 + i);
            }
        }
    }
    lap(times_.list);
    jobs::parallel_for(scheduler_, layer_count, [&](std::size_t i) {
        ParticleLayer& layer = layers_[i];
        std::vector<scene::Particle> particles = scene::particles_at(*layer.layer, layer.world_from_effect, seconds, layer.seed);
        // Far to near, so that nearer smoke covers farther smoke.
        std::ranges::sort(particles, std::greater{}, [&](const scene::Particle& particle) {
            const scene::Vec3 offset = particle.position - eye;
            return scene::dot(offset, offset);
        });
        layer.vertices.clear();
        layer.centre = {};
        for (const scene::Particle& particle : particles) {
            scene::add_billboard(layer.vertices, particle.position, particle.size, particle.angle, right, up, particle.colour, layer.layer->flip_u);
            for (int axis = 0; axis < 3; ++axis) layer.centre[axis] += particle.position[axis] / static_cast<float>(particles.size());
        }
        layer.particles = particles.size();
    });
    // The sprite vertices: every layer's in turn, then those of coronas and lit polygons.
    std::vector<std::span<const scene::SpriteVertex>> sprite_runs;
    std::size_t layer_vertices = 0;
    for (std::size_t i = 0; i < layer_count; ++i) {
        layers_[i].first_vertex = layer_vertices;
        layer_vertices += layers_[i].vertices.size();
        sprite_runs.emplace_back(layers_[i].vertices);
    }
    lap(times_.particles);

    std::vector<PartDraw> part_draws;
    std::vector<Draw> draws;
    std::vector<scene::DrawKey> keys;
    std::vector<scene::SpriteVertex> sprite_vertices;  // Of coronas and lit polygons.
    std::vector<SpriteDraw> sprite_draws;
    const auto add_sprite_draw = [&](std::size_t first, std::size_t count, SDL_GPUTexture* texture, scene::Blend blend, scene::Vec3 centre) {
        sprite_draws.push_back({.first_vertex = static_cast<Uint32>(first), .vertex_count = static_cast<Uint32>(count), .texture = texture, .blend = blend});
        draws.push_back({.part_draw = sprite_draws.size() - 1, .group = nullptr});
        keys.push_back({.blend = blend, .centre = centre});
    };
    std::size_t next_layer = 0;
    for (const Instance& instance : instances_) {
        for (const load::Part& part : models_[instance.model].parts) {
            const scene::Mat4 world_from_part = instance.world_from_model * part.model_from_part;
            for (std::size_t i = 0; part.effect && i < part.effect->layers.size(); ++i) {
                if (part.effect_textures[i] == load::none) continue;
                const ParticleLayer& layer = layers_[next_layer++];
                if (layer.particles == 0) continue;
                ++drawn_.particle_layers;
                drawn_.particles += layer.particles;
                add_sprite_draw(layer.first_vertex, layer.vertices.size(), texture(part.effect_textures[i]),
                                layer.layer->additive ? scene::Blend::additive : scene::Blend::alpha_blend, layer.centre);
            }
            part_draws.push_back({.part = &part, .uniforms = {.clip_from_model = clip_from_world * world_from_part, .world_from_model = world_from_part}});
            for (const load::Group& group : part.groups) {
                draws.push_back({.part_draw = part_draws.size() - 1, .group = &group});
                keys.push_back({.blend = group.material.blend, .centre = world_from_part.transform_point(group.centre)});
            }
            for (const load::Light& light : part.lights) {
                if (!scene::light_on(light.light, lights, seconds)) continue;
                if (light.corona != load::none) {
                    // Drawn half its width nearer the eye, so that the lamp around it does not cut it.
                    const scene::Vec3 centre = toward_eye(world_from_part.transform_point(light.light.position), light.light.corona_size / 2);
                    const std::size_t first = sprite_vertices.size();
                    scene::add_billboard(sprite_vertices, centre, light.light.corona_size, 0, right, up, {1, 1, 1, 1});
                    add_sprite_draw(layer_vertices + first, sprite_vertices.size() - first, textures_[light.corona], scene::Blend::additive, centre);
                    ++drawn_.coronas;
                }
                if (light.light.lit_polygons.empty()) continue;
                const std::size_t first = sprite_vertices.size();
                scene::Vec3 sum{};
                float count = 0;
                for (const content::LitPolygon& polygon : light.light.lit_polygons) {
                    // Lit polygons lie on the model's surface; a unit toward the eye keeps them in front.
                    std::vector<scene::Vec3> points;
                    for (const std::array<float, 3>& point : polygon.points) {
                        points.push_back(toward_eye(world_from_part.transform_point(point), 1));
                        for (int axis = 0; axis < 3; ++axis) sum[axis] += points.back()[axis];
                        ++count;
                    }
                    const auto channel = [&](int shift) { return static_cast<float>((polygon.colour >> shift) & 0xFF) / 255; };
                    scene::add_polygon(sprite_vertices, points, {channel(16), channel(8), channel(0), channel(24)});
                }
                add_sprite_draw(layer_vertices + first, sprite_vertices.size() - first, white_texture_, scene::Blend::additive,
                                {sum[0] / count, sum[1] / count, sum[2] / count});
                ++drawn_.lit;
            }
        }
    }
    lap(times_.list);
    const std::vector<std::uint32_t> order = scene::draw_order(keys, eye);
    lap(times_.order);
    sprite_runs.emplace_back(sprite_vertices);
    upload_sprites(commands, sprite_runs);
    lap(times_.upload);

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
    SDL_GPUGraphicsPipeline* bound_pipeline = nullptr;
    std::size_t bound_part_draw = part_draws.size();
    for (const std::uint32_t index : order) {
        const Draw& draw = draws[index];
        if (!draw.group) {
            const SpriteDraw& sprite = sprite_draws[draw.part_draw];
            SDL_GPUGraphicsPipeline* pipeline = sprite_pipelines_[sprite.blend == scene::Blend::additive];
            if (pipeline != bound_pipeline) {
                SDL_BindGPUGraphicsPipeline(pass, pipeline);
                ++drawn_.pipelines;
                SDL_PushGPUVertexUniformData(commands, 0, &clip_from_world, sizeof clip_from_world);
                const SDL_GPUBufferBinding vertices{.buffer = sprite_vertices_, .offset = 0};
                SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
                bound_pipeline = pipeline;
                bound_part_draw = part_draws.size();
            }
            const SDL_GPUTextureSamplerBinding binding{.texture = sprite.texture, .sampler = clamp_sampler_};
            SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
            SDL_DrawGPUPrimitives(pass, sprite.vertex_count, 1, sprite.first_vertex, 0);
            ++drawn_.sprites;
            continue;
        }
        const scene::Material& material = draw.group->material;
        SDL_GPUGraphicsPipeline* pipeline = pipelines_[static_cast<int>(material.blend)][material.two_sided];
        if (pipeline != bound_pipeline) {
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            ++drawn_.pipelines;
            // The shader's cut-off, padded to the 16 bytes of its constant buffer.
            const float cutoff[4]{material.blend == scene::Blend::alpha_test ? 0.5f : 0.0f};
            SDL_PushGPUFragmentUniformData(commands, 0, cutoff, sizeof cutoff);
            bound_pipeline = pipeline;
            bound_part_draw = part_draws.size();
        }
        if (draw.part_draw != bound_part_draw) {
            const PartDraw& part_draw = part_draws[draw.part_draw];
            SDL_PushGPUVertexUniformData(commands, 0, &part_draw.uniforms, sizeof part_draw.uniforms);
            const SDL_GPUBufferBinding vertices{.buffer = buffers_[part_draw.part->vertices], .offset = 0};
            const SDL_GPUBufferBinding indices{.buffer = buffers_[part_draw.part->indices], .offset = 0};
            SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
            SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            bound_part_draw = draw.part_draw;
        }
        const SDL_GPUTextureSamplerBinding binding{.texture = texture(draw.group->texture), .sampler = draw.group->clamp ? clamp_sampler_ : repeat_sampler_};
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        SDL_DrawGPUIndexedPrimitives(pass, draw.group->index_count, 1, draw.group->first_index, 0, 0);
        ++drawn_.surfaces[static_cast<int>(material.blend)];
    }
    SDL_EndGPURenderPass(pass);
    lap(times_.record);
}
