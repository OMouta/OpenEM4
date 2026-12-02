#include "viewer.hpp"
#include "gpu.hpp"
#include "jobs/scheduler.hpp"
#include "loader.hpp"
#include "model_view.hpp"
#include "overlay.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>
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

void capture_frame(const Gpu& gpu, const ViewerOptions& options, const std::function<void(SDL_GPUCommandBuffer*, SDL_GPUTexture*)>& draw) {
    std::vector<Uint8> pixels = gpu.render_offscreen(options.width, options.height, draw);
    SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(options.width), static_cast<int>(options.height), SDL_PIXELFORMAT_RGBA32, pixels.data(),
                                                 static_cast<int>(options.width * 4));
    require(surface, "Wrap captured pixels");
    const bool saved = SDL_SavePNG(surface, options.capture.c_str());
    SDL_DestroySurface(surface);
    require(saved, options.capture.c_str());
    SDL_Log("Wrote %s", options.capture.c_str());
}

// Moves the camera with the held movement keys. A second of holding a key covers about the
// distance from the eye to its target, so movement feels the same at any zoom. Returns whether
// a key moved it.
bool move_with_keys(scene::OrbitCamera& camera, float seconds) {
    const bool* keys = SDL_GetKeyboardState(nullptr);
    const auto held = [&](SDL_Scancode first, SDL_Scancode second) { return keys[first] || keys[second] ? 1.0f : 0.0f; };
    const float forward = held(SDL_SCANCODE_W, SDL_SCANCODE_UP) - held(SDL_SCANCODE_S, SDL_SCANCODE_DOWN);
    const float right = held(SDL_SCANCODE_D, SDL_SCANCODE_RIGHT) - held(SDL_SCANCODE_A, SDL_SCANCODE_LEFT);
    const float speed = camera.distance * (held(SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT) > 0 ? 3.0f : 1.0f);
    camera.move(forward * speed * seconds, right * speed * seconds);
    return forward != 0 || right != 0;
}

// What one frame uploads at most: 4 MiB, unless a single resource is larger, created in 4 ms of
// the main thread's time, plus the last resource begun and the frame's copies. On Direct3D 12 here
// creating a buffer takes 0.4 ms and a texture 0.5, at most about 2, and a frame's transfer
// buffer 0.45, so a frame's uploads stay near 5 ms: under a 144 Hz frame, and a third of a 60 Hz
// one. The bytes bound its staging: each frame copies through one transfer buffer, alive while
// the frame is recorded, runs, and until SDL frees it at a later submit or wait. With
// Gpu::submit_frame's two frames in flight that is at most four frames' staging, 16 MiB.
constexpr scene::UploadBudget upload_budget{.bytes = 4 << 20, .nanoseconds = 4'000'000};
// What decoded resources may wait for upload at most, unless a single resource is larger: four
// frames' worth. The loader waits when it gets this far ahead.
constexpr std::size_t decoded_limit = 16 << 20;
// What models decoded ahead of their turn to be queued may hold before decoders wait, plus the
// model each decoder holds then. The queue already holds four frames' worth; this covers a model
// slow to decode at the head, and loads took as long with it as with 16 MiB.
constexpr std::size_t ahead_limit = 4 << 20;

const SceneSource& scene_at(const ViewerOptions& options, std::size_t index) {
    return index == 0 ? options.scene : options.switches[index - 1].second;
}

// The scene being shown, and the job loading it.
struct World {
    jobs::Scheduler& scheduler;
    load::Queue queue{decoded_limit};
    std::optional<load::SceneLoad> loader;
    std::size_t scene = 0;    // 0 for options.scene, then each switch in turn.
    std::size_t uploads = 0;  // Textures and buffers uploaded for it.
    bool loaded = false;
    Uint64 started = 0;
    std::size_t frames = 0;  // Frames that uploaded something.
    Uint64 longest_upload = 0;
    LoadFigures logged;  // When it loaded.

    explicit World(jobs::Scheduler& scheduler) : scheduler(scheduler) {}
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    ~World() {
        queue.next_world();
        loader.reset();
    }
};

LoadFigures measure_load(const ModelView& view, const World& world) {
    const auto [memory, peak] = process_memory();
    return {.loaded = world.loaded, .nanoseconds = SDL_GetTicksNS() - world.started, .uploads = view.upload_stats(), .frames = world.frames,
            .longest_upload = world.longest_upload, .waiting_peak = world.queue.peak_bytes(), .loader_waits = world.queue.waits(),
            .ahead_peak = world.loader->peak_ahead(), .ahead_waits = world.loader->ahead_waits(), .memory = memory, .peak_memory = peak};
}

void log_load(const LoadFigures& load) {
    constexpr double mib = 1 << 20;
    const ModelView::UploadStats& stats = load.uploads;
    SDL_Log("Loaded after %.2f s: %zu buffers of %.1f MiB, %zu textures of %.1f MiB, uploaded in %zu frames taking at most %.1f ms; staging %.1f MiB in all and %.1f MiB "
            "in the largest frame; decoded resources waiting at most %.1f MiB, the loader waited %zu times; decoded ahead at most %.1f MiB, decoders waited %zu "
            "times; memory %.0f MiB, at most %.0f MiB",
            static_cast<double>(load.nanoseconds) / 1e9, stats.buffers, static_cast<double>(stats.buffer_bytes) / mib, stats.textures,
            static_cast<double>(stats.texture_bytes) / mib, load.frames, static_cast<double>(load.longest_upload) / 1e6, static_cast<double>(stats.staging_bytes) / mib,
            static_cast<double>(stats.largest_staging) / mib, static_cast<double>(load.waiting_peak) / mib, load.loader_waits, static_cast<double>(load.ahead_peak) / mib,
            load.ahead_waits, load.memory, load.peak_memory);
}

// Cancels the scene loading, if any, releases the scene shown and starts loading scene index.
void start_scene(World& world, ModelView& view, const Gpu& gpu, const ViewerOptions& options, std::size_t index) {
    const Uint64 begin = SDL_GetTicksNS();
    const std::uint64_t generation = world.queue.next_world();
    world.loader.reset();
    const Uint64 stopped = SDL_GetTicksNS();
    const ModelView::UploadStats released = view.upload_stats();
    view.clear();
    if (index > 0) {
        const auto [memory, peak] = process_memory();
        SDL_Log("Switching to scene %zu after %zu uploads%s: the load stopped in %.1f ms, %zu buffers and %zu textures released; memory %.0f MiB", index,
                world.uploads, world.loaded ? ", loaded" : "", static_cast<double>(stopped - begin) / 1e6, released.live_buffers, released.live_textures, memory);
    }

    const SceneSource& scene = scene_at(options, index);
    load::Request request{.prototype = scene.prototype, .map = scene.map, .roots = scene.roots, .animation = options.animation, .sampled = {}};
    for (const SDL_GPUTextureFormat format : {SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM, SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM, SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM}) {
        if (SDL_GPUTextureSupportsFormat(gpu.device, format, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER)) request.sampled.push_back(format);
    }
    // Its results are for presentation only, so frames take them as they arrive.
    world.loader.emplace(world.scheduler, std::move(request), world.queue, generation, ahead_limit);
    world.scene = index;
    world.uploads = 0;
    world.loaded = false;
    world.started = begin;
    world.frames = 0;
    world.longest_upload = 0;
    SDL_SetWindowTitle(gpu.window, ("OpenEM4 - " + (scene.map.empty() ? scene.prototype : scene.map)).c_str());
}

// One frame's share of loading, recorded on commands before anything else: first moves to the
// next scene if the one loading has uploaded enough, then uploads what the budget allows.
void load_step(World& world, ModelView& view, const Gpu& gpu, const ViewerOptions& options, SDL_GPUCommandBuffer* commands) {
    if (world.scene < options.switches.size() && (world.loaded || world.uploads >= options.switches[world.scene].first)) {
        start_scene(world, view, gpu, options, world.scene + 1);
    }
    const Uint64 begin = SDL_GetTicksNS();
    std::size_t applied = 0;
    scene::upload_within(world.queue, upload_budget, [] { return SDL_GetTicksNS(); }, [&](load::Item item) {
        view.apply(std::move(item));
        ++applied;
    });
    if (applied == 0) return;
    const ModelView::Uploaded uploaded = view.record_uploads(commands);
    world.uploads += uploaded.resources;
    ++world.frames;
    world.longest_upload = std::max(world.longest_upload, SDL_GetTicksNS() - begin);
    if (uploaded.finished) {
        if (!uploaded.error.empty()) throw std::runtime_error(uploaded.error);
        world.loaded = true;
        world.logged = measure_load(view, world);
        log_load(world.logged);
    }
}

// Draws options.measure frames into target, waiting for each to finish, and logs the mean and
// slowest time of each part of a frame. The GPU's part is the wait after submitting.
void measure_frames(const Gpu& gpu, const ModelView& view, const ViewerOptions& options, SDL_GPUTexture* target,
                    const std::function<void(SDL_GPUCommandBuffer*, SDL_GPUTexture*, float)>& draw) {
    constexpr const char* names[]{"pose", "particles", "list", "cull", "order", "upload", "record", "other", "submit", "GPU", "frame"};
    constexpr std::size_t parts = std::size(names);
    double sum[parts]{}, slowest[parts]{};
    require(SDL_WaitForGPUIdle(gpu.device), "Wait for loading frames");
    for (std::size_t frame = 0; frame < options.measure; ++frame) {
        const Uint64 begin = SDL_GetTicksNS();
        SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(gpu.device);
        require(commands, "Acquire frame command buffer");
        draw(commands, target, options.time + static_cast<float>(frame) / 60);
        const Uint64 recorded = SDL_GetTicksNS();
        SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
        require(fence, "Submit frame");
        const Uint64 submitted = SDL_GetTicksNS();
        require(SDL_WaitForGPUFences(gpu.device, true, &fence, 1), "Wait for frame");
        const Uint64 finished = SDL_GetTicksNS();
        SDL_ReleaseGPUFence(gpu.device, fence);
        const ModelView::FrameTimes& times = view.frame_times();
        const Uint64 values[parts]{times.pose,   times.particles, times.list,           times.cull,          times.order,         times.upload,
                                   times.record, recorded - begin - times.total(), submitted - recorded, finished - submitted, finished - begin};
        for (std::size_t i = 0; i < parts; ++i) {
            const double ms = static_cast<double>(values[i]) / 1e6;
            sum[i] += ms;
            slowest[i] = std::max(slowest[i], ms);
        }
    }
    SDL_Log("Measured %zu frames, time advancing a 60th of a second a frame; mean and slowest in ms:", options.measure);
    for (std::size_t i = 0; i < parts; ++i) SDL_Log("  %-9s %8.2f %8.2f", names[i], sum[i] / static_cast<double>(options.measure), slowest[i]);
    const ModelView::DrawStats& drawn = view.draw_stats();
    SDL_Log("  last frame: %zu objects, %zu in view; %zu draw calls, %zu opaque, %zu cut out, %zu blended, %zu sprites; %zu surfaces, %zu opaque, %zu cut "
            "out, %zu blended, %s; %zu pipelines bound; %zu particle layers, %zu particles, %zu coronas, %zu lit; culled %zu parts, %zu layers, %zu lights",
            drawn.objects, drawn.objects_in_view, drawn.calls[0] + drawn.calls[1] + drawn.calls[2] + drawn.sprites, drawn.calls[0], drawn.calls[1], drawn.calls[2],
            drawn.sprites, drawn.surfaces[0] + drawn.surfaces[1] + drawn.surfaces[2], drawn.surfaces[0], drawn.surfaces[1], drawn.surfaces[2],
            drawn.placed_order ? "in placed order" : "batched", drawn.pipelines, drawn.particle_layers, drawn.particles, drawn.coronas, drawn.lit,
            drawn.culled_parts, drawn.culled_layers, drawn.culled_lights);
}

// A camera that frames what is placed so far, turned and aimed as the options ask.
scene::OrbitCamera framed(const ModelView& view, const ViewerOptions& options) {
    scene::OrbitCamera camera = view.framing_camera();
    camera.yaw_degrees = options.yaw;
    camera.pitch_degrees = options.pitch;
    if (options.target) camera.target = *options.target;
    if (options.distance) camera.distance = *options.distance;
    return camera;
}
}

void view_scene(const ViewerOptions& options) {
    const Uint64 start = SDL_GetTicksNS();
    const bool headless = !options.capture.empty() || options.measure > 0;
    Gpu gpu(headless);
    if (!headless && !options.vsync) gpu.present_without_vsync();
    const SDL_GPUTextureFormat color_format = headless ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM : SDL_GetGPUSwapchainTextureFormat(gpu.device, gpu.window);
    // Workers load scenes and help frames pose and simulate particles; frames run on the thread left.
    const unsigned threads = std::thread::hardware_concurrency();
    jobs::Scheduler scheduler(options.workers > 0 ? options.workers : threads > 1 ? threads - 1 : 1);
    ModelView view(gpu, color_format, scheduler);
    World world(scheduler);
    start_scene(world, view, gpu, options, 0);
    std::optional<Overlay> overlay;
    if (!headless || options.overlay) overlay.emplace(gpu, color_format, headless ? nullptr : gpu.window);
    const auto load_figures = [&] { return world.loaded ? world.logged : measure_load(view, world); };
    const auto last_scene_loaded = [&] { return world.loaded && world.scene == options.switches.size(); };
    bool first_frame = true;
    const auto log_first_frame = [&] {
        if (first_frame) SDL_Log("First frame after %.2f s", static_cast<double>(SDL_GetTicksNS() - start) / 1e9);
        first_frame = false;
    };

    if (headless) {
        // Until the last scene has loaded, frames are drawn as a window would draw them, into a
        // target that is never read.
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        info.width = options.width;
        info.height = options.height;
        info.layer_count_or_depth = info.num_levels = 1;
        SDL_GPUTexture* target = SDL_CreateGPUTexture(gpu.device, &info);
        require(target, "Create loading frame target");
        const auto draw = [&](SDL_GPUCommandBuffer* commands, SDL_GPUTexture* color, float seconds) {
            view.draw(commands, color, options.width, options.height, framed(view, options), seconds, options.lights);
            if (overlay) overlay->draw(commands, color, options.width, options.height, load_figures(), view.draw_stats(), view.frame_times());
        };
        while (!last_scene_loaded()) {
            SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(gpu.device);
            require(commands, "Acquire frame command buffer");
            load_step(world, view, gpu, options, commands);
            draw(commands, target, options.time);
            gpu.submit_frame(commands);
            log_first_frame();
        }
        if (options.measure > 0) measure_frames(gpu, view, options, target, draw);
        SDL_ReleaseGPUTexture(gpu.device, target);
        if (options.capture.empty()) return;
        capture_frame(gpu, options, [&](SDL_GPUCommandBuffer* commands, SDL_GPUTexture* color) { draw(commands, color, options.time); });
        SDL_Log("Captured after %.2f s", static_cast<double>(SDL_GetTicksNS() - start) / 1e9);
        return;
    }

    scene::OrbitCamera camera = framed(view, options);
    scene::ScrollSource scroll;
    bool moved = false;  // Until the camera is moved, it frames what has arrived.
    float viewport_height = 800;
    const Uint64 shown = SDL_GetTicksNS();
    Uint64 last_frame = shown;
    gpu.present_loop(
        [&](const SDL_Event& event) {
            if (overlay->take(event)) return;
            if (event.type == SDL_EVENT_MOUSE_MOTION && (event.motion.state & SDL_BUTTON_LMASK)) {
                camera.orbit(-event.motion.xrel * 0.4f, event.motion.yrel * 0.4f);
                moved = true;
            } else if (event.type == SDL_EVENT_MOUSE_MOTION && (event.motion.state & (SDL_BUTTON_RMASK | SDL_BUTTON_MMASK))) {
                // Motion arrives in window coordinates, which a high-density display scales.
                const float scale = SDL_GetWindowPixelDensity(gpu.window);
                camera.pan(event.motion.xrel * scale, event.motion.yrel * scale, viewport_height);
                moved = true;
            } else if (event.type == SDL_EVENT_MOUSE_WHEEL && scroll.from_trackpad(event.wheel.x, event.wheel.y, event.wheel.timestamp)) {
                // The ground follows the fingers as it follows a drag, and with Alt held the view
                // orbits as a left drag's does. A unit of scroll is ten points on macOS, and its
                // x runs against a drag's.
                const float pixels = 10 * SDL_GetWindowPixelDensity(gpu.window);
                if (SDL_GetModState() & SDL_KMOD_ALT) camera.orbit(event.wheel.x * 4, event.wheel.y * 4);
                else camera.pan(-event.wheel.x * pixels, event.wheel.y * pixels, viewport_height);
                moved = true;
            } else if (event.type == SDL_EVENT_MOUSE_WHEEL && event.wheel.y != 0) {
                camera.zoom(std::pow(0.9f, event.wheel.y));
                moved = true;
            } else if (event.type == SDL_EVENT_PINCH_UPDATE && event.pinch.scale > 0) {
                camera.zoom(1 / event.pinch.scale);
                moved = true;
            }
        },
        [&](SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* surface, Uint32 width, Uint32 height) {
            log_first_frame();
            load_step(world, view, gpu, options, cmd);
            if (!moved) camera = framed(view, options);
            const Uint64 now = SDL_GetTicksNS();
            // A long stall, such as a window drag, must not turn into one huge step.
            if (!overlay->wants_keyboard() && move_with_keys(camera, std::min(static_cast<float>(now - last_frame) / 1.0e9f, 0.1f))) moved = true;
            last_frame = now;
            viewport_height = static_cast<float>(height);
            view.draw(cmd, surface, width, height, camera, options.time + static_cast<float>(static_cast<double>(now - shown) / 1.0e9), options.lights);
            if (overlay->visible()) overlay->draw(cmd, surface, width, height, load_figures(), view.draw_stats(), view.frame_times());
        });
}
