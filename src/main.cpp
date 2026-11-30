#include "content/error.hpp"
#include "gpu.hpp"
#include "model_view.hpp"
#include "scene/mesh.hpp"
#include "triangle.hpp"
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
// The authored textured triangle that proves the device, shaders and presentation work.
struct Triangle {
    const Gpu& gpu;
    SDL_GPUGraphicsPipeline* pipeline{};
    SDL_GPUTexture* texture{};
    SDL_GPUSampler* sampler{};

    Triangle(const Gpu& gpu, SDL_GPUTextureFormat color_format) : gpu(gpu) {
        SDL_GPUShader* vertex = gpu.shader("triangle", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
        SDL_GPUShader* fragment = gpu.shader("triangle", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
        SDL_GPUColorTargetDescription target{};
        target.format = color_format;
        SDL_GPUGraphicsPipelineCreateInfo desc{};
        desc.vertex_shader = vertex;
        desc.fragment_shader = fragment;
        desc.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        desc.target_info.color_target_descriptions = &target;
        desc.target_info.num_color_targets = 1;
        pipeline = SDL_CreateGPUGraphicsPipeline(gpu.device, &desc);
        SDL_ReleaseGPUShader(gpu.device, vertex);
        SDL_ReleaseGPUShader(gpu.device, fragment);
        require(pipeline, "Create triangle pipeline");

        SDL_GPUTextureCreateInfo tex{};
        tex.type = SDL_GPU_TEXTURETYPE_2D;
        tex.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        tex.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        tex.width = triangle::width;
        tex.height = triangle::height;
        tex.layer_count_or_depth = tex.num_levels = 1;
        texture = SDL_CreateGPUTexture(gpu.device, &tex);
        require(texture, "Create triangle texture");
        SDL_GPUSamplerCreateInfo sample{};
        sampler = SDL_CreateGPUSampler(gpu.device, &sample);
        require(sampler, "Create nearest sampler");

        SDL_GPUTransferBufferCreateInfo staging{};
        staging.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        staging.size = static_cast<Uint32>(triangle::rgba.size());
        SDL_GPUTransferBuffer* upload = SDL_CreateGPUTransferBuffer(gpu.device, &staging);
        require(upload, "Create texture staging buffer");
        void* memory = SDL_MapGPUTransferBuffer(gpu.device, upload, false);
        require(memory, "Map texture staging buffer");
        std::memcpy(memory, triangle::rgba.data(), triangle::rgba.size());
        SDL_UnmapGPUTransferBuffer(gpu.device, upload);
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
        require(cmd, "Acquire upload command buffer");
        SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureTransferInfo source{};
        source.transfer_buffer = upload;
        SDL_GPUTextureRegion dest{};
        dest.texture = texture;
        dest.w = tex.width;
        dest.h = tex.height;
        dest.d = 1;
        SDL_UploadToGPUTexture(copy, &source, &dest, false);
        SDL_EndGPUCopyPass(copy);
        require(SDL_SubmitGPUCommandBuffer(cmd), "Submit texture upload");
        SDL_ReleaseGPUTransferBuffer(gpu.device, upload);
    }

    ~Triangle() {
        SDL_WaitForGPUIdle(gpu.device);
        if (texture) SDL_ReleaseGPUTexture(gpu.device, texture);
        if (sampler) SDL_ReleaseGPUSampler(gpu.device, sampler);
        if (pipeline) SDL_ReleaseGPUGraphicsPipeline(gpu.device, pipeline);
    }

    void draw(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* surface) const {
        SDL_GPUColorTargetInfo target{};
        target.texture = surface;
        target.clear_color = {0, 0, 0, 1};
        target.load_op = SDL_GPU_LOADOP_CLEAR;
        target.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        const SDL_GPUTextureSamplerBinding binding{texture, sampler};
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
    }
};

// Renders into an offscreen RGBA target and returns its pixels, top row first.
template <typename Draw>
std::vector<Uint8> render_offscreen(const Gpu& gpu, Uint32 width, Uint32 height, Draw&& draw) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = width;
    info.height = height;
    info.num_levels = info.layer_count_or_depth = 1;
    SDL_GPUTexture* target = SDL_CreateGPUTexture(gpu.device, &info);
    require(target, "Create offscreen render target");
    SDL_GPUTransferBufferCreateInfo staging{};
    staging.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    staging.size = width * height * 4;
    SDL_GPUTransferBuffer* readback = SDL_CreateGPUTransferBuffer(gpu.device, &staging);
    require(readback, "Create readback buffer");

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
    require(cmd, "Acquire readback command buffer");
    draw(cmd, target);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion src{};
    src.texture = target;
    src.w = width;
    src.h = height;
    src.d = 1;
    SDL_GPUTextureTransferInfo dst{};
    dst.transfer_buffer = readback;
    SDL_DownloadFromGPUTexture(copy, &src, &dst);
    SDL_EndGPUCopyPass(copy);
    require(SDL_SubmitGPUCommandBuffer(cmd), "Submit readback");
    require(SDL_WaitForGPUIdle(gpu.device), "Wait for readback");

    const auto* mapped = static_cast<const Uint8*>(SDL_MapGPUTransferBuffer(gpu.device, readback, false));
    require(mapped, "Read offscreen pixels");
    std::vector<Uint8> pixels(mapped, mapped + staging.size);
    SDL_UnmapGPUTransferBuffer(gpu.device, readback);
    SDL_ReleaseGPUTransferBuffer(gpu.device, readback);
    SDL_ReleaseGPUTexture(gpu.device, target);
    return pixels;
}

void check_triangle(const Gpu& gpu, const Triangle& scene, Uint32 width, Uint32 height) {
    const std::vector<Uint8> pixels = render_offscreen(gpu, width, height, [&](SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target) { scene.draw(cmd, target); });
    bool found[4]{};
    const bool background = pixels[0] == 0 && pixels[1] == 0 && pixels[2] == 0;
    for (Uint32 i = 0; i < width * height; ++i) {
        for (int color = 0; color < 4; ++color) {
            if (std::memcmp(pixels.data() + i * 4, triangle::rgba.data() + color * 4, 4) == 0) found[color] = true;
        }
    }
    if (!background || !std::all_of(found, found + 4, [](bool v) { return v; })) {
        throw std::runtime_error("Triangle readback is missing the background or a texture color");
    }
}

void smoke_test() {
    const Gpu gpu(true);
    const Triangle scene(gpu, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    check_triangle(gpu, scene, 128, 128);
    require(SDL_SetWindowSize(gpu.window, 640, 360), "Resize test window");
    require(SDL_SyncWindow(gpu.window), "Synchronize test window");
    int width{}, height{};
    require(SDL_GetWindowSizeInPixels(gpu.window, &width, &height), "Get drawable size");
    if (width <= 0 || height <= 0) throw std::runtime_error("Empty drawable after resize");
    check_triangle(gpu, scene, 256, 128);
    SDL_Log("Verified textured triangle on %s; resized drawable %dx%d", SDL_GetGPUDeviceDriver(gpu.device), width, height);
}

// Presents frames until the window closes. on_event may change what draw shows.
template <typename OnEvent, typename Draw>
void present_loop(const Gpu& gpu, OnEvent&& on_event, Draw&& draw) {
    for (;;) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) return;
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE) return;
            on_event(event);
        }
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
        require(cmd, "Acquire frame command buffer");
        SDL_GPUTexture* surface{};
        Uint32 width{}, height{};
        require(SDL_WaitAndAcquireGPUSwapchainTexture(cmd, gpu.window, &surface, &width, &height), "Acquire swapchain");
        if (surface) draw(cmd, surface, width, height);
        require(SDL_SubmitGPUCommandBuffer(cmd), "Present");
        if (!surface) SDL_Delay(16);
    }
}

struct ViewerOptions {
    std::string prototype;
    std::string map;
    std::vector<std::filesystem::path> roots;  // Searched in the order given.
    std::string capture;
    Uint32 width = 1280, height = 800;
    float yaw = 35, pitch = 25;
    std::optional<scene::Vec3> target;
    std::optional<float> distance;
};

// Uploads a map's terrain and every object whose prototype loads. Objects that do not load are
// counted by reason and reported, so a partial scene is never shown as a whole one.
void add_map(ModelView& view, const ViewerOptions& options) {
    const content::MapTerrain map = content::load_map_terrain(options.roots, options.map);
    view.add_terrain(map);

    constexpr std::size_t unavailable = static_cast<std::size_t>(-1);
    std::map<std::string, std::size_t> models;
    std::map<std::string, std::size_t> skipped, skipped_children;
    std::size_t placed = 0;
    for (const content::E4mObject& object : map.map.objects) {
        auto found = models.find(object.prototype);
        if (found == models.end()) {
            std::size_t model = unavailable;
            try {
                const content::PrototypeTree tree = content::load_prototype_tree(options.roots, object.prototype);
                for (const std::string& message : tree.unloaded_children) {
                    const std::size_t cause = message.rfind(": ");
                    ++skipped_children[cause == std::string::npos ? message : message.substr(cause + 2)];
                }
                model = view.add_model(tree);
            } catch (const content::Error& error) {
                // Group by the cause, without the file names and line numbers in front of it.
                const std::string what = error.what();
                const std::size_t cause = what.rfind(": ");
                ++skipped[cause == std::string::npos ? what : what.substr(cause + 2)];
                SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION, "%s", what.c_str());
            }
            found = models.emplace(object.prototype, model).first;
        }
        if (found->second == unavailable) continue;
        view.place(found->second, scene::placement(object.position, object.rotation));
        ++placed;
    }
    SDL_Log("%s: placed %zu of %zu objects from %zu prototypes", options.map.c_str(), placed, map.map.objects.size(), models.size());
    for (const auto& [cause, count] : skipped) SDL_Log("  %zu prototypes not drawn: %s", count, cause.c_str());
    for (const auto& [cause, count] : skipped_children) SDL_Log("  %zu attached children not drawn: %s", count, cause.c_str());
}

void view_scene(const ViewerOptions& options) {
    const bool capture = !options.capture.empty();
    const Gpu gpu(capture);
    ModelView view(gpu, capture ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM : SDL_GetGPUSwapchainTextureFormat(gpu.device, gpu.window));
    if (options.map.empty()) {
        view.place(view.add_model(content::load_prototype_tree(options.roots, options.prototype)), scene::Mat4{});
    } else {
        add_map(view, options);
    }
    scene::OrbitCamera camera = view.framing_camera();
    camera.yaw_degrees = options.yaw;
    camera.pitch_degrees = options.pitch;
    if (options.target) camera.target = *options.target;
    if (options.distance) camera.distance = *options.distance;

    if (capture) {
        std::vector<Uint8> pixels = render_offscreen(gpu, options.width, options.height, [&](SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target) {
            view.draw(cmd, target, options.width, options.height, camera);
        });
        SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(options.width), static_cast<int>(options.height), SDL_PIXELFORMAT_RGBA32,
                                                     pixels.data(), static_cast<int>(options.width * 4));
        require(surface, "Wrap captured pixels");
        const bool saved = SDL_SavePNG(surface, options.capture.c_str());
        SDL_DestroySurface(surface);
        require(saved, options.capture.c_str());
        SDL_Log("Wrote %s", options.capture.c_str());
        return;
    }

    SDL_SetWindowTitle(gpu.window, ("OpenEM4 - " + (options.map.empty() ? options.prototype : options.map)).c_str());
    present_loop(
        gpu,
        [&](const SDL_Event& event) {
            if (event.type == SDL_EVENT_MOUSE_MOTION && (event.motion.state & SDL_BUTTON_LMASK)) {
                camera.yaw_degrees -= event.motion.xrel * 0.4f;
                camera.pitch_degrees = std::clamp(camera.pitch_degrees + event.motion.yrel * 0.4f, -89.0f, 89.0f);
            } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
                camera.distance *= event.wheel.y > 0 ? 0.9f : 1.1f;
            }
        },
        [&](SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* surface, Uint32 width, Uint32 height) { view.draw(cmd, surface, width, height, camera); });
}

constexpr const char* usage =
    "Usage:\n"
    "  openem4                         show the authored test triangle\n"
    "  openem4 --smoke-test            verify the triangle offscreen and exit\n"
    "  openem4 (--prototype <logical> | --map <logical>) --root <dir> [--root <dir>...]\n"
    "          [--capture <file.png>] [--size <width> <height>] [--yaw <degrees>] [--pitch <degrees>]\n"
    "          [--target <x> <y> <z>] [--distance <units>]\n"
    "      Show a prototype such as mod:Prototypes/Vehicles/Ambulance/itw.e4p, or a map such as\n"
    "      mod:Maps/m01.e4m with its terrain and objects. Roots are searched in the order given: a\n"
    "      mod directory first, then the game's Data directory. Drag to orbit, scroll to zoom.\n"
    "      With --capture, write one frame to a PNG and exit.";
}

int main(int argc, char** argv) {
    try {
        const std::vector<std::string_view> args(argv + 1, argv + argc);
        if (args.empty()) {
            const Gpu gpu(false);
            const Triangle scene(gpu, SDL_GetGPUSwapchainTextureFormat(gpu.device, gpu.window));
            present_loop(gpu, [](const SDL_Event&) {}, [&](SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* surface, Uint32, Uint32) { scene.draw(cmd, surface); });
            return 0;
        }
        if (args.size() == 1 && args[0] == "--smoke-test") {
            smoke_test();
            return 0;
        }

        ViewerOptions options;
        for (std::size_t i = 0; i < args.size(); ++i) {
            const auto value = [&]() -> std::string {
                if (++i >= args.size()) throw std::runtime_error(std::string(args[i - 1]) + " needs a value\n" + usage);
                return std::string(args[i]);
            };
            if (args[i] == "--prototype") options.prototype = value();
            else if (args[i] == "--map") options.map = value();
            else if (args[i] == "--target") { scene::Vec3 target; for (float& axis : target) axis = static_cast<float>(std::atof(value().c_str())); options.target = target; }
            else if (args[i] == "--distance") options.distance = static_cast<float>(std::atof(value().c_str()));
            else if (args[i] == "--root") options.roots.emplace_back(value());
            else if (args[i] == "--capture") options.capture = value();
            else if (args[i] == "--size") { options.width = static_cast<Uint32>(std::atoi(value().c_str())); options.height = static_cast<Uint32>(std::atoi(value().c_str())); }
            else if (args[i] == "--yaw") options.yaw = static_cast<float>(std::atof(value().c_str()));
            else if (args[i] == "--pitch") options.pitch = static_cast<float>(std::atof(value().c_str()));
            else throw std::runtime_error("Unknown argument " + std::string(args[i]) + "\n" + usage);
        }
        if (options.prototype.empty() == options.map.empty() || options.roots.empty() || options.width < 16 || options.width > 8192 || options.height < 16 || options.height > 8192) {
            throw std::runtime_error(usage);
        }
        view_scene(options);
        return 0;
    } catch (const std::exception& error) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", error.what());
        return 1;
    }
}
