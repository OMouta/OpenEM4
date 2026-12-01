#include "scene/batch.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <set>
#include <utility>

namespace scene {
namespace {
constexpr float cell_size = 512;
// A box over more cells than this is listed apart and checked against every surface.
constexpr double most_cells = 4096;

bool overlap(const Box& a, const Box& b) {
    for (int axis = 0; axis < 3; ++axis) {
        if (a.high[axis] < b.low[axis] || b.high[axis] < a.low[axis]) return false;
    }
    return true;
}

std::uint64_t cell_key(std::int64_t x, std::int64_t y) { return static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 32 | static_cast<std::uint32_t>(y); }
}

void SurfaceBatches::add(const SurfaceKey& key, const Box& bounds) {
    const auto surface = static_cast<std::uint32_t>(boxes_.size());
    Box box = bounds;
    for (int axis = 0; axis < 3; ++axis) {
        box.low[axis] -= reach_ / 2;
        box.high[axis] += reach_ / 2;
    }
    const double x0 = std::floor(box.low[0] / cell_size), x1 = std::floor(box.high[0] / cell_size);
    const double y0 = std::floor(box.low[1] / cell_size), y1 = std::floor(box.high[1] / cell_size);
    const bool large = !((x1 - x0 + 1) * (y1 - y0 + 1) <= most_cells);  // Also when not a number.

    // The batches of surfaces placed before within reach, and the newest of them.
    ++mark_;
    std::vector<std::uint32_t> before;
    std::int64_t newest = -1;
    const auto visit = [&](const std::vector<std::uint32_t>& surfaces) {
        for (const std::uint32_t other : surfaces) {
            if (surface_mark_[other] == mark_) continue;
            surface_mark_[other] = mark_;
            if (!overlap(box, boxes_[other])) continue;
            const std::uint32_t batch = batch_of_[other];
            newest = std::max<std::int64_t>(newest, batch);
            if (batch_mark_[batch] == mark_) continue;
            batch_mark_[batch] = mark_;
            before.push_back(batch);
        }
    };
    visit(large_);
    if (large) {
        for (const auto& [cell, surfaces] : cells_) visit(surfaces);
    } else {
        for (double x = x0; x <= x1; ++x) {
            for (double y = y0; y <= y1; ++y) {
                if (const auto found = cells_.find(cell_key(static_cast<std::int64_t>(x), static_cast<std::int64_t>(y))); found != cells_.end()) visit(found->second);
            }
        }
    }

    // The surface joins the newest batch of its key unless a surface within reach was placed in a
    // batch made after it, which this batch would then have to come both before and after.
    std::uint32_t batch;
    const auto found = newest_.find(key);
    if (found != newest_.end() && found->second >= newest) {
        batch = found->second;
    } else {
        batch = static_cast<std::uint32_t>(batches_.size());
        batches_.push_back({.key = key, .surfaces = {}});
        after_.emplace_back();
        batch_mark_.push_back(0);
        newest_[key] = batch;
    }
    batches_[batch].surfaces.push_back(surface);
    for (const std::uint32_t earlier : before) {
        if (earlier != batch) after_[earlier].push_back(batch);
    }

    boxes_.push_back(box);
    batch_of_.push_back(batch);
    surface_mark_.push_back(0);
    if (large) {
        large_.push_back(surface);
    } else {
        for (double x = x0; x <= x1; ++x) {
            for (double y = y0; y <= y1; ++y) cells_[cell_key(static_cast<std::int64_t>(x), static_cast<std::int64_t>(y))].push_back(surface);
        }
    }
    ordered_ = false;
}

void SurfaceBatches::clear() {
    batches_.clear();
    after_.clear();
    newest_.clear();
    boxes_.clear();
    batch_of_.clear();
    cells_.clear();
    large_.clear();
    surface_mark_.clear();
    batch_mark_.clear();
    order_.clear();
    ordered_ = true;
}

const std::vector<std::uint32_t>& SurfaceBatches::order() {
    if (ordered_) return order_;
    // Each batch is drawn once the batches it must follow have been, by key, keeping the pipeline
    // and texture of the last where it can. Batches only ever follow batches made before them, so
    // every batch is drawn.
    std::vector<std::uint32_t> waiting(batches_.size());
    for (const std::vector<std::uint32_t>& later : after_) {
        for (const std::uint32_t batch : later) ++waiting[batch];
    }
    std::set<std::pair<SurfaceKey, std::uint32_t>> ready;
    for (std::uint32_t batch = 0; batch < batches_.size(); ++batch) {
        if (waiting[batch] == 0) ready.emplace(batches_[batch].key, batch);
    }
    order_.clear();
    while (!ready.empty()) {
        // The first ready batch with the last one's pipeline and texture, else its pipeline, else
        // the first ready.
        auto next = ready.begin();
        if (!order_.empty()) {
            const SurfaceKey& last = batches_[order_.back()].key;
            const SurfaceKey same_texture{.blend = last.blend, .two_sided = last.two_sided, .texture = last.texture, .clamp = false, .vertices = 0, .indices = 0, .first_index = 0, .index_count = 0};
            const SurfaceKey same_pipeline{.blend = last.blend, .two_sided = last.two_sided, .texture = 0, .clamp = false, .vertices = 0, .indices = 0, .first_index = 0, .index_count = 0};
            if (const auto found = ready.lower_bound({same_texture, 0});
                found != ready.end() && found->first.blend == last.blend && found->first.two_sided == last.two_sided && found->first.texture == last.texture) {
                next = found;
            } else if (const auto pipeline = ready.lower_bound({same_pipeline, 0});
                       pipeline != ready.end() && pipeline->first.blend == last.blend && pipeline->first.two_sided == last.two_sided) {
                next = pipeline;
            }
        }
        const std::uint32_t batch = next->second;
        ready.erase(next);
        order_.push_back(batch);
        for (const std::uint32_t later : after_[batch]) {
            if (--waiting[later] == 0) ready.emplace(batches_[later].key, later);
        }
    }
    ordered_ = true;
    return order_;
}

float depth_step(const ClipPlanes& planes, float distance) {
    // Depth is f / (f - n) * (1 - n / d), which changes by f n / ((f - n) d^2) a unit of distance.
    // Eight steps leave room for rounding where the GPU works depth out.
    const double near = planes.near_plane, far = planes.far_plane, d = distance;
    return static_cast<float>(8.0 / (1 << 24) * (far - near) * d * d / (far * near));
}

InstanceData instance_data(const Mat4& clip_from_world, const Mat4& world_from_model) {
    InstanceData data{};
    const Mat4 clip_from_model = clip_from_world * world_from_model;
    std::ranges::copy(clip_from_model.m, data.clip_from_model);
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 3; ++row) data.world_rotation[column * 3 + row] = world_from_model.at(row, column);
    }
    return data;
}
}
