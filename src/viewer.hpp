#pragma once
#include "scene/light.hpp"
#include "scene/math.hpp"
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

struct ViewerOptions {
    std::string prototype;  // Logical path of a prototype to show, or empty.
    std::string map;        // Logical path of a map to show, or empty.
    std::vector<std::filesystem::path> roots;  // Searched in the order given.
    std::string capture;    // PNG file to write one frame to. Empty opens a window.
    std::uint32_t width = 1280, height = 800;  // Size of a captured frame.
    float yaw = 35, pitch = 25;
    std::optional<scene::Vec3> target;
    std::optional<float> distance;
    float time = 0;         // Seconds into every animation. In a window, time runs on from here.
    std::string animation;  // Played instead of each object's default when set.
    scene::LightSwitches lights;  // Which lights the scene has switched on, and whether it is night.
};

// Shows a prototype or a map, loading it while frames are drawn: objects appear as their
// resources arrive. A capture waits for the whole scene. In a window: drag with the left button
// to orbit, drag with the right or middle button to slide the view over the ground, scroll to
// zoom, and move with WASD or the arrow keys. Shift moves faster.
void view_scene(const ViewerOptions& options);
