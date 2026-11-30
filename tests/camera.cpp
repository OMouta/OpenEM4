#include "scene/camera.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>

using Catch::Approx;

namespace {
void require_near(const scene::Vec3& actual, const scene::Vec3& expected) {
    for (int axis = 0; axis < 3; ++axis) REQUIRE(actual[axis] == Approx(expected[axis]).margin(0.01));
}
}

TEST_CASE("The orbit camera's eye circles its target with Z up") {
    scene::OrbitCamera camera{.target = {10, 20, 30}, .distance = 100, .yaw_degrees = 0, .pitch_degrees = 0};
    require_near(camera.eye(), {110, 20, 30});
    camera.orbit(90, 0);
    require_near(camera.eye(), {10, 120, 30});
    camera.orbit(0, 200);
    REQUIRE(camera.pitch_degrees == 89);
    REQUIRE(camera.eye()[2] > 129);
    camera.orbit(0, -500);
    REQUIRE(camera.pitch_degrees == -89);
}

TEST_CASE("Moving the camera slides its target over the ground relative to the view") {
    scene::OrbitCamera camera{.target = {0, 0, 5}, .distance = 100, .yaw_degrees = 0, .pitch_degrees = 30};
    // At yaw 0 the eye is on +X looking toward -X, with +Y on its right.
    camera.move(10, 0);
    require_near(camera.target, {-10, 0, 5});
    camera.move(0, 4);
    require_near(camera.target, {-10, 4, 5});

    camera = {.target = {0, 0, 0}, .distance = 100, .yaw_degrees = 90, .pitch_degrees = 30};
    camera.move(10, 4);
    require_near(camera.target, {-4, -10, 0});
}

TEST_CASE("Panning keeps the ground under the cursor") {
    // Looking straight down, a drag across the whole viewport height moves the target by the
    // height of ground the view shows at that distance.
    scene::OrbitCamera camera{.target = {0, 0, 0}, .distance = 1000, .yaw_degrees = 0, .pitch_degrees = 89};
    const float visible = 2 * 1000 * std::tan(scene::OrbitCamera::vertical_fov_degrees * 3.14159265f / 360);

    camera.pan(600, 0, 600);
    require_near(camera.target, {0, -visible, 0});  // Dragging right pulls the scene right.
    camera.target = {0, 0, 0};
    camera.pan(0, 600, 600);
    REQUIRE(camera.target[0] == Approx(-visible).epsilon(0.01));  // Dragging down pulls it nearer.
    REQUIRE(camera.target[1] == Approx(0).margin(0.01));

    SECTION("a shallow view covers more ground for the same drag, up to a limit") {
        camera = {.target = {0, 0, 0}, .distance = 1000, .yaw_degrees = 0, .pitch_degrees = 30};
        camera.pan(0, 600, 600);
        REQUIRE(camera.target[0] == Approx(-visible * 2).epsilon(0.01));
        camera = {.target = {0, 0, 0}, .distance = 1000, .yaw_degrees = 0, .pitch_degrees = 1};
        camera.pan(0, 600, 600);
        REQUIRE(camera.target[0] == Approx(-visible * 4).epsilon(0.01));
    }
}

TEST_CASE("Zoom stays within limits") {
    scene::OrbitCamera camera;
    camera.distance = 2;
    camera.zoom(0.1f);
    REQUIRE(camera.distance == 1);
    camera.zoom(1.0e9f);
    REQUIRE(camera.distance == 1.0e6f);
}
