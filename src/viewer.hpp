#pragma once
#include "scene/camera.hpp"
#include "scene/light.hpp"
#include "scene/loading.hpp"
#include "scene/math.hpp"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// A prototype or a map to show, and the roots to search for it.
struct SceneSource {
    std::string prototype;  // Logical path of a prototype to show, or empty.
    std::string map;        // Logical path of a map to show, or empty.
    std::vector<std::filesystem::path> roots;  // Searched in the order given.
};

struct ViewerOptions {
    SceneSource scene;
    // Scenes that replace the one loading, as a profile switch would: each once the scene before it
    // has uploaded the given number of textures and buffers, or has finished loading.
    std::vector<std::pair<std::size_t, SceneSource>> switches;
    std::string capture;    // PNG file to write one frame of the last scene to. Empty opens a window.
    bool overlay = false;   // Draws the debug overlay into a captured frame. A window always has it.
    // Offscreen frames to draw and time once the last scene has loaded, without a window, with
    // time advancing a 60th of a second a frame. The capture, if any, comes after them.
    std::size_t measure = 0;
    std::uint32_t width = 1280, height = 800;  // Size of a captured frame.
    float yaw = 35, pitch = 25;
    std::optional<scene::Vec3> target;
    std::optional<float> distance;
    float time = 0;         // Seconds into every animation. In a window, time runs on from here.
    std::string animation;  // Played instead of each object's default when set.
    scene::LightSwitches lights;  // Which lights the scene has switched on, and whether it is night.
    std::size_t workers = 0;      // Threads that load and help frames; 0 for one fewer than the hardware threads.
    bool vsync = true;            // Whether a window's frames wait for the display's refresh.
};

// What one frame uploads at most: 4 MiB, unless a single resource is larger, created in 4 ms of
// the main thread's time, plus the last resource begun and the frame's copies. On Direct3D 12 here
// creating a buffer takes 0.4 ms and a texture 0.5, at most about 2, and a frame's transfer
// buffer 0.45, so a frame's uploads stay near 5 ms: under a 144 Hz frame, and a third of a 60 Hz
// one. The bytes bound its staging: each frame copies through one transfer buffer, alive while
// the frame is recorded, runs, and until SDL frees it at a later submit or wait. With
// Gpu::submit_frame's two frames in flight that is at most four frames' staging, 16 MiB.
inline constexpr scene::UploadBudget upload_budget{.bytes = 4 << 20, .nanoseconds = 4'000'000};
// What decoded resources may wait for upload at most, unless a single resource is larger: four
// frames' worth. The loader waits when it gets this far ahead.
inline constexpr std::size_t decoded_limit = 16 << 20;
// What models decoded ahead of their turn to be queued may hold before decoders wait, plus the
// model each decoder holds then. The queue already holds four frames' worth; this covers a model
// slow to decode at the head, and loads took as long with it as with 16 MiB.
inline constexpr std::size_t ahead_limit = 4 << 20;

// Moves the camera with the held movement keys. A second of holding a key covers about the
// distance from the eye to its target, so movement feels the same at any zoom. Returns whether
// a key moved it.
bool move_with_keys(scene::OrbitCamera& camera, float seconds);

// Shows a prototype or a map, loading it while frames are drawn: objects appear as their
// resources arrive. A capture waits for the whole scene. In a window: drag with the left button
// to orbit, drag with the right or middle button to slide the view over the ground, scroll to
// zoom, and move with WASD or the arrow keys. Shift moves faster. F11 shows or hides the debug overlay.
void view_scene(const ViewerOptions& options);

// The memory the process holds now and the most it has held, in MiB: committed private memory on
// Windows, resident memory on macOS.
std::pair<double, double> process_memory();
