#include "game/navigation.hpp"
#include "scene/camera.hpp"
#include "scene/pick.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

using Catch::Approx;

namespace {
scene::Vec3 along(const scene::Ray& ray, float distance) {
    return {ray.origin[0] + ray.direction[0] * distance, ray.origin[1] + ray.direction[1] * distance, ray.origin[2] + ray.direction[2] * distance};
}

scene::Box box(scene::Vec3 low, scene::Vec3 high) { return {.low = low, .high = high}; }
}

TEST_CASE("A point of the picture and the ray through it agree with the projection the scene draws with") {
    const scene::OrbitCamera camera{.target = {-700, 1100, -782}, .distance = 3000, .yaw_degrees = 35, .pitch_degrees = 55};
    constexpr float width = 1280, height = 800;
    // As ModelView::draw builds it; the clip planes do not move a point across the picture.
    const scene::Mat4 clip_from_world = scene::perspective(scene::OrbitCamera::vertical_fov_degrees * std::numbers::pi_v<float> / 180, width / height, 60, 100000) *
                                        scene::look_at(camera.eye(), camera.target, {0, 0, 1});
    for (const auto& [x, y] : std::vector<std::array<float, 2>>{{640, 400}, {0, 0}, {1279, 799}, {100, 700}, {1000, 50}}) {
        const scene::Ray ray = pixel_ray(camera, width, height, x, y);
        REQUIRE(scene::dot(ray.direction, ray.direction) == Approx(1).epsilon(1e-5));
        const scene::Vec3 point = along(ray, 2500);
        // Clip space: x and y over w from -1 to 1, y up.
        const scene::Mat4& m = clip_from_world;
        float clip[4];
        for (int row = 0; row < 4; ++row) clip[row] = m.at(row, 0) * point[0] + m.at(row, 1) * point[1] + m.at(row, 2) * point[2] + m.at(row, 3);
        REQUIRE((clip[0] / clip[3] + 1) / 2 * width == Approx(x).margin(0.05));
        REQUIRE((1 - clip[1] / clip[3]) / 2 * height == Approx(y).margin(0.05));
        const auto shown = scene::pixel_of(camera, width, height, point);
        REQUIRE(shown);
        REQUIRE((*shown)[0] == Approx(x).margin(0.05));
        REQUIRE((*shown)[1] == Approx(y).margin(0.05));
    }
    // The middle of the picture looks at the target; a point behind the eye shows nowhere.
    const scene::Ray middle = pixel_ray(camera, width, height, width / 2, height / 2);
    const scene::Vec3 target = along(middle, camera.distance);
    for (int axis = 0; axis < 3; ++axis) REQUIRE(target[axis] == Approx(camera.target[axis]).margin(0.1));
    REQUIRE_FALSE(scene::pixel_of(camera, width, height, along(middle, -10)));
}

TEST_CASE("A point of the window picks what the scene draws there at any size and pixel density") {
    // The mouse and picking count in window units; the scene draws at the frame's pixels, which
    // are density times as many, as on a display of high pixel density.
    const scene::OrbitCamera camera{.target = {-700, 1100, -782}, .distance = 3000, .yaw_degrees = 35, .pitch_degrees = 55};
    struct Window {
        float width, height, density;
    };
    for (const Window window : {Window{1280, 800, 1}, Window{800, 600, 1}, Window{1024, 768, 2}, Window{1600, 900, 1.25f}}) {
        const float pixels_wide = window.width * window.density, pixels_high = window.height * window.density;
        // As ModelView::draw builds it at the frame's pixels.
        const scene::Mat4 clip_from_world = scene::perspective(scene::OrbitCamera::vertical_fov_degrees * std::numbers::pi_v<float> / 180, pixels_wide / pixels_high, 60, 100000) *
                                            scene::look_at(camera.eye(), camera.target, {0, 0, 1});
        const std::array<float, 2> points[]{{window.width / 2, window.height / 2}, {10, 10}, {window.width - 1, window.height - 1}, {window.width * 0.3f, window.height * 0.8f}};
        for (const auto& [x, y] : points) {
            const scene::Vec3 point = along(pixel_ray(camera, window.width, window.height, x, y), 2500);
            const scene::Mat4& m = clip_from_world;
            float clip[4];
            for (int row = 0; row < 4; ++row) clip[row] = m.at(row, 0) * point[0] + m.at(row, 1) * point[1] + m.at(row, 2) * point[2] + m.at(row, 3);
            REQUIRE((clip[0] / clip[3] + 1) / 2 * pixels_wide == Approx(x * window.density).margin(0.05));
            REQUIRE((1 - clip[1] / clip[3]) / 2 * pixels_high == Approx(y * window.density).margin(0.05));
        }
    }
}

TEST_CASE("A ray picks the boxes it enters, the smallest first") {
    using Picked = std::vector<std::size_t>;
    // A yard: a crane's boom whose box spans it, a vehicle under the boom, a person at the
    // vehicle's end partly inside its box, and a part without a mesh, whose box is empty.
    const std::vector<scene::Box> boxes{box({-1000, -1000, 0}, {1000, 1000, 1000}), box({0, 200, 0}, {400, 300, 250}), box({380, 230, 0}, {420, 270, 180}),
                                        scene::Box{}};
    const scene::Ray ray{.origin = {-1500, 250, 100}, .direction = {1, 0, 0}};
    REQUIRE(*scene::enters(ray, boxes[0]) == Approx(500));
    REQUIRE(*scene::enters(ray, boxes[1]) == Approx(1500));
    REQUIRE(*scene::enters(ray, boxes[2]) == Approx(1880));
    // Along y = 250 the ray passes through the boom's box, the vehicle's and the person's: the
    // person's is the smallest, though the farthest.
    REQUIRE(scene::smallest_first(ray, boxes) == Picked{2, 1, 0});
    // From above the vehicle's middle, only the boom's box and the vehicle's are in the way.
    REQUIRE(scene::smallest_first({.origin = {200, 250, 2000}, .direction = {0, 0, -1}}, boxes) == Picked{1, 0});
    // Out in the yard only the boom's, and past the side of everything nothing.
    REQUIRE(scene::smallest_first({.origin = {-500, -500, 2000}, .direction = {0, 0, -1}}, boxes) == Picked{0});
    REQUIRE(scene::smallest_first({.origin = {-1500, 1500, 100}, .direction = {1, 0, 0}}, boxes).empty());
    // A ray that starts inside a box enters it at once; one that points away misses it.
    REQUIRE(*scene::enters({.origin = {20, 250, 90}, .direction = {0, 1, 0}}, boxes[1]) == 0);
    REQUIRE_FALSE(scene::enters({.origin = {-500, 250, 90}, .direction = {-1, 0, 0}}, boxes[1]));
    // A slanted ray from a camera finds the person its pixel shows.
    const scene::OrbitCamera camera{.target = {400, 250, 90}, .distance = 2000, .yaw_degrees = 180, .pitch_degrees = 40};
    const auto shown = scene::pixel_of(camera, 1280, 800, {400, 250, 90});
    REQUIRE(shown);
    REQUIRE(scene::smallest_first(scene::pixel_ray(camera, 1280, 800, (*shown)[0], (*shown)[1]), boxes).front() == 2);
}

TEST_CASE("A point of the picture finds the ground under it, flat or sloped") {
    constexpr float width = 1280, height = 800;
    SECTION("flat, as mission 01's ground at z -782") {
        const scene::OrbitCamera camera{.target = {-700, 1100, -782}, .distance = 3000, .yaw_degrees = 35, .pitch_degrees = 55};
        const auto flat = [](float, float) { return -782.0f; };
        const auto hit = scene::ground_hit(scene::pixel_ray(camera, width, height, width / 2, height / 2), flat, 60000);
        REQUIRE(hit);
        REQUIRE((*hit)[0] == Approx(-700).margin(0.05));
        REQUIRE((*hit)[1] == Approx(1100).margin(0.05));
        REQUIRE((*hit)[2] == -782.0f);
        // The top edge's ray meets the ground about 4,000 units out, past a reach of 2,000; a ray
        // pointing up never meets it.
        REQUIRE(scene::ground_hit(scene::pixel_ray(camera, width, height, width / 2, 0), flat, 5000));
        REQUIRE_FALSE(scene::ground_hit(scene::pixel_ray(camera, width, height, width / 2, 0), flat, 2000));
        REQUIRE_FALSE(scene::ground_hit({.origin = {0, 0, 0}, .direction = {0, 0, 1}}, flat, 60000));
    }
    SECTION("a slope from a height grid, clicked where a point of it shows") {
        // Three samples a side over the map's 32,768 units: the ground rises 2,048 units from the
        // left edge to the middle and stays level beyond.
        const game::Heights heights{3, 3, {32512, 65280, 65280, 32512, 65280, 65280, 32512, 65280, 65280}};
        const auto ground = [&](float x, float y) { return game::ground_height(heights, x, y); };
        const scene::OrbitCamera camera{.target = {-4000, 0, 0}, .distance = 6000, .yaw_degrees = 200, .pitch_degrees = 30};
        for (const auto& [x, y] : std::vector<std::array<float, 2>>{{-4000, 0}, {-8000, 500}, {-1000, -800}, {2000, 300}}) {
            const scene::Vec3 point{x, y, ground(x, y)};
            const auto shown = scene::pixel_of(camera, width, height, point);
            REQUIRE(shown);
            const auto hit = scene::ground_hit(scene::pixel_ray(camera, width, height, (*shown)[0], (*shown)[1]), ground, 120000);
            REQUIRE(hit);
            REQUIRE((*hit)[0] == Approx(x).margin(0.5));
            REQUIRE((*hit)[1] == Approx(y).margin(0.5));
            REQUIRE((*hit)[2] == Approx(point[2]).margin(0.5));
        }
    }
}
