#pragma once
#include "scene/math.hpp"
#include <array>
#include <span>
#include <vector>

namespace scene {
// A vertex of a corona, lit polygon or particle, in world space.
struct SpriteVertex {
    float position[3];
    float uv[2];
    float colour[4];  // Multiplies the texture.
};

using Colour = std::array<float, 4>;

// Two triangles of a square facing the camera, with the texture upright when angle is 0. right and
// up are the camera's unit axes; angle turns the square about its centre, counter-clockwise as seen.
void add_billboard(std::vector<SpriteVertex>& out, Vec3 centre, float size, float angle, Vec3 right, Vec3 up, const Colour& colour, bool flip_u = false);

// A convex polygon as a fan of triangles in one colour.
void add_polygon(std::vector<SpriteVertex>& out, std::span<const Vec3> points, const Colour& colour);
}
