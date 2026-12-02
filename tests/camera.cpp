#include "scene/camera.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdint>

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

TEST_CASE("A scroll in fractions is a trackpad's until its events stop, and whole notches are a wheel's") {
    constexpr std::uint64_t ms = 1'000'000;
    scene::ScrollSource scroll;
    REQUIRE_FALSE(scroll.from_trackpad(0, 1, 0));
    REQUIRE_FALSE(scroll.from_trackpad(0, -3, 10 * ms));
    REQUIRE(scroll.from_trackpad(0, 0.3f, 1000 * ms));
    REQUIRE(scroll.from_trackpad(-0.1f, 0, 1010 * ms));
    // A fast scroll reaches whole numbers, and its momentum runs on after the fingers lift.
    REQUIRE(scroll.from_trackpad(0, 2, 1020 * ms));
    REQUIRE(scroll.from_trackpad(1, 0, 1260 * ms));
    // After a pause a whole number is a notch again.
    REQUIRE_FALSE(scroll.from_trackpad(0, 1, 1510 * ms));
    REQUIRE_FALSE(scroll.from_trackpad(0, 1, 1520 * ms));
}

TEST_CASE("The far plane reaches the whole scene however far the camera zooms in") {
    const scene::Vec3 low{-16000, -16000, -800}, high{16000, 16000, 200};
    scene::OrbitCamera camera{.target = {0, 0, -780}, .distance = 120, .yaw_degrees = 0, .pitch_degrees = 10};

    // Zoomed in on the middle of a map, the far plane used to sit 20 times the zoom distance away.
    const scene::ClipPlanes close = scene::clip_planes(camera, low, high);
    REQUIRE(close.near_plane == Approx(2.4f));
    const scene::Vec3 eye = camera.eye();
    for (int corner = 0; corner < 8; ++corner) {
        const scene::Vec3 point{(corner & 1) ? high[0] : low[0], (corner & 2) ? high[1] : low[1], (corner & 4) ? high[2] : low[2]};
        const float distance = std::sqrt((point[0] - eye[0]) * (point[0] - eye[0]) + (point[1] - eye[1]) * (point[1] - eye[1]) +
                                         (point[2] - eye[2]) * (point[2] - eye[2]));
        REQUIRE(close.far_plane > distance);
    }

    // From outside the scene it still reaches the far side.
    camera.distance = 100000;
    REQUIRE(scene::clip_planes(camera, low, high).far_plane > 100000 + 16000);

    // Before anything is placed there are no bounds to reach.
    const scene::ClipPlanes empty = scene::clip_planes(camera, {1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f});
    REQUIRE(empty.far_plane == Approx(camera.distance * 20));
}
