#pragma once
#include "scene/light.hpp"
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

// Shows a prototype or a map, loading it while frames are drawn: objects appear as their
// resources arrive. A capture waits for the whole scene. In a window: drag with the left button
// to orbit, drag with the right or middle button to slide the view over the ground, scroll to
// zoom, and move with WASD or the arrow keys. Shift moves faster. F1 shows or hides the debug overlay.
void view_scene(const ViewerOptions& options);
