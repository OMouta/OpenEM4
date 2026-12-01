#pragma once
#include "scene/camera.hpp"
#include "scene/material.hpp"
#include "scene/math.hpp"
#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
#include <unordered_map>
#include <vector>

namespace scene {
// What an opaque or cut-out surface draws with: its pipeline, texture and the run of a mesh's
// indices. Keys order by blend and sidedness, which pick the pipeline, then texture, then mesh.
struct SurfaceKey {
    Blend blend;
    bool two_sided;
    std::size_t texture;  // A number the scene gave it.
    bool clamp;
    std::size_t vertices, indices;  // Buffer numbers.
    std::uint32_t first_index, index_count;

    auto operator<=>(const SurfaceKey&) const = default;
};

// Opaque and cut-out surfaces gathered into instanced draws, one a batch of surfaces with one key.
//
// Where two surfaces cover a pixel at exactly the same depth, the depth test keeps the one drawn
// first. Surfaces can only do that within a depth step of each other, so those whose boxes come
// within reach of each other keep the order they were placed in: in one batch as its instances, or
// in batches drawn one after the other. Batches are otherwise drawn in key order. A view whose
// depth steps span reach or more must draw in the order placed instead (depth_step).
class SurfaceBatches {
public:
    explicit SurfaceBatches(float reach) : reach_(reach) {}

    // Adds a surface placed after every surface added so far. Surfaces are numbered from 0 in the
    // order added.
    void add(const SurfaceKey& key, const Box& bounds);
    void clear();
    float reach() const { return reach_; }

    struct Batch {
        SurfaceKey key;
        std::vector<std::uint32_t> surfaces;  // In the order placed.
    };
    // In the order made.
    const std::vector<Batch>& batches() const { return batches_; }
    // Batch numbers in draw order: each after every batch with a surface placed before one of its
    // own and within reach of it, otherwise by key.
    const std::vector<std::uint32_t>& order();

private:
    float reach_;
    std::vector<Batch> batches_;
    std::vector<std::vector<std::uint32_t>> after_;  // By batch: batches drawn after it, perhaps repeated.
    std::map<SurfaceKey, std::uint32_t> newest_;     // The batch made last for each key.
    // Each surface's box grown by half the reach, and its batch.
    std::vector<Box> boxes_;
    std::vector<std::uint32_t> batch_of_;
    // Surfaces by the cells of a square grid over the ground their boxes cover, and those
    // covering too many cells to list.
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> cells_;
    std::vector<std::uint32_t> large_;
    // Marks of the last surface added, to visit each surface and batch once.
    std::vector<std::uint32_t> surface_mark_, batch_mark_;
    std::uint32_t mark_ = 0;
    std::vector<std::uint32_t> order_;
    bool ordered_ = true;
};

// The distance along a ray that a few steps of depth can span at a distance from the eye, with
// depth from 0 at the near plane to 1 at the far plane kept to 24 bits near 1, as both depth
// formats keep it. Surfaces farther apart along a ray never meet at one depth value.
float depth_step(const ClipPlanes& planes, float distance);

// One instance as the model vertex shader reads it: clip from model as the CPU multiplies it,
// which the shader applies as given, and the columns of world from model's rotation for normals.
// Multiplying the view and the placement on the GPU instead rounds differently and moves pixels
// where surfaces nearly meet.
struct InstanceData {
    float clip_from_model[16];
    float world_rotation[9];
};
InstanceData instance_data(const Mat4& clip_from_world, const Mat4& world_from_model);
}
