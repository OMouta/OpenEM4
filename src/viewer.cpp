#include "viewer.hpp"
#include "content/error.hpp"
#include "gpu.hpp"
#include "model_view.hpp"
#include "scene/mesh.hpp"
#include <algorithm>
#include <cstddef>
#include <map>
#include <string>

namespace {
// Uploads a map's terrain and every object whose prototype loads. Objects that do not load are
// counted by reason and reported, so a partial scene is never shown as a whole one.
void add_map(ModelView& view, const ViewerOptions& options) {
    const content::MapTerrain map = content::load_map_terrain(options.roots, options.map);
    view.add_terrain(map);

    // Groups errors by their cause, without the file names and line numbers in front of it.
    const auto cause = [](const std::string& message) {
        const std::size_t colon = message.rfind(": ");
        return colon == std::string::npos ? message : message.substr(colon + 2);
    };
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
                for (const std::string& message : tree.unloaded_children) ++skipped_children[cause(message)];
                model = view.add_model(tree);
            } catch (const content::Error& error) {
                ++skipped[cause(error.what())];
                SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION, "%s", error.what());
            }
            found = models.emplace(object.prototype, model).first;
        }
        if (found->second == unavailable) continue;
        view.place(found->second, scene::placement(object.position, object.rotation));
        ++placed;
    }
    SDL_Log("%s: placed %zu of %zu objects from %zu prototypes", options.map.c_str(), placed, map.map.objects.size(), models.size());
    for (const auto& [reason, count] : skipped) SDL_Log("  %zu prototypes not drawn: %s", count, reason.c_str());
    for (const auto& [reason, count] : skipped_children) SDL_Log("  %zu attached children not drawn: %s", count, reason.c_str());
}

void capture_frame(const Gpu& gpu, ModelView& view, const scene::OrbitCamera& camera, const ViewerOptions& options) {
    std::vector<Uint8> pixels = gpu.render_offscreen(options.width, options.height, [&](SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target) {
        view.draw(cmd, target, options.width, options.height, camera);
    });
    SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(options.width), static_cast<int>(options.height), SDL_PIXELFORMAT_RGBA32, pixels.data(),
                                                 static_cast<int>(options.width * 4));
    require(surface, "Wrap captured pixels");
    const bool saved = SDL_SavePNG(surface, options.capture.c_str());
    SDL_DestroySurface(surface);
    require(saved, options.capture.c_str());
    SDL_Log("Wrote %s", options.capture.c_str());
}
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
        capture_frame(gpu, view, camera, options);
        return;
    }

    SDL_SetWindowTitle(gpu.window, ("OpenEM4 - " + (options.map.empty() ? options.prototype : options.map)).c_str());
    gpu.present_loop(
        [&](const SDL_Event& event) {
            if (event.type == SDL_EVENT_MOUSE_MOTION && (event.motion.state & SDL_BUTTON_LMASK)) {
                camera.orbit(-event.motion.xrel * 0.4f, event.motion.yrel * 0.4f);
            } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
                camera.zoom(event.wheel.y > 0 ? 0.9f : 1.1f);
            }
        },
        [&](SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* surface, Uint32 width, Uint32 height) { view.draw(cmd, surface, width, height, camera); });
}
