#include "scene/visibility.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace scene {
namespace {
float largest_magnitude(const content::EffectCurve& curve) {
    float largest = 0;
    for (const float value : curve.values) largest = std::max(largest, std::abs(value));
    return largest;
}
}

Frustum frustum(const Mat4& clip_from_world) {
    // A point is in view where -w <= x <= w and -w <= y <= w, in front of the eye where w >= 0.
    const auto row = [&](int i) { return std::array<float, 4>{clip_from_world.at(i, 0), clip_from_world.at(i, 1), clip_from_world.at(i, 2), clip_from_world.at(i, 3)}; };
    const std::array<float, 4> x = row(0), y = row(1), w = row(3);
    Frustum result{};
    for (int side = 0; side < 4; ++side) {
        const std::array<float, 4>& edge = side < 2 ? x : y;
        const float sign = side % 2 == 0 ? 1.0f : -1.0f;
        for (int i = 0; i < 4; ++i) result.planes[side][i] = w[i] + sign * edge[i];
    }
    result.planes[4] = w;
    for (std::array<float, 4>& plane : result.planes) {
        const float length = std::sqrt(plane[0] * plane[0] + plane[1] * plane[1] + plane[2] * plane[2]);
        for (float& value : plane) value /= length;
    }
    return result;
}

bool outside(const Frustum& frustum, const Box& box) {
    if (box.empty()) return true;
    Vec3 centre, extent;
    float scale = 0;
    for (int axis = 0; axis < 3; ++axis) {
        centre[axis] = (box.low[axis] + box.high[axis]) / 2;
        extent[axis] = (box.high[axis] - box.low[axis]) / 2;
        scale = std::max(scale, std::abs(centre[axis]) + extent[axis]);
    }
    for (const std::array<float, 4>& plane : frustum.planes) {
        float farthest = plane[3];
        for (int axis = 0; axis < 3; ++axis) farthest += plane[axis] * centre[axis] + std::abs(plane[axis]) * extent[axis];
        if (farthest < -(1 + 1e-4f * (scale + std::abs(plane[3])))) return true;
    }
    return false;
}

Box effect_layer_bounds(const content::EffectLayer& layer, const Mat4& world_from_effect) {
    Box start;
    for (const float side : {-1.0f, 1.0f}) {
        start.add({layer.centre[0] + side * std::abs(layer.radius[0]), layer.centre[1] + side * std::abs(layer.radius[1]),
                   layer.centre[2] + side * std::abs(layer.radius[2])});
    }
    Box box = transformed(start, world_from_effect);
    const float longest = std::max(0.0f, layer.lifetime + std::abs(layer.lifetime_variation));
    const float travel = longest * (largest_magnitude(layer.speed) + std::abs(layer.speed_variation));
    const float corner = largest_magnitude(layer.size) / 2 * std::numbers::sqrt2_v<float>;
    const float fall = longest * longest / 2;
    for (int axis = 0; axis < 3; ++axis) {
        // A unit direction, turned with the effect unless in world axes, moves along an axis by
        // at most the length of the turning matrix's row for it.
        float along = 1, gravity = layer.gravity[axis];
        if (!layer.world_space) {
            along = std::sqrt(world_from_effect.at(axis, 0) * world_from_effect.at(axis, 0) + world_from_effect.at(axis, 1) * world_from_effect.at(axis, 1) +
                              world_from_effect.at(axis, 2) * world_from_effect.at(axis, 2));
            gravity = world_from_effect.at(axis, 0) * layer.gravity[0] + world_from_effect.at(axis, 1) * layer.gravity[1] +
                      world_from_effect.at(axis, 2) * layer.gravity[2];
        }
        const float reach = along * travel + corner;
        box.low[axis] -= reach - std::min(0.0f, gravity * fall);
        box.high[axis] += reach + std::max(0.0f, gravity * fall);
    }
    return box;
}

Box light_bounds(const content::PrototypeLight& light, const Mat4& world_from_part) {
    Box box;
    const Vec3 centre = world_from_part.transform_point(light.position);
    const float reach = std::abs(light.corona_size) / 2 * (1 + std::numbers::sqrt2_v<float>);
    box.add({centre[0] - reach, centre[1] - reach, centre[2] - reach});
    box.add({centre[0] + reach, centre[1] + reach, centre[2] + reach});
    for (const content::LitPolygon& polygon : light.lit_polygons) {
        for (const std::array<float, 3>& point : polygon.points) {
            const Vec3 placed = world_from_part.transform_point(point);
            box.add({placed[0] - 1, placed[1] - 1, placed[2] - 1});
            box.add({placed[0] + 1, placed[1] + 1, placed[2] + 1});
        }
    }
    return box;
}
}
