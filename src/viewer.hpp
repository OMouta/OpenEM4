#pragma once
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
};

// Shows a prototype or a map. In a window, drag to orbit and scroll to zoom.
void view_scene(const ViewerOptions& options);
