#include "scene/batch.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <vector>

namespace {
scene::SurfaceKey key(std::size_t texture, std::size_t mesh = 0, scene::Blend blend = scene::Blend::opaque) {
    return {.blend = blend, .two_sided = false, .texture = texture, .clamp = false, .vertices = mesh, .indices = mesh, .first_index = 0, .index_count = 3};
}

// A box ten units wide centred at x.
scene::Box at(float x) { return {.low = {x - 5, -5, 0}, .high = {x + 5, 5, 10}}; }

// The keys' textures in draw order, with each batch's surfaces.
std::vector<std::pair<std::size_t, std::vector<std::uint32_t>>> drawn(scene::SurfaceBatches& batches) {
    std::vector<std::pair<std::size_t, std::vector<std::uint32_t>>> result;
    for (const std::uint32_t number : batches.order()) result.emplace_back(batches.batches()[number].key.texture, batches.batches()[number].surfaces);
    return result;
}
}

TEST_CASE("Surfaces with one key draw as one batch in the order placed, and batches apart draw by key") {
    scene::SurfaceBatches batches(16);
    batches.add(key(2), at(0));
    batches.add(key(1), at(1000));
    batches.add(key(2), at(2000));
    batches.add(key(0, 0, scene::Blend::alpha_test), at(3000));
    batches.add(key(1), at(4000));
    REQUIRE(drawn(batches) == std::vector<std::pair<std::size_t, std::vector<std::uint32_t>>>{{1, {1, 4}}, {2, {0, 2}}, {0, {3}}});
    batches.clear();
    REQUIRE(batches.order().empty());
}

TEST_CASE("Surfaces within reach of each other keep the order they were placed in") {
    scene::SurfaceBatches batches(16);
    batches.add(key(2), at(0));
    batches.add(key(1), at(0));    // Over the first: drawn after it despite its key.
    batches.add(key(2), at(500));  // Apart from both: joins the first batch.
    batches.add(key(2), at(14));   // Within reach of the second, placed after the first batch was made.
    batches.add(key(1), at(530));  // Beyond reach of the third: joins the second batch.
    REQUIRE(drawn(batches) == std::vector<std::pair<std::size_t, std::vector<std::uint32_t>>>{{2, {0, 2}}, {1, {1, 4}}, {2, {3}}});

    SECTION("a box over more of the ground than the grid lists is still met") {
        scene::SurfaceBatches wide(16);
        wide.add(key(5), {.low = {-1e7f, -1e7f, -1}, .high = {1e7f, 1e7f, 0}});
        wide.add(key(1), at(123'456));
        wide.add(key(5), at(-300'000));
        REQUIRE(drawn(wide) == std::vector<std::pair<std::size_t, std::vector<std::uint32_t>>>{{5, {0, 2}}, {1, {1}}});
    }
}

TEST_CASE("Batches free to go keep the last one's texture before taking a lower key") {
    scene::SurfaceBatches batches(16);
    batches.add(key(5, 1), at(0));
    batches.add(key(2, 2), at(1000));
    batches.add(key(5, 3), at(2000));
    batches.add(key(1, 4), at(0));  // Must follow the first.
    REQUIRE(drawn(batches) == std::vector<std::pair<std::size_t, std::vector<std::uint32_t>>>{{2, {1}}, {5, {0}}, {5, {2}}, {1, {3}}});
}

TEST_CASE("A depth step grows with the square of the distance and shrinks with the near plane") {
    const scene::ClipPlanes planes{.near_plane = 10, .far_plane = 10'000};
    REQUIRE(scene::depth_step(planes, 1000) == Catch::Approx(8.0 / (1 << 24) * 9990 * 1e6 / 1e5));
    REQUIRE(scene::depth_step(planes, 2000) == Catch::Approx(4 * scene::depth_step(planes, 1000)));
    REQUIRE(scene::depth_step({.near_plane = 1, .far_plane = 10'000}, 1000) > 9 * scene::depth_step(planes, 1000));
}

TEST_CASE("An instance carries clip from model as the CPU multiplies it, and the placement's rotation") {
    scene::Mat4 clip_from_world, world_from_model;
    for (int i = 0; i < 16; ++i) {
        clip_from_world.m[i] = 0.25f * static_cast<float>(i) - 1.5f;
        world_from_model.m[i] = static_cast<float>(i * i % 7) / 3;
    }
    const scene::InstanceData data = scene::instance_data(clip_from_world, world_from_model);
    const scene::Mat4 product = clip_from_world * world_from_model;
    for (int i = 0; i < 16; ++i) REQUIRE(data.clip_from_model[i] == product.m[i]);
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 3; ++row) REQUIRE(data.world_rotation[column * 3 + row] == world_from_model.at(row, column));
    }
}
