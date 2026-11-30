#include "scene/sprite.hpp"
#include <cmath>

namespace scene {
namespace {
SpriteVertex vertex(Vec3 position, float u, float v, const Colour& colour) {
    return {.position = {position[0], position[1], position[2]}, .uv = {u, v}, .colour = {colour[0], colour[1], colour[2], colour[3]}};
}
}

void add_billboard(std::vector<SpriteVertex>& out, Vec3 centre, float size, float angle, Vec3 right, Vec3 up, const Colour& colour, bool flip_u) {
    const float half = size / 2, c = std::cos(angle), s = std::sin(angle);
    // Corners counter-clockwise from the bottom left; the texture's first row is at the top.
    constexpr float corners[4][2]{{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    SpriteVertex quad[4];
    for (int i = 0; i < 4; ++i) {
        const float x = (c * corners[i][0] - s * corners[i][1]) * half, y = (s * corners[i][0] + c * corners[i][1]) * half;
        const float u = (corners[i][0] + 1) / 2;
        quad[i] = vertex({centre[0] + right[0] * x + up[0] * y, centre[1] + right[1] * x + up[1] * y, centre[2] + right[2] * x + up[2] * y},
                         flip_u ? 1 - u : u, (1 - corners[i][1]) / 2, colour);
    }
    for (const int i : {0, 1, 2, 0, 2, 3}) out.push_back(quad[i]);
}

void add_polygon(std::vector<SpriteVertex>& out, std::span<const Vec3> points, const Colour& colour) {
    for (std::size_t i = 2; i < points.size(); ++i) {
        for (const std::size_t corner : {std::size_t{0}, i - 1, i}) out.push_back(vertex(points[corner], 0.5f, 0.5f, colour));
    }
}
}
