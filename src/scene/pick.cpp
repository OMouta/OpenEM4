#include "scene/pick.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace scene {
namespace {
// The camera's axes as ModelView::draw takes them, and the tangent of half its vertical field.
struct View {
    Vec3 eye, forward, right, up;
    float tangent;
};

View view_of(const OrbitCamera& camera) {
    View view{.eye = camera.eye(), .forward = {}, .right = {}, .up = {}, .tangent = std::tan(OrbitCamera::vertical_fov_degrees * std::numbers::pi_v<float> / 360)};
    view.forward = normalized(camera.target - view.eye);
    view.right = normalized(cross(view.forward, {0, 0, 1}));
    view.up = cross(view.right, view.forward);
    return view;
}
}

Ray pixel_ray(const OrbitCamera& camera, float width, float height, float x, float y) {
    const View view = view_of(camera);
    // Clip space runs from -1 at the left and bottom edges to 1 at the right and top.
    const float across = (2 * x / width - 1) * view.tangent * width / height;
    const float up = (1 - 2 * y / height) * view.tangent;
    Vec3 direction;
    for (int axis = 0; axis < 3; ++axis) direction[axis] = view.forward[axis] + view.right[axis] * across + view.up[axis] * up;
    return {.origin = view.eye, .direction = normalized(direction)};
}

std::optional<std::array<float, 2>> pixel_of(const OrbitCamera& camera, float width, float height, Vec3 point) {
    const View view = view_of(camera);
    const Vec3 offset = point - view.eye;
    const float depth = dot(offset, view.forward);
    if (depth <= 0) return std::nullopt;
    const float across = dot(offset, view.right) / depth / (view.tangent * width / height);
    const float up = dot(offset, view.up) / depth / view.tangent;
    return std::array<float, 2>{(across + 1) / 2 * width, (1 - up) / 2 * height};
}

std::optional<float> enters(const Ray& ray, const Box& box) {
    if (box.empty()) return std::nullopt;
    float near = 0, far = std::numeric_limits<float>::infinity();
    for (int axis = 0; axis < 3; ++axis) {
        if (ray.direction[axis] == 0) {
            if (ray.origin[axis] < box.low[axis] || ray.origin[axis] > box.high[axis]) return std::nullopt;
            continue;
        }
        float first = (box.low[axis] - ray.origin[axis]) / ray.direction[axis];
        float second = (box.high[axis] - ray.origin[axis]) / ray.direction[axis];
        if (first > second) std::swap(first, second);
        near = std::max(near, first);
        far = std::min(far, second);
        if (near > far) return std::nullopt;
    }
    return near;
}

std::optional<std::size_t> smallest_box(const Ray& ray, std::span<const Box> boxes) {
    std::optional<std::size_t> smallest;
    float least = std::numeric_limits<float>::infinity();
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const Box& box = boxes[i];
        if (box.empty() || !enters(ray, box)) continue;
        const float volume = (box.high[0] - box.low[0]) * (box.high[1] - box.low[1]) * (box.high[2] - box.low[2]);
        if (volume >= least) continue;
        least = volume;
        smallest = i;
    }
    return smallest;
}

std::optional<Vec3> ground_hit(const Ray& ray, const std::function<float(float x, float y)>& height, float reach, float step) {
    const auto at = [&](float distance) {
        return Vec3{ray.origin[0] + ray.direction[0] * distance, ray.origin[1] + ray.direction[1] * distance, ray.origin[2] + ray.direction[2] * distance};
    };
    const auto above = [&](float distance) {
        const Vec3 point = at(distance);
        return point[2] >= height(point[0], point[1]);
    };
    bool was_above = above(0);
    for (float last = 0; last < reach;) {
        const float next = std::min(last + step, reach);
        if (was_above && !above(next)) {
            float low = last, high = next;
            for (float middle = (low + high) / 2; high - low > 0.01f && middle != low && middle != high; middle = (low + high) / 2) {
                (above(middle) ? low : high) = middle;
            }
            const Vec3 point = at(high);
            return Vec3{point[0], point[1], height(point[0], point[1])};
        }
        was_above = above(next);
        last = next;
    }
    return std::nullopt;
}
}
