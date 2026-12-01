#include "scene/camera.hpp"
#include "scene/mesh.hpp"
#include "scene/particles.hpp"
#include "scene/sprite.hpp"
#include "scene/visibility.hpp"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace {
constexpr float aspect = 1.6f;

scene::Frustum view_of(const scene::OrbitCamera& camera) {
    const scene::ClipPlanes planes = scene::clip_planes(camera, {-1000, -1000, -100}, {1000, 1000, 100});
    return scene::frustum(scene::perspective(scene::OrbitCamera::vertical_fov_degrees * std::numbers::pi_v<float> / 180, aspect, planes.near_plane, planes.far_plane) *
                          scene::look_at(camera.eye(), camera.target, {0, 0, 1}));
}

scene::Box box_from(scene::Vec3 low, scene::Vec3 high) { return {.low = low, .high = high}; }

// Rounding can put a point a hair outside; culling's margin of a unit covers it.
bool inside(const scene::Box& box, scene::Vec3 point) {
    for (int axis = 0; axis < 3; ++axis) {
        if (point[axis] < box.low[axis] - 0.01f || point[axis] > box.high[axis] + 0.01f) return false;
    }
    return true;
}

// Moves a point toward the eye, at most half way, as the viewer does for coronas and lit polygons.
scene::Vec3 toward(scene::Vec3 point, scene::Vec3 eye, float units) {
    const scene::Vec3 offset{eye[0] - point[0], eye[1] - point[1], eye[2] - point[2]};
    const float distance = std::sqrt(scene::dot(offset, offset));
    const float step = std::min(units, distance / 2) / distance;
    return {point[0] + offset[0] * step, point[1] + offset[1] * step, point[2] + offset[2] * step};
}
}

TEST_CASE("A box is out of view only when it lies wholly past an edge of the picture or behind the eye") {
    // The eye is at (500, 0, 0) looking toward -X, with +Y on its right.
    const scene::Frustum view = view_of({.target = {0, 0, 0}, .distance = 500, .yaw_degrees = 0, .pitch_degrees = 0});
    const float half_width = 500 * std::tan(scene::OrbitCamera::vertical_fov_degrees * std::numbers::pi_v<float> / 360) * aspect;

    REQUIRE_FALSE(scene::outside(view, box_from({-10, -10, -10}, {10, 10, 10})));
    REQUIRE(scene::outside(view, box_from({510, -10, -10}, {530, 10, 10})));
    // Depth is clamped, not clipped, so what lies between the eye and the near plane, 10 units
    // out, draws, and so does what lies past the far plane.
    REQUIRE_FALSE(scene::outside(view, box_from({494, -1, -1}, {496, 1, 1})));
    REQUIRE_FALSE(scene::outside(view, box_from({-100010, -10, -10}, {-99990, 10, 10})));
    // Flat boxes at the target's distance: past the right edge, across it, within the margin of
    // it, past the left edge, above and below.
    REQUIRE(scene::outside(view, box_from({0, half_width + 3, -10}, {0, half_width + 20, 10})));
    REQUIRE_FALSE(scene::outside(view, box_from({0, half_width - 3, -10}, {0, half_width + 20, 10})));
    REQUIRE_FALSE(scene::outside(view, box_from({0, half_width + 0.5f, -10}, {0, half_width + 20, 10})));
    REQUIRE(scene::outside(view, box_from({0, -half_width - 20, -10}, {0, -half_width - 3, 10})));
    REQUIRE(scene::outside(view, box_from({0, -10, half_width / aspect + 3}, {0, 10, 200})));
    REQUIRE(scene::outside(view, box_from({0, -10, -200}, {0, 10, -half_width / aspect - 3})));
    REQUIRE(scene::outside(view, scene::Box{}));

    // A box turned by a placement holds what it held.
    const scene::Mat4 turned = scene::placement({100, 0, 5}, {0, -1, 0, 1, 0, 0, 0, 0, 1});
    const scene::Box placed = scene::transformed(box_from({0, 0, 0}, {10, 2, 1}), turned);
    REQUIRE(inside(placed, turned.transform_point({10, 2, 1})));
    REQUIRE(inside(placed, turned.transform_point({0, 0, 0})));
    REQUIRE(inside(placed, {100, 0, 5}));
    REQUIRE_FALSE(inside(placed, {110, 0, 5}));
}

TEST_CASE("A particle layer's bounds hold every particle it shows, at any time and seed") {
    content::EffectLayer smoke{};
    smoke.burst = false;
    smoke.birth_rate = 40;
    smoke.max_particles = 200;
    smoke.lifetime = 4;
    smoke.lifetime_variation = 1.5f;
    smoke.delay = 0.5f;
    smoke.prewarm = true;
    smoke.centre = {10, -5, 30};
    smoke.radius = {8, 4, -2};
    smoke.direction = {0.2f, 0, 1};
    smoke.direction_variation = {0.5f, 0.5f, 0.1f};
    smoke.speed.values = {30, 60, 10, -5};
    smoke.speed_variation = 12;
    smoke.gravity = {6, 0, -9};
    smoke.size.values = {20, 70, 45};
    smoke.red.values = smoke.green.values = smoke.blue.values = smoke.alpha.values = {1};
    smoke.rotation_speed = 1.5f;
    smoke.rotation_variation = 0.5f;
    smoke.random_rotation = true;

    const scene::Mat4 world_from_effect = scene::placement({4000, -2500, 120}, {0, -1, 0, 0.8f, 0, -0.6f, 0.6f, 0, 0.8f});
    // Camera axes the squares face along, from a few directions.
    const std::vector<std::pair<scene::Vec3, scene::Vec3>> axes{{{1, 0, 0}, {0, 0, 1}}, {{0, 0.6f, 0.8f}, {0, -0.8f, 0.6f}}, {{0.6f, 0.8f, 0}, {0, 0, 1}}};
    for (const bool world_space : {false, true}) {
        INFO("world space " << world_space);
        smoke.world_space = world_space;
        const scene::Box bounds = scene::effect_layer_bounds(smoke, world_from_effect);
        std::size_t seen = 0, outside = 0;
        for (std::uint32_t seed = 1; seed <= 3; ++seed) {
            for (int step = 0; step <= 120; ++step) {
                for (const scene::Particle& particle : scene::particles_at(smoke, world_from_effect, static_cast<float>(step) / 8, seed)) {
                    for (const auto& [right, up] : axes) {
                        std::vector<scene::SpriteVertex> square;
                        scene::add_billboard(square, particle.position, particle.size, particle.angle, right, up, particle.colour);
                        for (const scene::SpriteVertex& corner : square) outside += inside(bounds, {corner.position[0], corner.position[1], corner.position[2]}) ? 0 : 1;
                    }
                    ++seen;
                }
            }
        }
        REQUIRE(seen > 10'000);
        REQUIRE(outside == 0);
    }
}

TEST_CASE("A light's bounds hold its corona and lit polygons from wherever the eye is") {
    content::PrototypeLight light{};
    light.corona = true;
    light.corona_size = 60;
    light.position = {100, 20, 145};
    light.lit_polygons = {{.colour = 0xFFFF0000u, .points = {{90, 10, 140}, {110, 10, 140}, {110, 30, 150}}}};
    const scene::Mat4 world_from_part = scene::placement({-300, 800, 0}, {0, 1, 0, -1, 0, 0, 0, 0, 1});
    const scene::Box bounds = scene::light_bounds(light, world_from_part);
    const scene::Vec3 position = world_from_part.transform_point(light.position);
    for (const scene::Vec3 eye : {scene::Vec3{2000, 0, 900}, scene::Vec3{position[0] + 10, position[1], position[2] + 5}, scene::Vec3{-500, 820, 140}}) {
        const scene::Vec3 forward = scene::normalized({position[0] - eye[0], position[1] - eye[1], position[2] - eye[2]});
        const scene::Vec3 right = scene::normalized(scene::cross(forward, {0, 0, 1}));
        const scene::Vec3 up = scene::cross(right, forward);
        std::vector<scene::SpriteVertex> square;
        scene::add_billboard(square, toward(position, eye, light.corona_size / 2), light.corona_size, 0, right, up, {1, 1, 1, 1});
        for (const scene::SpriteVertex& corner : square) REQUIRE(inside(bounds, {corner.position[0], corner.position[1], corner.position[2]}));
        for (const std::array<float, 3>& point : light.lit_polygons[0].points) REQUIRE(inside(bounds, toward(world_from_part.transform_point(point), eye, 1)));
    }
}
