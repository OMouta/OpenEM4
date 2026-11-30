#include "viewer.hpp"
#include "content/error.hpp"
#include "content/files.hpp"
#include "gpu.hpp"
#include "model_view.hpp"
#include "scene/mesh.hpp"
#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#else
#include <mach/mach.h>
#endif

namespace {
// The memory the process holds now and the most it has held, in MiB: committed private memory on
// Windows, resident memory on macOS.
std::pair<double, double> process_memory() {
    constexpr double mib = 1 << 20;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX counters{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof counters);
    return {static_cast<double>(counters.PrivateUsage) / mib, static_cast<double>(counters.PeakPagefileUsage) / mib};
#else
    mach_task_basic_info info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count);
    return {static_cast<double>(info.resident_size) / mib, static_cast<double>(info.resident_size_max) / mib};
#endif
}

void log_load(const ModelView& view, Uint64 start) {
    constexpr double mib = 1 << 20;
    const ModelView::UploadStats& stats = view.upload_stats();
    const auto [memory, peak] = process_memory();
    SDL_Log("Loaded after %.2f s: %zu buffers of %.1f MiB, %zu textures of %.1f MiB, staging %.1f MiB in all and %.1f MiB in the largest buffer; memory %.0f MiB, at most %.0f MiB",
            static_cast<double>(SDL_GetTicksNS() - start) / 1e9, stats.buffers, static_cast<double>(stats.buffer_bytes) / mib, stats.textures,
            static_cast<double>(stats.texture_bytes) / mib, static_cast<double>(stats.staging_bytes) / mib, static_cast<double>(stats.largest_staging) / mib, memory,
            peak);
}

// The animations persons with the adult skeleton share, if a root holds them.
std::optional<content::VmoFile> load_shared_animations(const ViewerOptions& options) {
    const std::filesystem::path file = content::trace_logical(options.roots, content::adult_animations).selected;
    if (file.empty()) return std::nullopt;
    return content::reading(content::adult_animations, [&] { return content::read_vmo(content::read_file(file)); });
}

// Uploads a map's terrain and every object whose prototype loads. Objects that do not load are
// counted by reason and reported, so a partial scene is never shown as a whole one. An object
// plays the animation the map gives it, or its prototype's default where the map gives none.
void add_map(ModelView& view, const ViewerOptions& options, const content::VmoFile* shared) {
    const content::MapTerrain map = content::load_map_terrain(options.roots, options.map);
    view.add_terrain(map);

    // Groups errors by their cause, without the file names and line numbers in front of it.
    const auto cause = [](const std::string& message) {
        const std::size_t colon = message.rfind(": ");
        return colon == std::string::npos ? message : message.substr(colon + 2);
    };
    constexpr std::size_t unavailable = static_cast<std::size_t>(-1);
    std::map<std::string, std::size_t> models;  // By prototype and animation.
    std::set<std::string> prototypes;
    std::map<std::string, std::size_t> skipped, skipped_children;
    std::size_t placed = 0;
    for (const content::E4mObject& object : map.map.objects) {
        const std::string animation = !options.animation.empty() ? options.animation : object.animation == "none" ? std::string() : object.animation;
        const std::string key = object.prototype + '|' + animation;
        auto found = models.find(key);
        if (found == models.end()) {
            // A prototype placed with several animations is loaded for each, and counted once.
            const bool first = prototypes.insert(object.prototype).second;
            std::size_t model = unavailable;
            try {
                const content::PrototypeTree tree = content::load_prototype_tree(options.roots, object.prototype);
                if (first) {
                    for (const std::string& message : tree.unloaded_children) ++skipped_children[cause(message)];
                }
                model = view.add_model(tree, shared, animation);
            } catch (const content::Error& error) {
                if (first) ++skipped[cause(error.what())];
                SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION, "%s", error.what());
            }
            found = models.emplace(key, model).first;
        }
        if (found->second == unavailable) continue;
        view.place(found->second, scene::placement(object.position, object.rotation));
        ++placed;
    }
    SDL_Log("%s: placed %zu of %zu objects from %zu prototypes", options.map.c_str(), placed, map.map.objects.size(), prototypes.size());
    for (const auto& [reason, count] : skipped) SDL_Log("  %zu prototypes not drawn: %s", count, reason.c_str());
    for (const auto& [reason, count] : skipped_children) SDL_Log("  %zu attached children not drawn: %s", count, reason.c_str());
}

void capture_frame(const Gpu& gpu, ModelView& view, const scene::OrbitCamera& camera, const ViewerOptions& options) {
    std::vector<Uint8> pixels = gpu.render_offscreen(options.width, options.height, [&](SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target) {
        view.draw(cmd, target, options.width, options.height, camera, options.time, options.lights);
    });
    SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(options.width), static_cast<int>(options.height), SDL_PIXELFORMAT_RGBA32, pixels.data(),
                                                 static_cast<int>(options.width * 4));
    require(surface, "Wrap captured pixels");
    const bool saved = SDL_SavePNG(surface, options.capture.c_str());
    SDL_DestroySurface(surface);
    require(saved, options.capture.c_str());
    SDL_Log("Wrote %s", options.capture.c_str());
}

// Moves the camera with the held movement keys. A second of holding a key covers about the
// distance from the eye to its target, so movement feels the same at any zoom.
void move_with_keys(scene::OrbitCamera& camera, float seconds) {
    const bool* keys = SDL_GetKeyboardState(nullptr);
    const auto held = [&](SDL_Scancode first, SDL_Scancode second) { return keys[first] || keys[second] ? 1.0f : 0.0f; };
    const float forward = held(SDL_SCANCODE_W, SDL_SCANCODE_UP) - held(SDL_SCANCODE_S, SDL_SCANCODE_DOWN);
    const float right = held(SDL_SCANCODE_D, SDL_SCANCODE_RIGHT) - held(SDL_SCANCODE_A, SDL_SCANCODE_LEFT);
    const float speed = camera.distance * (held(SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT) > 0 ? 3.0f : 1.0f);
    camera.move(forward * speed * seconds, right * speed * seconds);
}
}

void view_scene(const ViewerOptions& options) {
    const Uint64 start = SDL_GetTicksNS();
    const bool capture = !options.capture.empty();
    const Gpu gpu(capture);
    ModelView view(gpu, capture ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM : SDL_GetGPUSwapchainTextureFormat(gpu.device, gpu.window));
    const std::optional<content::VmoFile> shared = load_shared_animations(options);
    if (options.map.empty()) {
        view.place(view.add_model(content::load_prototype_tree(options.roots, options.prototype), shared ? &*shared : nullptr, options.animation), scene::Mat4{});
    } else {
        add_map(view, options, shared ? &*shared : nullptr);
    }
    log_load(view, start);
    scene::OrbitCamera camera = view.framing_camera();
    camera.yaw_degrees = options.yaw;
    camera.pitch_degrees = options.pitch;
    if (options.target) camera.target = *options.target;
    if (options.distance) camera.distance = *options.distance;

    if (capture) {
        capture_frame(gpu, view, camera, options);
        return;
    }

    SDL_SetWindowTitle(gpu.window, ("OpenEM4 - " + (options.map.empty() ? options.prototype : options.map)).c_str());
    float viewport_height = 800;
    const Uint64 shown = SDL_GetTicksNS();
    Uint64 last_frame = shown;
    gpu.present_loop(
        [&](const SDL_Event& event) {
            if (event.type == SDL_EVENT_MOUSE_MOTION && (event.motion.state & SDL_BUTTON_LMASK)) {
                camera.orbit(-event.motion.xrel * 0.4f, event.motion.yrel * 0.4f);
            } else if (event.type == SDL_EVENT_MOUSE_MOTION && (event.motion.state & (SDL_BUTTON_RMASK | SDL_BUTTON_MMASK))) {
                // Motion arrives in window coordinates, which a high-density display scales.
                const float scale = SDL_GetWindowPixelDensity(gpu.window);
                camera.pan(event.motion.xrel * scale, event.motion.yrel * scale, viewport_height);
            } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
                camera.zoom(event.wheel.y > 0 ? 0.9f : 1.1f);
            }
        },
        [&](SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* surface, Uint32 width, Uint32 height) {
            const Uint64 now = SDL_GetTicksNS();
            // A long stall, such as a window drag, must not turn into one huge step.
            move_with_keys(camera, std::min(static_cast<float>(now - last_frame) / 1.0e9f, 0.1f));
            last_frame = now;
            viewport_height = static_cast<float>(height);
            view.draw(cmd, surface, width, height, camera, options.time + static_cast<float>(static_cast<double>(now - shown) / 1.0e9), options.lights);
        });
}
