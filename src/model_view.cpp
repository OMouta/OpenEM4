#include "model_view.hpp"
#include "content/error.hpp"
#include "content/packed.hpp"
#include "scene/animation.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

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
}

ModelView::ModelView(const Gpu& gpu, SDL_GPUTextureFormat color_format) : device_(gpu.device) {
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

    const Uint8 grey[4]{160, 160, 160, 255};
    fallback_texture_ = upload_texture(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, 1, {{grey, 4}});
}

ModelView::~ModelView() {
    SDL_WaitForGPUIdle(device_);
    for (const Model& model : models_) {
        for (const Part& part : model.parts) {
            SDL_ReleaseGPUBuffer(device_, part.vertices);
            SDL_ReleaseGPUBuffer(device_, part.indices);
        }
    }
    for (const auto& [file, texture] : textures_) SDL_ReleaseGPUTexture(device_, texture.texture);
    for (SDL_GPUTexture* texture : terrain_textures_) SDL_ReleaseGPUTexture(device_, texture);
    if (fallback_texture_) SDL_ReleaseGPUTexture(device_, fallback_texture_);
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

std::size_t ModelView::add_model(const content::PrototypeTree& tree, const content::VmoFile* shared, std::string_view animation) {
    Model model;
    const auto add = [&](const content::PrototypeAssets& assets, std::string_view name, const scene::Mat4& model_from_part) {
        scene::Mesh mesh = scene::build_mesh(assets.model);
        Animate animate;
        if (!assets.model.bones.empty()) {
            const content::VmoAnimation* found = scene::find_skeletal_animation(assets.model, assets.animations ? &*assets.animations : nullptr, shared, name);
            if (!found) throw content::Error(assets.model_reference + ": no animation file names its bones");
            const bool repeat = !content::plays_once(assets.prototype, found->name);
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
            const Texture texture = texture_for(assets.textures[group.surface]);
            groups.push_back({.texture = texture.texture,
                              .sampler = repeat_sampler_,
                              .first_index = group.first_index,
                              .index_count = group.index_count,
                              .material = scene::surface_material(assets.model.surfaces[group.surface], texture.alpha, assets.prototype),
                              .centre = scene::group_centre(mesh, group)});
        }
        add_part(model, mesh, model_from_part, std::move(groups), std::move(animate));
    };
    add(tree.root, animation.empty() ? std::string_view(tree.root.default_animation) : animation, scene::Mat4{});
    for (const content::PrototypeChild& child : tree.children) add(child.assets, child.assets.default_animation, scene::placement(child.position, child.rotation));
    models_.push_back(std::move(model));
    return models_.size() - 1;
}

void ModelView::add_terrain(const content::MapTerrain& map) {
    const std::vector<std::byte> file = content::read_file(map.terrain_file);
    if (!SDL_GPUTextureSupportsFormat(device_, SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
        throw content::Error("this GPU cannot sample DXT1 terrain");
    }
    Model model;
    for (std::uint32_t row = 0; row < map.terrain.rows; ++row) {
        for (std::uint32_t column = 0; column < map.terrain.columns; ++column) {
            const scene::Mesh mesh = scene::build_terrain_tile(map.map, map.terrain, column, row);
            SDL_GPUTexture* texture = upload_texture(SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM, content::EftLayout::tile_pixels, content::EftLayout::tile_pixels,
                                                     {{file.data() + map.terrain.tile_offset(column, row), static_cast<Uint32>(content::EftLayout::tile_bytes)}});
            terrain_textures_.push_back(texture);
            add_part(model, mesh, scene::Mat4{},
                     {{.texture = texture, .sampler = clamp_sampler_, .first_index = 0, .index_count = static_cast<Uint32>(mesh.indices.size()), .material = {}, .centre = {}}});
        }
    }
    models_.push_back(std::move(model));
    place(models_.size() - 1, scene::Mat4{});
}

void ModelView::add_part(Model& model, const scene::Mesh& mesh, const scene::Mat4& model_from_part, std::vector<Group> groups, Animate animate) {
    if (mesh.indices.empty()) return;
    for (const scene::Vertex& vertex : mesh.vertices) {
        const scene::Vec3 point = model_from_part.transform_point({vertex.position[0], vertex.position[1], vertex.position[2]});
        for (int axis = 0; axis < 3; ++axis) {
            model.low[axis] = std::min(model.low[axis], point[axis]);
            model.high[axis] = std::max(model.high[axis], point[axis]);
        }
    }
    Part part;
    part.model_from_part = model_from_part;
    part.vertices = upload_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, mesh.vertices.data(), static_cast<Uint32>(mesh.vertices.size() * sizeof(scene::Vertex)));
    part.indices = upload_buffer(SDL_GPU_BUFFERUSAGE_INDEX, mesh.indices.data(), static_cast<Uint32>(mesh.indices.size() * sizeof(std::uint32_t)));
    part.groups = std::move(groups);
    if (animate) {
        part.animate = std::move(animate);
        part.posed = mesh.vertices;
    }
    model.parts.push_back(std::move(part));
}

void ModelView::upload_poses(SDL_GPUCommandBuffer* commands, float seconds) {
    Uint32 total = 0;
    for (const Model& model : models_) {
        for (const Part& part : model.parts) total += static_cast<Uint32>(part.posed.size() * sizeof(scene::Vertex));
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
    Uint32 offset = 0;
    for (Model& model : models_) {
        for (Part& part : model.parts) {
            if (!part.animate) continue;
            part.animate(seconds, part.posed);
            std::memcpy(memory + offset, part.posed.data(), part.posed.size() * sizeof(scene::Vertex));
            offset += static_cast<Uint32>(part.posed.size() * sizeof(scene::Vertex));
        }
    }
    SDL_UnmapGPUTransferBuffer(device_, pose_staging_);

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    offset = 0;
    for (const Model& model : models_) {
        for (const Part& part : model.parts) {
            if (!part.animate) continue;
            const auto size = static_cast<Uint32>(part.posed.size() * sizeof(scene::Vertex));
            const SDL_GPUTransferBufferLocation source{.transfer_buffer = pose_staging_, .offset = offset};
            const SDL_GPUBufferRegion destination{.buffer = part.vertices, .offset = 0, .size = size};
            SDL_UploadToGPUBuffer(copy, &source, &destination, true);
            offset += size;
        }
    }
    SDL_EndGPUCopyPass(copy);
}

void ModelView::place(std::size_t model, const scene::Mat4& world_from_model) {
    const Model& source = models_.at(model);
    if (source.parts.empty()) return;
    instances_.push_back({.model = model, .world_from_model = world_from_model});
    for (int corner = 0; corner < 8; ++corner) {
        const scene::Vec3 point = world_from_model.transform_point({(corner & 1) ? source.high[0] : source.low[0], (corner & 2) ? source.high[1] : source.low[1],
                                                                    (corner & 4) ? source.high[2] : source.low[2]});
        for (int axis = 0; axis < 3; ++axis) {
            low_[axis] = std::min(low_[axis], point[axis]);
            high_[axis] = std::max(high_[axis], point[axis]);
        }
    }
}

scene::OrbitCamera ModelView::framing_camera() const {
    scene::OrbitCamera camera;
    if (instances_.empty()) return camera;
    const scene::Vec3 size{high_[0] - low_[0], high_[1] - low_[1], high_[2] - low_[2]};
    camera.target = {(low_[0] + high_[0]) / 2, (low_[1] + high_[1]) / 2, (low_[2] + high_[2]) / 2};
    camera.distance = 1.6f * std::sqrt(scene::dot(size, size));
    return camera;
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

ModelView::Texture ModelView::texture_for(const content::TextureFile& file) {
    Texture texture{.texture = fallback_texture_, .alpha = {}};
    if (file.file.empty()) return texture;
    const std::string key = file.file.generic_string();
    if (const auto found = textures_.find(key); found != textures_.end()) return found->second;

    try {
        std::vector<std::byte> data = content::read_file(file.file);
        if (content::is_packed(data)) data = content::inflate_packed(data);
        if (data.size() < 4 || std::memcmp(data.data(), "DDS ", 4) != 0) {
            // Mod models also name PNG and BMP images. They get no mip levels.
            const Image image = read_image(data);
            std::vector<std::uint8_t> alpha;
            alpha.reserve(image.pixels.size() / 4);
            for (std::size_t i = 3; i < image.pixels.size(); i += 4) alpha.push_back(image.pixels[i]);
            texture = {.texture = upload_texture(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, image.width, image.height,
                                                 {{image.pixels.data(), static_cast<Uint32>(image.pixels.size())}}),
                       .alpha = scene::measure_alpha(alpha)};
            textures_[key] = texture;
            return texture;
        }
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
        texture = {.texture = upload_texture(format, image.info.width, image.info.height, levels), .alpha = scene::measure_alpha(content::read_dds_alpha(data, image))};
        texture.alpha.one_bit = image.info.four_cc == "DXT1";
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

void ModelView::draw(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* color, Uint32 width, Uint32 height, const scene::OrbitCamera& camera, float seconds) {
    if (seconds != posed_seconds_) {
        upload_poses(commands, seconds);
        posed_seconds_ = seconds;
    }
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

    const scene::Mat4 clip_from_world =
        scene::perspective(scene::OrbitCamera::vertical_fov_degrees * std::numbers::pi_v<float> / 180, static_cast<float>(width) / static_cast<float>(height),
                           camera.distance / 50, camera.distance * 20) *
        scene::look_at(camera.eye(), camera.target, {0, 0, 1});

    // One draw per surface of each placed part. Blended ones are sorted by the centre of their
    // surface, the smallest unit drawn in one call; their triangles keep the file's order.
    struct PartDraw {
        const Part* part;
        DrawUniforms uniforms;
    };
    struct Draw {
        std::size_t part_draw;
        const Group* group;
    };
    std::vector<PartDraw> part_draws;
    std::vector<Draw> draws;
    std::vector<scene::DrawKey> keys;
    for (const Instance& instance : instances_) {
        for (const Part& part : models_[instance.model].parts) {
            const scene::Mat4 world_from_part = instance.world_from_model * part.model_from_part;
            part_draws.push_back({.part = &part, .uniforms = {.clip_from_model = clip_from_world * world_from_part, .world_from_model = world_from_part}});
            for (const Group& group : part.groups) {
                draws.push_back({.part_draw = part_draws.size() - 1, .group = &group});
                keys.push_back({.blend = group.material.blend, .centre = world_from_part.transform_point(group.centre)});
            }
        }
    }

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
    for (const std::uint32_t index : scene::draw_order(keys, camera.eye())) {
        const Draw& draw = draws[index];
        const scene::Material& material = draw.group->material;
        SDL_GPUGraphicsPipeline* pipeline = pipelines_[static_cast<int>(material.blend)][material.two_sided];
        if (pipeline != bound_pipeline) {
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            // The shader's cut-off, padded to the 16 bytes of its constant buffer.
            const float cutoff[4]{material.blend == scene::Blend::alpha_test ? 0.5f : 0.0f};
            SDL_PushGPUFragmentUniformData(commands, 0, cutoff, sizeof cutoff);
            bound_pipeline = pipeline;
            bound_part_draw = part_draws.size();
        }
        if (draw.part_draw != bound_part_draw) {
            const PartDraw& part_draw = part_draws[draw.part_draw];
            SDL_PushGPUVertexUniformData(commands, 0, &part_draw.uniforms, sizeof part_draw.uniforms);
            const SDL_GPUBufferBinding vertices{.buffer = part_draw.part->vertices, .offset = 0};
            const SDL_GPUBufferBinding indices{.buffer = part_draw.part->indices, .offset = 0};
            SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
            SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            bound_part_draw = draw.part_draw;
        }
        const SDL_GPUTextureSamplerBinding binding{.texture = draw.group->texture, .sampler = draw.group->sampler};
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        SDL_DrawGPUIndexedPrimitives(pass, draw.group->index_count, 1, draw.group->first_index, 0, 0);
    }
    SDL_EndGPURenderPass(pass);
}
