#pragma once
#include "scene/camera.hpp"
#include "scene/math.hpp"
#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <vector>

// What lies under a point of the picture: rays from the eye as ModelView::draw projects the
// camera, the boxes they enter and the ground they meet.
namespace scene {
struct Ray {
    Vec3 origin;
    Vec3 direction;  // Of length 1.
};

// The ray through the point (x, y) of a picture width by height, x to the right and y down from
// its top left corner, in any unit the size is given in.
Ray pixel_ray(const OrbitCamera& camera, float width, float height, float x, float y);
// Where a point of the world shows in that picture, or nothing for one level with or behind the eye.
std::optional<std::array<float, 2>> pixel_of(const OrbitCamera& camera, float width, float height, Vec3 point);

// How far along a ray it enters a box, 0 if it starts inside, or nothing if it misses.
std::optional<float> enters(const Ray& ray, const Box& box);
// The boxes a ray enters, by their index, the smallest by volume first. Empty boxes are passed
// over; boxes the same size keep their order. Picking goes by size rather than by distance
// because boxes are loose: a vehicle's covers the persons beside it, and mission 01's crane's
// spans the yard with its vehicles and the plank. How the original picks is not known.
std::vector<std::size_t> smallest_first(const Ray& ray, std::span<const Box> boxes);

// The first point within reach of a ray's origin where it meets the ground, whose height at (x, y)
// is height(x, y), or nothing. The ray is followed in steps of step units, and the step that goes
// from above the ground to below it is halved until the point is within a hundredth of a unit.
std::optional<Vec3> ground_hit(const Ray& ray, const std::function<float(float x, float y)>& height, float reach, float step = 16);
}
