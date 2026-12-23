#include "model_view.hpp"
#include "scene/batch.hpp"
#include "scene/visibility.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

ModelView::ModelView(const Gpu& gpu, SDL_GPUTextureFormat color_format, jobs::Scheduler& scheduler) : device_(gpu.device), scheduler_(scheduler) {
    depth_format_ = SDL_GPUTextureSupportsFormat(device_, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)
                        ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT
                        : SDL_GPU_TEXTUREFORMAT_D24_UNORM;

    SDL_GPUShader* vertex = gpu.shader("model", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    SDL_GPUShader* fragment = gpu.shader("model", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
    const SDL_GPUVertexBufferDescription buffers[]{
        {.slot = 0, .pitch = sizeof(scene::Vertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX, .instance_step_rate = 0},
        {.slot = 1, .pitch = sizeof(scene::InstanceData), .input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE, .instance_step_rate = 0},
    };
    std::vector<SDL_GPUVertexAttribute> attributes{
        {.location = 0, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(scene::Vertex, position)},
        {.location = 1, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(scene::Vertex, normal)},
        {.location = 2, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof(scene::Vertex, uv)},
    };
    for (Uint32 column = 0; column < 4; ++column) {
        attributes.push_back({.location = 3 + column, .buffer_slot = 1, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,
                              .offset = static_cast<Uint32>(offsetof(scene::InstanceData, clip_from_model) + column * 4 * sizeof(float))});
    }
    for (Uint32 column = 0; column < 3; ++column) {
        attributes.push_back({.location = 7 + column, .buffer_slot = 1, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
                              .offset = static_cast<Uint32>(offsetof(scene::InstanceData, world_rotation) + column * 3 * sizeof(float))});
    }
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
    desc.vertex_input_state.vertex_buffer_descriptions = buffers;
    desc.vertex_input_state.num_vertex_buffers = 2;
    desc.vertex_input_state.vertex_attributes = attributes.data();
    desc.vertex_input_state.num_vertex_attributes = static_cast<Uint32>(attributes.size());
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
    desc.vertex_input_state.num_vertex_buffers = 1;
    desc.vertex_input_state.vertex_attributes = sprite_attributes;
    desc.vertex_input_state.num_vertex_attributes = 3;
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
    for (const FrameBuffer* frame : {&sprites_, &instance_data_}) {
        if (frame->buffer) SDL_ReleaseGPUBuffer(device_, frame->buffer);
        if (frame->staging) SDL_ReleaseGPUTransferBuffer(device_, frame->staging);
    }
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
    texture_files_.pop_back();
    stats_ = {};
    return texture;
}

std::size_t ModelView::apply(load::Item item) {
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
        texture_files_.push_back(texture->file);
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
        // Each moving vertex buffer is posed by the first part that draws from it, at the next draw
        // that shows one of the parts drawing from it.
        for (std::size_t i = 0; i < model->parts.size(); ++i) {
            load::Part& part = model->parts[i];
            if (!part.animate) continue;
            if (part.vertices >= poser_of_buffer_.size()) poser_of_buffer_.resize(part.vertices + 1, load::none);
            if (poser_of_buffer_[part.vertices] != load::none) {
                part.animate = nullptr;
                part.posed = {};
                continue;
            }
            poser_of_buffer_[part.vertices] = posers_.size();
            posers_.push_back({.model = models_.size(), .part = i, .offset = 0, .seconds = std::numeric_limits<float>::quiet_NaN()});
        }
        models_.push_back(std::move(*model));
    } else if (const auto* placed = std::get_if<load::Place>(&item)) {
        return place(*placed);
    } else {
        applied_.finished = true;
        applied_.error = std::get<load::Finished>(item).error;
    }
    return load::none;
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

void ModelView::replace_texture(const std::filesystem::path& file, SDL_GPUTexture* with) {
    // References differ in their letters' case, and so do the paths found from them.
    const auto spelled = [](const std::filesystem::path& path) {
        std::string text = path.generic_string();
        std::ranges::transform(text, text.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; });
        return text;
    };
    const std::string wanted = spelled(file);
    for (std::size_t i = 0; i < texture_files_.size(); ++i) {
        if (texture_files_[i].empty() || spelled(texture_files_[i]) != wanted) continue;
        if (with) replaced_[i] = with;
        else replaced_.erase(i);
    }
}

void ModelView::clear() {
    for (SDL_GPUTexture* texture : textures_) SDL_ReleaseGPUTexture(device_, texture);
    for (SDL_GPUBuffer* buffer : buffers_) SDL_ReleaseGPUBuffer(device_, buffer);
    textures_.clear();
    texture_files_.clear();
    replaced_.clear();
    buffers_.clear();
    copies_.clear();
    applied_ = {};
    models_.clear();
    for (const Figure& figure : figures_) SDL_ReleaseGPUBuffer(device_, figure.buffer);
    figures_.clear();
    posers_.clear();
    poser_of_buffer_.clear();
    instances_.clear();
    placed_parts_.clear();
    placed_layers_.clear();
    placed_lights_.clear();
    surface_keys_.clear();
    surface_parts_.clear();
    blended_surfaces_.clear();
    batches_.clear();
    layers_.clear();
    low_ = frame_low_ = {1e30f, 1e30f, 1e30f};
    high_ = frame_high_ = {-1e30f, -1e30f, -1e30f};
    ground_ = load::none;
    stats_ = {};
}

ModelView::UploadStats ModelView::upload_stats() const {
    UploadStats stats = stats_;
    stats.live_buffers = buffers_.size() + figures_.size();
    stats.live_textures = textures_.size();
    return stats;
}

void ModelView::upload_poses(SDL_GPUCommandBuffer* commands, float seconds) {
    // Time stands still while the game is paused.
    const float elapsed = std::max(seconds - figures_at_, 0.0f);
    figures_at_ = seconds;
    due_posers_.clear();
    Uint32 total = 0;
    std::vector<Figure*> figures;
    for (Figure& figure : figures_) {
        if (elapsed > 0 && figure.playing) {
            figure.player.advance(elapsed);
            figure.posed = false;
        }
        if (!figure.wanted || figure.posed) continue;
        figures.push_back(&figure);
        figure.offset = total;
        total += static_cast<Uint32>(figure.vertices.size() * sizeof(scene::Vertex));
    }
    for (std::size_t i = 0; i < posers_.size(); ++i) {
        if (!poser_wanted_[i] || posers_[i].seconds == seconds) continue;
        due_posers_.push_back(i);
        posers_[i].offset = total;
        total += static_cast<Uint32>(models_[posers_[i].model].parts[posers_[i].part].posed.size() * sizeof(scene::Vertex));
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
    jobs::parallel_for(scheduler_, due_posers_.size(), [&](std::size_t i) {
        const Poser& poser = posers_[due_posers_[i]];
        load::Part& part = models_[poser.model].parts[poser.part];
        part.animate(seconds, part.posed);
        std::memcpy(memory + poser.offset, part.posed.data(), part.posed.size() * sizeof(scene::Vertex));
    });
    jobs::parallel_for(scheduler_, figures.size(), [&](std::size_t i) {
        Figure& figure = *figures[i];
        if (figure.playing) {
            figure.bones = figure.player.pose(figure.rig->assets->model);
            scene::skin(figure.vertices, figure.rig->weights, figure.bones);
        }
        figure.shape = {};
        for (const scene::Vertex& vertex : figure.vertices) figure.shape.add({vertex.position[0], vertex.position[1], vertex.position[2]});
        std::memcpy(memory + figure.offset, figure.vertices.data(), figure.vertices.size() * sizeof(scene::Vertex));
    });
    SDL_UnmapGPUTransferBuffer(device_, pose_staging_);

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    for (const std::size_t i : due_posers_) {
        posers_[i].seconds = seconds;
        const load::Part& part = models_[posers_[i].model].parts[posers_[i].part];
        const SDL_GPUTransferBufferLocation source{.transfer_buffer = pose_staging_, .offset = posers_[i].offset};
        const SDL_GPUBufferRegion destination{.buffer = buffers_[part.vertices], .offset = 0, .size = static_cast<Uint32>(part.posed.size() * sizeof(scene::Vertex))};
        SDL_UploadToGPUBuffer(copy, &source, &destination, true);
    }
    for (Figure* figure : figures) {
        figure->posed = true;
        const SDL_GPUTransferBufferLocation source{.transfer_buffer = pose_staging_, .offset = figure->offset};
        const SDL_GPUBufferRegion destination{.buffer = figure->buffer, .offset = 0, .size = static_cast<Uint32>(figure->vertices.size() * sizeof(scene::Vertex))};
        SDL_UploadToGPUBuffer(copy, &source, &destination, true);
    }
    SDL_EndGPUCopyPass(copy);
}

std::size_t ModelView::place(const load::Place& place) {
    const load::Model& source = models_.at(place.model);
    if (source.parts.empty()) return load::none;
    const std::size_t instance = instances_.size();
    instances_.push_back({.model = place.model,
                          .world_from_model = place.world_from_model,
                          .parts = {placed_parts_.size(), 0},
                          .layers = {placed_layers_.size(), 0},
                          .lights = {placed_lights_.size(), 0},
                          .blended = {blended_surfaces_.size(), 0}});
    for (std::size_t p = 0; p < source.parts.size(); ++p) {
        const load::Part& part = source.parts[p];
        const scene::Mat4 world_from_part = place.world_from_model * part.model_from_part;
        std::size_t vertices = part.vertices;
        if (place.alone && part.rig) {
            vertices = first_figure + figures_.size();
            Figure figure{.rig = part.rig, .vertices = part.rig->vertices, .shape = part.shape, .reach = part.bounds};
            SDL_GPUBufferCreateInfo info{};
            info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
            info.size = static_cast<Uint32>(figure.vertices.size() * sizeof(scene::Vertex));
            figure.buffer = SDL_CreateGPUBuffer(device_, &info);
            require(figure.buffer, "Create figure buffer");
            figures_.push_back(std::move(figure));
        }
        placed_parts_.push_back({.instance = instance, .model = place.model, .part = p, .vertices = vertices, .world_from_part = world_from_part,
                                 .bounds = scene::transformed(part.bounds, world_from_part)});
        const std::size_t placed = placed_parts_.size() - 1;
        // A part without a box is never in view, so its surfaces never draw.
        for (std::size_t g = 0; !placed_parts_[placed].bounds.empty() && g < part.groups.size(); ++g) {
            const load::Group& group = part.groups[g];
            if (group.material.blend == scene::Blend::alpha_blend) {
                blended_surfaces_.push_back({.placed_part = placed, .group = g, .centre = world_from_part.transform_point(group.centre)});
                continue;
            }
            surface_keys_.push_back({.blend = group.material.blend,
                                     .two_sided = group.material.two_sided,
                                     .texture = group.texture,
                                     .clamp = group.clamp,
                                     .vertices = vertices,
                                     .indices = part.indices,
                                     .first_index = group.first_index,
                                     .index_count = group.index_count});
            surface_parts_.push_back(placed);
            batches_.add(surface_keys_.back(), placed_parts_[placed].bounds);
        }
        for (std::size_t i = 0; part.effect && i < part.effect->layers.size(); ++i) {
            if (part.effect_textures[i] == load::none) continue;
            // Each placed layer has its own seed, so that copies of an effect do not move in step.
            placed_layers_.push_back({.placed_part = placed_parts_.size() - 1, .layer = i, .seed = static_cast<std::uint32_t>((instance * 64 + p) * 16 + i),
                                      .bounds = scene::effect_layer_bounds(part.effect->layers[i], world_from_part)});
        }
        for (std::size_t i = 0; i < part.lights.size(); ++i) {
            placed_lights_.push_back({.placed_part = placed_parts_.size() - 1, .light = i, .bounds = scene::light_bounds(part.lights[i].light, world_from_part)});
        }
    }
    Instance& placed = instances_.back();
    placed.parts.end = placed_parts_.size();
    placed.layers.end = placed_layers_.size();
    placed.lights.end = placed_lights_.size();
    placed.blended.end = blended_surfaces_.size();
    // The terrain replaces whatever was framed before it, and nothing placed after it widens the frame.
    if (place.ground) {
        frame_low_ = {1e30f, 1e30f, 1e30f};
        frame_high_ = {-1e30f, -1e30f, -1e30f};
    }
    const bool frames = place.ground || ground_ == load::none;
    if (place.ground) ground_ = instance;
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
    return instance;
}

void ModelView::pose(std::size_t instance, const scene::Mat4& world_from_model, bool shown) {
    Instance& placed = instances_.at(instance);
    placed.hidden = !shown;
    placed.world_from_model = world_from_model;
    const load::Model& model = models_[placed.model];
    for (std::size_t i = placed.parts.first; i < placed.parts.end; ++i) {
        PlacedPart& part = placed_parts_[i];
        part.world_from_part = world_from_model * model.parts[part.part].model_from_part * part.turn;
        part.bounds = reach(part);
    }
    for (std::size_t i = placed.layers.first; i < placed.layers.end; ++i) {
        PlacedLayer& layer = placed_layers_[i];
        const PlacedPart& part = placed_parts_[layer.placed_part];
        layer.bounds = scene::effect_layer_bounds(model.parts[part.part].effect->layers[layer.layer], part.world_from_part);
    }
    for (std::size_t i = placed.lights.first; i < placed.lights.end; ++i) {
        PlacedLight& light = placed_lights_[i];
        const PlacedPart& part = placed_parts_[light.placed_part];
        light.bounds = scene::light_bounds(model.parts[part.part].lights[light.light].light, part.world_from_part);
    }
    for (std::size_t i = placed.blended.first; i < placed.blended.end; ++i) {
        BlendedSurface& surface = blended_surfaces_[i];
        const PlacedPart& part = placed_parts_[surface.placed_part];
        surface.centre = part.world_from_part.transform_point(model.parts[part.part].groups[surface.group].centre);
    }
}

void ModelView::pose_part(std::size_t instance, std::size_t part, const scene::Mat4& turn, bool shown) {
    const Instance& placed = instances_.at(instance);
    PlacedPart& changed = placed_parts_.at(placed.parts.first + part);
    if (changed.hidden == !shown && changed.turn.m == turn.m) return;
    changed.hidden = !shown;
    changed.turn = turn;
    pose(instance, scene::Mat4(placed.world_from_model), !placed.hidden);
}

std::optional<scene::Mat4> ModelView::bone(std::size_t instance, std::string_view name) const {
    const Instance& placed = instances_.at(instance);
    for (std::size_t i = placed.parts.first; i < placed.parts.end; ++i) {
        const PlacedPart& part = placed_parts_[i];
        if (part.vertices < first_figure) continue;
        const Figure& figure = figures_[part.vertices - first_figure];
        const std::vector<content::V3oBone>& bones = figure.rig->assets->model.bones;
        for (std::size_t b = 0; b < figure.bones.size(); ++b) {
            if (bones[b].name == name) return models_[part.model].parts[part.part].model_from_part * figure.bones[b];
        }
    }
    return std::nullopt;
}

scene::Box ModelView::shape(const PlacedPart& part) const {
    return scene::transformed(part.vertices < first_figure ? models_[part.model].parts[part.part].shape : figures_[part.vertices - first_figure].shape, part.world_from_part);
}

scene::Box ModelView::reach(const PlacedPart& part) const {
    return scene::transformed(part.vertices < first_figure ? models_[part.model].parts[part.part].bounds : figures_[part.vertices - first_figure].reach, part.world_from_part);
}

void ModelView::play(std::size_t instance, std::span<const std::string_view> names, float speed, std::int64_t take, bool settled) {
    const Instance& placed = instances_.at(instance);
    for (std::size_t i = placed.parts.first; i < placed.parts.end; ++i) {
        PlacedPart& part = placed_parts_[i];
        if (part.vertices < first_figure) continue;
        Figure& figure = figures_[part.vertices - first_figure];
        figure.player.speed = speed;
        if (figure.playing && std::ranges::equal(figure.asked, names) && (!figure.once || take == figure.take)) continue;
        figure.asked.assign(names.begin(), names.end());
        const load::Rig& rig = *figure.rig;
        const content::V3oModel& model = rig.assets->model;
        const content::VmoAnimation* found = nullptr;
        for (std::size_t name = 0; !found && name < names.size(); ++name) found = scene::named_animation(model, rig.own_file(), rig.shared_file(), names[name]);
        if (!found) found = scene::find_skeletal_animation(model, rig.own_file(), rig.shared_file(), rig.assets->default_animation);
        if (!found) continue;
        if (found == figure.playing && (!figure.once || take == figure.take)) continue;
        const bool shared = rig.shared && found >= rig.shared->file.animations.data() && found < rig.shared->file.animations.data() + rig.shared->file.animations.size();
        figure.once = shared ? std::ranges::contains(rig.shared->once, found->name) : content::plays_once(rig.assets->prototype, found->name);
        float start = 0;
        if (!figure.playing && (settled || !figure.once)) {
            for (const std::uint32_t time : found->times) start += static_cast<float>(time) / 1000;
            if (!figure.once) start *= static_cast<float>(instance % 97) / 97;
        }
        figure.player.play(model, *found, !figure.once, start);
        figure.playing = found;
        figure.take = take;
        figure.posed = false;
        figure.reach = models_[part.model].parts[part.part].shape;
        figure.reach.merge(scene::skeletal_bounds(model, rig.weights, *found));
        part.bounds = reach(part);
    }
}

scene::Box ModelView::bounds(std::size_t instance) const {
    scene::Box box;
    const Instance& placed = instances_.at(instance);
    for (std::size_t i = placed.parts.first; i < placed.parts.end; ++i) box.merge(shape(placed_parts_[i]));
    return box;
}

scene::Box ModelView::model_bounds(std::size_t instance) const {
    scene::Box box;
    for (const load::Part& part : models_[instances_.at(instance).model].parts) box.merge(scene::transformed(part.shape, part.model_from_part));
    return box;
}

std::vector<std::size_t> ModelView::pick(const scene::Ray& ray) const {
    std::vector<std::pair<float, std::size_t>> hits;  // Where the ray enters each part, and its instance.
    for (const PlacedPart& part : placed_parts_) {
        if (part.instance == ground_ || hidden(part)) continue;
        if (const std::optional<float> entered = scene::enters(ray, shape(part))) hits.emplace_back(*entered, part.instance);
    }
    std::ranges::sort(hits);
    std::vector<std::size_t> picked;
    for (const auto& [entered, instance] : hits) {
        if (std::ranges::find(picked, instance) == picked.end()) picked.push_back(instance);
    }
    return picked;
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

std::byte* ModelView::map(FrameBuffer& frame, Uint32 size) {
    if (size > frame.capacity) {
        if (frame.buffer) SDL_ReleaseGPUBuffer(device_, frame.buffer);
        if (frame.staging) SDL_ReleaseGPUTransferBuffer(device_, frame.staging);
        frame.capacity = std::max(size, 2 * frame.capacity);
        SDL_GPUBufferCreateInfo info{};
        info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
        info.size = frame.capacity;
        frame.buffer = SDL_CreateGPUBuffer(device_, &info);
        require(frame.buffer, "Create frame buffer");
        SDL_GPUTransferBufferCreateInfo staging{};
        staging.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        staging.size = frame.capacity;
        frame.staging = SDL_CreateGPUTransferBuffer(device_, &staging);
        require(frame.staging, "Create frame staging buffer");
    }
    // Cycling gives fresh memory and buffers while the GPU may still read the previous frame's.
    auto* memory = static_cast<std::byte*>(SDL_MapGPUTransferBuffer(device_, frame.staging, true));
    require(memory, "Map frame staging buffer");
    return memory;
}

void ModelView::upload(SDL_GPUCommandBuffer* commands, const FrameBuffer& frame, Uint32 size) {
    SDL_UnmapGPUTransferBuffer(device_, frame.staging);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    const SDL_GPUTransferBufferLocation source{.transfer_buffer = frame.staging, .offset = 0};
    const SDL_GPUBufferRegion destination{.buffer = frame.buffer, .offset = 0, .size = size};
    SDL_UploadToGPUBuffer(copy, &source, &destination, true);
    SDL_EndGPUCopyPass(copy);
}

void ModelView::upload_sprites(SDL_GPUCommandBuffer* commands, std::span<const std::span<const scene::SpriteVertex>> runs) {
    std::size_t bytes = 0;
    for (const std::span<const scene::SpriteVertex> run : runs) bytes += run.size_bytes();
    const auto size = static_cast<Uint32>(bytes);
    if (size == 0) return;
    std::byte* memory = map(sprites_, size);
    for (const std::span<const scene::SpriteVertex> run : runs) {
        if (run.empty()) continue;
        std::memcpy(memory, run.data(), run.size_bytes());
        memory += run.size_bytes();
    }
    upload(commands, sprites_, size);
}

void ModelView::draw(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* color, Uint32 width, Uint32 height, const scene::OrbitCamera& camera, float seconds,
                     const scene::LightSwitches& lights, std::span<const Decal> decals) {
    times_ = {};
    Uint64 mark = SDL_GetTicksNS();
    // Adds the time since the last mark to a part.
    const auto lap = [&](Uint64& part) {
        const Uint64 now = SDL_GetTicksNS();
        part += now - mark;
        mark = now;
    };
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

    drawn_ = {.objects = instances_.size() - (ground_ == load::none ? 0 : 1)};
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

    // What is in view. Moving vertex buffers are posed only for a part in view that draws them.
    const scene::Frustum view = scene::frustum(clip_from_world);
    part_visible_.assign(placed_parts_.size(), 0);
    poser_wanted_.assign(posers_.size(), 0);
    for (Figure& figure : figures_) figure.wanted = false;
    std::vector<char> object_in_view(instances_.size());
    float farthest_squared = 0;  // From the eye to a corner of a part in view.
    for (std::size_t i = 0; i < placed_parts_.size(); ++i) {
        const PlacedPart& placed = placed_parts_[i];
        if (placed.bounds.empty() || hidden(placed)) continue;
        if (scene::outside(view, placed.bounds)) {
            ++drawn_.culled_parts;
            continue;
        }
        part_visible_[i] = object_in_view[placed.instance] = 1;
        for (int corner = 0; corner < 8; ++corner) {
            const scene::Vec3 point{(corner & 1) ? placed.bounds.high[0] : placed.bounds.low[0], (corner & 2) ? placed.bounds.high[1] : placed.bounds.low[1],
                                    (corner & 4) ? placed.bounds.high[2] : placed.bounds.low[2]};
            const scene::Vec3 offset = point - eye;
            farthest_squared = std::max(farthest_squared, scene::dot(offset, offset));
        }
        if (placed.vertices >= first_figure) figures_[placed.vertices - first_figure].wanted = true;
        else if (placed.vertices < poser_of_buffer_.size() && poser_of_buffer_[placed.vertices] != load::none) poser_wanted_[poser_of_buffer_[placed.vertices]] = 1;
    }
    std::size_t layer_count = 0;
    for (std::size_t i = 0; i < placed_layers_.size(); ++i) {
        if (hidden(placed_parts_[placed_layers_[i].placed_part])) continue;
        if (scene::outside(view, placed_layers_[i].bounds)) {
            ++drawn_.culled_layers;
            continue;
        }
        object_in_view[placed_parts_[placed_layers_[i].placed_part].instance] = 1;
        if (layer_count == layers_.size()) layers_.emplace_back();
        layers_[layer_count++].placed = i;
    }
    light_visible_.assign(placed_lights_.size(), 0);
    for (std::size_t i = 0; i < placed_lights_.size(); ++i) {
        const PlacedPart& placed = placed_parts_[placed_lights_[i].placed_part];
        if (hidden(placed)) continue;
        const scene::LightSwitches switches{.night = lights.night, .types = lights.types | instances_[placed.instance].switched};
        if (!scene::light_on(models_[placed.model].parts[placed.part].lights[placed_lights_[i].light].light, switches, seconds)) continue;
        if (scene::outside(view, placed_lights_[i].bounds)) {
            ++drawn_.culled_lights;
            continue;
        }
        light_visible_[i] = object_in_view[placed.instance] = 1;
    }
    for (std::size_t i = 0; i < instances_.size(); ++i) {
        if (i != ground_ && object_in_view[i]) ++drawn_.objects_in_view;
    }
    lap(times_.cull);
    upload_poses(commands, seconds);
    lap(times_.pose);

    // Particle layers in view are simulated on the workers first, in the order they are drawn.
    jobs::parallel_for(scheduler_, layer_count, [&](std::size_t i) {
        ParticleLayer& layer = layers_[i];
        const PlacedLayer& placed = placed_layers_[layer.placed];
        const PlacedPart& part = placed_parts_[placed.placed_part];
        const content::EffectLayer& effect = models_[part.model].parts[part.part].effect->layers[placed.layer];
        std::vector<scene::Particle> particles = scene::particles_at(effect, part.world_from_part, seconds, placed.seed);
        // Far to near, so that nearer smoke covers farther smoke.
        std::ranges::sort(particles, std::greater{}, [&](const scene::Particle& particle) {
            const scene::Vec3 offset = particle.position - eye;
            return scene::dot(offset, offset);
        });
        layer.vertices.clear();
        layer.centre = {};
        for (const scene::Particle& particle : particles) {
            scene::add_billboard(layer.vertices, particle.position, particle.size, particle.angle, right, up, particle.colour, effect.flip_u);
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

    // Opaque and cut-out surfaces of parts in view draw first, batched by pipeline, texture and
    // mesh, each batch as one instanced call with its parts in the order placed. Blended surfaces
    // follow with particle layers, coronas and lit polygons, from far to near by their centres: a
    // blended surface is the smallest unit drawn in one call, and its triangles keep the file's order.
    struct Blended {
        std::size_t draw;  // Instance data for a surface; the sprite draw for a draw without a group.
        const load::Group* group;
        std::size_t vertices, indices;
    };
    std::vector<Blended> blended;
    std::vector<scene::DrawKey> blended_keys;
    std::vector<std::size_t> blended_parts;  // The placed part of each blended surface.
    std::vector<scene::SpriteVertex> sprite_vertices;  // Of coronas and lit polygons.
    std::vector<SpriteDraw> sprite_draws;
    const auto add_sprite_draw = [&](std::size_t first, std::size_t count, SDL_GPUTexture* texture, scene::Blend blend, scene::Vec3 centre) {
        sprite_draws.push_back({.first_vertex = static_cast<Uint32>(first), .vertex_count = static_cast<Uint32>(count), .texture = texture, .blend = blend});
        blended.push_back({.draw = sprite_draws.size() - 1, .group = nullptr, .vertices = 0, .indices = 0});
        blended_keys.push_back({.blend = blend, .centre = centre});
    };
    std::size_t next_layer = 0, next_blended = 0, next_light = 0;
    for (std::size_t n = 0; n < placed_parts_.size(); ++n) {
        const PlacedPart& placed = placed_parts_[n];
        const load::Part& part = models_[placed.model].parts[placed.part];
        const scene::Mat4& world_from_part = placed.world_from_part;
        for (; next_layer < layer_count && placed_layers_[layers_[next_layer].placed].placed_part == n; ++next_layer) {
            const ParticleLayer& layer = layers_[next_layer];
            if (layer.particles == 0) continue;
            ++drawn_.particle_layers;
            drawn_.particles += layer.particles;
            const std::size_t i = placed_layers_[layer.placed].layer;
            add_sprite_draw(layer.first_vertex, layer.vertices.size(), texture(part.effect_textures[i]),
                            part.effect->layers[i].additive ? scene::Blend::additive : scene::Blend::alpha_blend, layer.centre);
        }
        for (; next_blended < blended_surfaces_.size() && blended_surfaces_[next_blended].placed_part == n; ++next_blended) {
            if (!part_visible_[n]) continue;
            const BlendedSurface& surface = blended_surfaces_[next_blended];
            blended.push_back({.draw = blended_parts.size(), .group = &part.groups[surface.group], .vertices = placed.vertices, .indices = part.indices});
            blended_keys.push_back({.blend = scene::Blend::alpha_blend, .centre = surface.centre});
            blended_parts.push_back(n);
        }
        for (; next_light < placed_lights_.size() && placed_lights_[next_light].placed_part == n; ++next_light) {
            if (!light_visible_[next_light]) continue;
            const load::Light& light = part.lights[placed_lights_[next_light].light];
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
    for (const Decal& decal : decals) {
        const std::size_t first = sprite_vertices.size();
        sprite_vertices.insert(sprite_vertices.end(), decal.vertices.begin(), decal.vertices.end());
        add_sprite_draw(layer_vertices + first, decal.vertices.size(), decal.texture, scene::Blend::alpha_blend, decal.centre);
    }
    lap(times_.list);
    // Instanced draws of opaque and cut-out surfaces: batches, unless a depth step spans their reach
    // at the farthest surface in view, then runs of one key in the order placed.
    struct Run {
        scene::SurfaceKey key;
        Uint32 first, count;  // Of the instance data.
    };
    std::vector<Run> runs;
    std::vector<std::size_t> run_parts;  // The placed part of each instance.
    drawn_.placed_order = !(scene::depth_step(planes, std::sqrt(farthest_squared)) < batches_.reach());
    if (!drawn_.placed_order) {
        for (const std::uint32_t number : batches_.order()) {
            const scene::SurfaceBatches::Batch& batch = batches_.batches()[number];
            const auto first = static_cast<Uint32>(run_parts.size());
            for (const std::uint32_t surface : batch.surfaces) {
                if (part_visible_[surface_parts_[surface]]) run_parts.push_back(surface_parts_[surface]);
            }
            if (run_parts.size() > first) runs.push_back({.key = batch.key, .first = first, .count = static_cast<Uint32>(run_parts.size() - first)});
        }
    } else {
        for (std::size_t i = 0; i < surface_keys_.size(); ++i) {
            if (!part_visible_[surface_parts_[i]]) continue;
            if (runs.empty() || runs.back().key != surface_keys_[i]) runs.push_back({.key = surface_keys_[i], .first = static_cast<Uint32>(run_parts.size()), .count = 0});
            ++runs.back().count;
            run_parts.push_back(surface_parts_[i]);
        }
    }
    const std::vector<std::uint32_t> order = scene::draw_order(blended_keys, eye);
    lap(times_.order);
    // The instance data: each batch's surfaces in turn, then each blended surface's.
    const std::size_t instances = run_parts.size() + blended_parts.size();
    if (instances > 0) {
        const auto size = static_cast<Uint32>(instances * sizeof(scene::InstanceData));
        auto* data = reinterpret_cast<scene::InstanceData*>(map(instance_data_, size));
        for (std::size_t i = 0; i < run_parts.size(); ++i) data[i] = scene::instance_data(clip_from_world, placed_parts_[run_parts[i]].world_from_part);
        for (std::size_t i = 0; i < blended_parts.size(); ++i) {
            data[run_parts.size() + i] = scene::instance_data(clip_from_world, placed_parts_[blended_parts[i]].world_from_part);
        }
        upload(commands, instance_data_, size);
    }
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
    // What is bound, so that only changes are recorded. A pipeline change forgets the rest.
    SDL_GPUGraphicsPipeline* bound_pipeline = nullptr;
    std::size_t bound_vertices = load::none, bound_indices = load::none;
    SDL_GPUTextureSamplerBinding bound_texture{};
    const auto bind_pipeline = [&](SDL_GPUGraphicsPipeline* pipeline) {
        if (pipeline == bound_pipeline) return false;
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        ++drawn_.pipelines;
        bound_pipeline = pipeline;
        bound_vertices = bound_indices = load::none;
        bound_texture = {};
        return true;
    };
    const auto bind_texture = [&](SDL_GPUTexture* texture, SDL_GPUSampler* sampler) {
        if (texture == bound_texture.texture && sampler == bound_texture.sampler) return;
        bound_texture = {.texture = texture, .sampler = sampler};
        SDL_BindGPUFragmentSamplers(pass, 0, &bound_texture, 1);
    };
    const auto bind_surface = [&](const scene::Material& material, std::size_t vertices, std::size_t indices, std::size_t texture_number, bool clamp) {
        if (bind_pipeline(pipelines_[static_cast<int>(material.blend)][material.two_sided])) {
            // The shader's cut-off, padded to the 16 bytes of its constant buffer.
            const float cutoff[4]{material.blend == scene::Blend::alpha_test ? 0.5f : 0.0f};
            SDL_PushGPUFragmentUniformData(commands, 0, cutoff, sizeof cutoff);
        }
        if (vertices != bound_vertices) {
            const SDL_GPUBufferBinding bindings[]{{.buffer = vertex_buffer(vertices), .offset = 0}, {.buffer = instance_data_.buffer, .offset = 0}};
            SDL_BindGPUVertexBuffers(pass, 0, bindings, 2);
            bound_vertices = vertices;
        }
        if (indices != bound_indices) {
            const SDL_GPUBufferBinding binding{.buffer = buffers_[indices], .offset = 0};
            SDL_BindGPUIndexBuffer(pass, &binding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            bound_indices = indices;
        }
        bind_texture(texture(texture_number), clamp ? clamp_sampler_ : repeat_sampler_);
    };
    for (const Run& run : runs) {
        const scene::SurfaceKey& key = run.key;
        bind_surface({.blend = key.blend, .two_sided = key.two_sided}, key.vertices, key.indices, key.texture, key.clamp);
        SDL_DrawGPUIndexedPrimitives(pass, key.index_count, run.count, key.first_index, 0, run.first);
        ++drawn_.calls[static_cast<int>(key.blend)];
        drawn_.surfaces[static_cast<int>(key.blend)] += run.count;
    }
    for (const std::uint32_t index : order) {
        const Blended& draw = blended[index];
        if (!draw.group) {
            const SpriteDraw& sprite = sprite_draws[draw.draw];
            if (bind_pipeline(sprite_pipelines_[sprite.blend == scene::Blend::additive])) {
                SDL_PushGPUVertexUniformData(commands, 0, &clip_from_world, sizeof clip_from_world);
                const SDL_GPUBufferBinding vertices{.buffer = sprites_.buffer, .offset = 0};
                SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
            }
            bind_texture(sprite.texture, clamp_sampler_);
            SDL_DrawGPUPrimitives(pass, sprite.vertex_count, 1, sprite.first_vertex, 0);
            ++drawn_.sprites;
            continue;
        }
        bind_surface(draw.group->material, draw.vertices, draw.indices, draw.group->texture, draw.group->clamp);
        SDL_DrawGPUIndexedPrimitives(pass, draw.group->index_count, 1, draw.group->first_index, 0, static_cast<Uint32>(run_parts.size() + draw.draw));
        ++drawn_.calls[static_cast<int>(scene::Blend::alpha_blend)];
        ++drawn_.surfaces[static_cast<int>(scene::Blend::alpha_blend)];
    }
    SDL_EndGPURenderPass(pass);
    lap(times_.record);
}
