#pragma once
#include "scene/math.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace scene {
// A camera that looks at a target point from a distance. Z is up; yaw turns the eye about Z and
// pitch lifts it above the horizon.
struct OrbitCamera {
    static constexpr float vertical_fov_degrees = 35;

    Vec3 target{0, 0, 0};
    float distance = 500;
    float yaw_degrees = 35;
    float pitch_degrees = 25;

    Vec3 eye() const {
        const float yaw = radians(yaw_degrees), pitch = radians(pitch_degrees);
        return {target[0] + distance * std::cos(pitch) * std::cos(yaw), target[1] + distance * std::cos(pitch) * std::sin(yaw),
                target[2] + distance * std::sin(pitch)};
    }

    // Unit vectors along the ground: the way the camera faces, and to its right.
    Vec3 forward() const { return {-std::cos(radians(yaw_degrees)), -std::sin(radians(yaw_degrees)), 0}; }
    Vec3 right() const { return {-std::sin(radians(yaw_degrees)), std::cos(radians(yaw_degrees)), 0}; }

    void orbit(float yaw_change_degrees, float pitch_change_degrees) {
        yaw_degrees += yaw_change_degrees;
        pitch_degrees = std::clamp(pitch_degrees + pitch_change_degrees, -89.0f, 89.0f);
    }

    void zoom(float factor) { distance = std::clamp(distance * factor, 1.0f, 1.0e6f); }

    // Moves the target across the ground, in map units.
    void move(float forward_units, float right_units) {
        const Vec3 ahead = forward(), side = right();
        for (int axis = 0; axis < 3; ++axis) target[axis] += ahead[axis] * forward_units + side[axis] * right_units;
    }

    // Moves the target so the ground follows a cursor drag, given in pixels of a viewport of the
    // stated height. Dragging right or down pulls the scene right or toward the viewer.
    void pan(float drag_x, float drag_y, float viewport_height) {
        const float units_per_pixel = 2 * distance * std::tan(radians(vertical_fov_degrees) / 2) / viewport_height;
        // The ground is foreshortened by the pitch, so a vertical drag covers more of it.
        const float steepness = std::max(std::abs(std::sin(radians(pitch_degrees))), 0.25f);
        move(drag_y * units_per_pixel / steepness, -drag_x * units_per_pixel);
    }

private:
    static float radians(float degrees) { return degrees * std::numbers::pi_v<float> / 180; }
};

// Tells a trackpad's two-finger scroll from the notches of a mouse wheel, which arrive as the
// same event. A notch comes as a whole number and a trackpad's scroll in fractions of one. A fast
// scroll passes through whole numbers too, so one that has shown a fraction stays a trackpad's
// while its events, and those of its momentum, keep coming.
struct ScrollSource {
    static constexpr std::uint64_t gap_ns = 250'000'000;

    bool trackpad = false;
    std::uint64_t last_ns = 0;

    // Whether the scroll by (x, y) at the given time comes from a trackpad.
    bool from_trackpad(float x, float y, std::uint64_t time_ns) {
        const bool fraction = x != std::trunc(x) || y != std::trunc(y);
        trackpad = fraction || (trackpad && time_ns - last_ns < gap_ns);
        last_ns = time_ns;
        return trackpad;
    }
};

struct ClipPlanes {
    float near_plane, far_plane;
};

// Clip distances for a scene whose bounds are low and high. The far plane reaches the corner
// farthest from the eye, so zooming in does not cut off what lies behind the target. The near
// plane follows the zoom, which keeps depth precise where the camera is looking. With no bounds
// yet (low above high), the far plane follows the zoom as well.
inline ClipPlanes clip_planes(const OrbitCamera& camera, const Vec3& low, const Vec3& high) {
    const Vec3 eye = camera.eye();
    float farthest_squared = 0;
    for (int axis = 0; axis < 3; ++axis) {
        if (low[axis] > high[axis]) return {camera.distance / 50, camera.distance * 20};
        const float reach = std::max(std::abs(eye[axis] - low[axis]), std::abs(eye[axis] - high[axis]));
        farthest_squared += reach * reach;
    }
    // The margin covers effects that rise a little outside the bounds of the models.
    return {camera.distance / 50, std::max(1.1f * std::sqrt(farthest_squared), camera.distance * 2)};
}
}
