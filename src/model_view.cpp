#include "model_view.hpp"
#include "content/error.hpp"
#include "content/packed.hpp"
#include "content/tga.hpp"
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
    fallback_texture_ = upload_texture(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, 1, {{grey, 4}});
    white_texture_ = upload_texture(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, 1, {{white, 4}});
}

ModelView::~ModelView() {
    SDL_WaitForGPUIdle(device_);
    for (SDL_GPUBuffer* buffer : buffers_) SDL_ReleaseGPUBuffer(device_, buffer);
    for (const auto& [file, texture] : textures_) SDL_ReleaseGPUTexture(device_, texture.texture);
    for (SDL_GPUTexture* texture : terrain_textures_) SDL_ReleaseGPUTexture(device_, texture);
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

std::size_t ModelView::add_model(const content::PrototypeTree& tree, const content::VmoFile* shared, std::string_view animation) {
    Model model;
    const auto add = [&](const content::PrototypeAssets& assets, std::string_view name, const scene::Mat4& model_from_part) {
        if (assets.effect) {
            Part part;
            part.model_from_part = model_from_part;
            part.effect = assets.effect;
            for (std::size_t i = 0; i < assets.effect->layers.size(); ++i) {
                const content::EffectLayer& layer = assets.effect->layers[i];
                part.effect_textures.push_back(assets.effect_textures[i].file.empty() ? nullptr : texture_for(assets.effect_textures[i]).texture);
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
        // Parts that do not move share their vertices with every part drawn from the same file in
        // the same pose.
        std::string pose = assets.model_file.generic_string();
        if (!assets.model.bones.empty()) {
            const content::VmoAnimation* found = scene::find_skeletal_animation(assets.model, assets.animations ? &*assets.animations : nullptr, shared, name);
            if (!found) throw content::Error(assets.model_reference + ": no animation file names its bones");
            const bool repeat = !content::plays_once(assets.prototype, found->name);
            pose += '|' + found->name;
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
        std::vector<Light> lights;
        for (const content::PrototypeLight& light : assets.lights) {
            lights.push_back({.light = light, .corona = light.corona && !light.corona_file.empty() ? tga_texture(light.corona_file) : nullptr});
        }
        SDL_GPUBuffer* vertices = animate ? upload_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, std::as_bytes(std::span(mesh.vertices)))
                                          : shared_buffer(vertex_buffers_, pose, SDL_GPU_BUFFERUSAGE_VERTEX, std::as_bytes(std::span(mesh.vertices)));
        SDL_GPUBuffer* indices = shared_buffer(index_buffers_, assets.model_file.generic_string(), SDL_GPU_BUFFERUSAGE_INDEX, std::as_bytes(std::span(mesh.indices)));
        add_part(model, mesh, vertices, indices, model_from_part, std::move(groups), std::move(animate), std::move(lights));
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
    // Tiles with the same triangles share an index buffer; on the installed maps that is every tile.
    std::map<std::vector<std::uint32_t>, SDL_GPUBuffer*> index_buffers;
    for (std::uint32_t row = 0; row < map.terrain.rows; ++row) {
        for (std::uint32_t column = 0; column < map.terrain.columns; ++column) {
            const scene::Mesh mesh = scene::build_terrain_tile(map.map, map.terrain, column, row);
            if (mesh.indices.empty()) continue;
            SDL_GPUTexture* texture = upload_texture(SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM, content::EftLayout::tile_pixels, content::EftLayout::tile_pixels,
                                                     {{file.data() + map.terrain.tile_offset(column, row), static_cast<Uint32>(content::EftLayout::tile_bytes)}});
            terrain_textures_.push_back(texture);
            SDL_GPUBuffer*& indices = index_buffers[mesh.indices];
            if (!indices) indices = upload_buffer(SDL_GPU_BUFFERUSAGE_INDEX, std::as_bytes(std::span(mesh.indices)));
            add_part(model, mesh, upload_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, std::as_bytes(std::span(mesh.vertices))), indices, scene::Mat4{},
                     {{.texture = texture, .sampler = clamp_sampler_, .first_index = 0, .index_count = static_cast<Uint32>(mesh.indices.size()), .material = {}, .centre = {}}});
        }
    }
    models_.push_back(std::move(model));
    place(models_.size() - 1, scene::Mat4{});
}

void ModelView::add_part(Model& model, const scene::Mesh& mesh, SDL_GPUBuffer* vertices, SDL_GPUBuffer* indices, const scene::Mat4& model_from_part,
                         std::vector<Group> groups, Animate animate, std::vector<Light> lights) {
    for (const scene::Vertex& vertex : mesh.vertices) {
        const scene::Vec3 point = model_from_part.transform_point({vertex.position[0], vertex.position[1], vertex.position[2]});
        for (int axis = 0; axis < 3; ++axis) {
            model.low[axis] = std::min(model.low[axis], point[axis]);
            model.high[axis] = std::max(model.high[axis], point[axis]);
        }
    }
    Part part;
    part.model_from_part = model_from_part;
    part.vertices = vertices;
    part.indices = indices;
    part.groups = std::move(groups);
    part.lights = std::move(lights);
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

SDL_GPUBuffer* ModelView::shared_buffer(std::map<std::string, SDL_GPUBuffer*>& buffers, const std::string& key, SDL_GPUBufferUsageFlags usage,
                                        std::span<const std::byte> data) {
    SDL_GPUBuffer*& buffer = buffers[key];
    if (!buffer) buffer = upload_buffer(usage, data);
    return buffer;
}

SDL_GPUBuffer* ModelView::upload_buffer(SDL_GPUBufferUsageFlags usage, std::span<const std::byte> data) {
    const auto size = static_cast<Uint32>(data.size());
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
    std::memcpy(memory, data.data(), size);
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
    buffers_.push_back(buffer);
    ++stats_.buffers;
    stats_.buffer_bytes += size;
    stats_.staging_bytes += size;
    stats_.largest_staging = std::max<std::size_t>(stats_.largest_staging, size);
    return buffer;
}

ModelView::Texture ModelView::texture_for(const content::TextureFile& file) {
    Texture texture{.texture = fallback_texture_, .alpha = {}};
    if (file.file.empty()) return texture;
    const std::string key = file.file.generic_string();
    if (const auto found = textures_.find(key); found != textures_.end()) return found->second;
    if (failed_textures_.contains(key)) return texture;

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
        failed_textures_.insert(key);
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
    ++stats_.textures;
    stats_.texture_bytes += total;
    stats_.staging_bytes += total;
    stats_.largest_staging = std::max<std::size_t>(stats_.largest_staging, total);
    return texture;
}

SDL_GPUTexture* ModelView::tga_texture(const std::filesystem::path& file) {
    const std::string key = file.generic_string();
    if (const auto found = textures_.find(key); found != textures_.end()) return found->second.texture;
    if (failed_textures_.contains(key)) return nullptr;
    try {
        const content::TgaImage image = content::read_tga(content::read_file(file));
        if (image.width > 16384 || image.height > 16384) throw content::Error("image is larger than 16384 pixels a side");
        SDL_GPUTexture* texture =
            upload_texture(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, image.width, image.height, {{image.pixels.data(), static_cast<Uint32>(image.pixels.size())}});
        textures_[key] = {.texture = texture, .alpha = {}};
        return texture;
    } catch (const content::Error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Leaving out what %s draws: %s", key.c_str(), error.what());
        failed_textures_.insert(key);
        return nullptr;
    }
}

void ModelView::upload_sprites(SDL_GPUCommandBuffer* commands, std::span<const scene::SpriteVertex> vertices) {
    const auto size = static_cast<Uint32>(vertices.size_bytes());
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
    void* memory = SDL_MapGPUTransferBuffer(device_, sprite_staging_, true);
    require(memory, "Map sprite staging buffer");
    std::memcpy(memory, vertices.data(), size);
    SDL_UnmapGPUTransferBuffer(device_, sprite_staging_);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    const SDL_GPUTransferBufferLocation source{.transfer_buffer = sprite_staging_, .offset = 0};
    const SDL_GPUBufferRegion destination{.buffer = sprite_vertices_, .offset = 0, .size = size};
    SDL_UploadToGPUBuffer(copy, &source, &destination, true);
    SDL_EndGPUCopyPass(copy);
}

void ModelView::draw(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* color, Uint32 width, Uint32 height, const scene::OrbitCamera& camera, float seconds,
                     const scene::LightSwitches& lights) {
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

    using scene::operator-;  // Vec3 is a std::array, so lookup does not find it in scene.
    const scene::Vec3 eye = camera.eye();
    const scene::Mat4 clip_from_world =
        scene::perspective(scene::OrbitCamera::vertical_fov_degrees * std::numbers::pi_v<float> / 180, static_cast<float>(width) / static_cast<float>(height),
                           camera.distance / 50, camera.distance * 20) *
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
        const Part* part;
        DrawUniforms uniforms;
    };
    struct Draw {
        std::size_t part_draw;  // The sprite draw instead, for a draw without a group.
        const Group* group;
    };
    std::vector<PartDraw> part_draws;
    std::vector<Draw> draws;
    std::vector<scene::DrawKey> keys;
    std::vector<scene::SpriteVertex> sprite_vertices;
    std::vector<SpriteDraw> sprite_draws;
    const auto add_sprite_draw = [&](std::size_t first, SDL_GPUTexture* texture, scene::Blend blend, scene::Vec3 centre) {
        sprite_draws.push_back(
            {.first_vertex = static_cast<Uint32>(first), .vertex_count = static_cast<Uint32>(sprite_vertices.size() - first), .texture = texture, .blend = blend});
        draws.push_back({.part_draw = sprite_draws.size() - 1, .group = nullptr});
        keys.push_back({.blend = blend, .centre = centre});
    };
    for (const Instance& instance : instances_) {
        for (const Part& part : models_[instance.model].parts) {
            const scene::Mat4 world_from_part = instance.world_from_model * part.model_from_part;
            for (std::size_t i = 0; part.effect && i < part.effect->layers.size(); ++i) {
                if (!part.effect_textures[i]) continue;
                const content::EffectLayer& layer = part.effect->layers[i];
                // Each placed layer has its own seed, so that copies of an effect do not move in step.
                const auto seed = static_cast<std::uint32_t>(((&instance - instances_.data()) * 64 + (&part - models_[instance.model].parts.data())) * 16 + i);
                std::vector<scene::Particle> particles = scene::particles_at(layer, world_from_part, seconds, seed);
                if (particles.empty()) continue;
                // Far to near, so that nearer smoke covers farther smoke.
                std::ranges::sort(particles, std::greater{}, [&](const scene::Particle& particle) {
                    const scene::Vec3 offset = particle.position - eye;
                    return scene::dot(offset, offset);
                });
                const std::size_t first = sprite_vertices.size();
                scene::Vec3 sum{};
                for (const scene::Particle& particle : particles) {
                    scene::add_billboard(sprite_vertices, particle.position, particle.size, particle.angle, right, up, particle.colour, layer.flip_u);
                    for (int axis = 0; axis < 3; ++axis) sum[axis] += particle.position[axis] / static_cast<float>(particles.size());
                }
                add_sprite_draw(first, part.effect_textures[i], layer.additive ? scene::Blend::additive : scene::Blend::alpha_blend, sum);
            }
            part_draws.push_back({.part = &part, .uniforms = {.clip_from_model = clip_from_world * world_from_part, .world_from_model = world_from_part}});
            for (const Group& group : part.groups) {
                draws.push_back({.part_draw = part_draws.size() - 1, .group = &group});
                keys.push_back({.blend = group.material.blend, .centre = world_from_part.transform_point(group.centre)});
            }
            for (const Light& light : part.lights) {
                if (!scene::light_on(light.light, lights, seconds)) continue;
                if (light.corona) {
                    // Drawn half its width nearer the eye, so that the lamp around it does not cut it.
                    const scene::Vec3 centre = toward_eye(world_from_part.transform_point(light.light.position), light.light.corona_size / 2);
                    const std::size_t first = sprite_vertices.size();
                    scene::add_billboard(sprite_vertices, centre, light.light.corona_size, 0, right, up, {1, 1, 1, 1});
                    add_sprite_draw(first, light.corona, scene::Blend::additive, centre);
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
                add_sprite_draw(first, white_texture_, scene::Blend::additive, {sum[0] / count, sum[1] / count, sum[2] / count});
            }
        }
    }
    upload_sprites(commands, sprite_vertices);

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
    for (const std::uint32_t index : scene::draw_order(keys, eye)) {
        const Draw& draw = draws[index];
        if (!draw.group) {
            const SpriteDraw& sprite = sprite_draws[draw.part_draw];
            SDL_GPUGraphicsPipeline* pipeline = sprite_pipelines_[sprite.blend == scene::Blend::additive];
            if (pipeline != bound_pipeline) {
                SDL_BindGPUGraphicsPipeline(pass, pipeline);
                SDL_PushGPUVertexUniformData(commands, 0, &clip_from_world, sizeof clip_from_world);
                const SDL_GPUBufferBinding vertices{.buffer = sprite_vertices_, .offset = 0};
                SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
                bound_pipeline = pipeline;
                bound_part_draw = part_draws.size();
            }
            const SDL_GPUTextureSamplerBinding binding{.texture = sprite.texture, .sampler = clamp_sampler_};
            SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
            SDL_DrawGPUPrimitives(pass, sprite.vertex_count, 1, sprite.first_vertex, 0);
            continue;
        }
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
