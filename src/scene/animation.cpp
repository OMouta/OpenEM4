#include "scene/animation.hpp"
#include "content/error.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <utility>

namespace scene {
namespace {
using Rows = std::array<float, 12>;  // The first three rows of a 4x4 matrix.

struct Quaternion {
    float w, x, y, z;
};

// The rotation of a matrix whose upper 3x3 part is orthonormal with determinant 1.
Quaternion rotation_of(const Rows& m) {
    const float trace = m[0] + m[5] + m[10];
    if (trace > 0) {
        const float s = 2 * std::sqrt(trace + 1);
        return {s / 4, (m[9] - m[6]) / s, (m[2] - m[8]) / s, (m[4] - m[1]) / s};
    }
    if (m[0] > m[5] && m[0] > m[10]) {
        const float s = 2 * std::sqrt(1 + m[0] - m[5] - m[10]);
        return {(m[9] - m[6]) / s, s / 4, (m[1] + m[4]) / s, (m[2] + m[8]) / s};
    }
    if (m[5] > m[10]) {
        const float s = 2 * std::sqrt(1 + m[5] - m[0] - m[10]);
        return {(m[2] - m[8]) / s, (m[1] + m[4]) / s, s / 4, (m[6] + m[9]) / s};
    }
    const float s = 2 * std::sqrt(1 + m[10] - m[0] - m[5]);
    return {(m[4] - m[1]) / s, (m[2] + m[8]) / s, (m[6] + m[9]) / s, s / 4};
}

Quaternion slerp(Quaternion a, Quaternion b, float t) {
    float cosine = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
    if (cosine < 0) {
        b = {-b.w, -b.x, -b.y, -b.z};
        cosine = -cosine;
    }
    float wa = 1 - t, wb = t;
    if (cosine < 0.9995f) {
        const float angle = std::acos(cosine);
        wa = std::sin(wa * angle) / std::sin(angle);
        wb = std::sin(wb * angle) / std::sin(angle);
    }
    const Quaternion q{wa * a.w + wb * b.w, wa * a.x + wb * b.x, wa * a.y + wb * b.y, wa * a.z + wb * b.z};
    const float length = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    return {q.w / length, q.x / length, q.y / length, q.z / length};
}

Mat4 matrix(const Rows& rows) {
    Mat4 m;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 4; ++column) m.at(row, column) = rows[row * 4 + column];
    }
    return m;
}

float determinant(const Rows& m) {
    return m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) + m[2] * (m[4] * m[9] - m[5] * m[8]);
}

// Some mod files mirror a bone, the same way in every frame. The mirror is taken out of both
// rotations before they are blended and put back after.
Mat4 interpolate(const Rows& from, const Rows& to, float t) {
    if (t == 0 || from == to) return matrix(from);
    const bool mirrored = determinant(from) < 0;
    if (mirrored != (determinant(to) < 0)) return matrix(t < 0.5f ? from : to);
    const auto unmirrored = [&](Rows m) {
        if (mirrored) {
            for (int row = 0; row < 3; ++row) m[row * 4 + 2] = -m[row * 4 + 2];
        }
        return m;
    };
    const auto [w, x, y, z] = slerp(rotation_of(unmirrored(from)), rotation_of(unmirrored(to)), t);
    const float sign = mirrored ? -1.0f : 1.0f;
    Mat4 m;
    m.at(0, 0) = 1 - 2 * (y * y + z * z);
    m.at(0, 1) = 2 * (x * y - w * z);
    m.at(0, 2) = sign * 2 * (x * z + w * y);
    m.at(1, 0) = 2 * (x * y + w * z);
    m.at(1, 1) = 1 - 2 * (x * x + z * z);
    m.at(1, 2) = sign * 2 * (y * z - w * x);
    m.at(2, 0) = 2 * (x * z - w * y);
    m.at(2, 1) = 2 * (y * z + w * x);
    m.at(2, 2) = sign * (1 - 2 * (x * x + y * y));
    for (int row = 0; row < 3; ++row) m.at(row, 3) = from[row * 4 + 3] + t * (to[row * 4 + 3] - from[row * 4 + 3]);
    return m;
}

Rows rows(const Mat4& m) {
    Rows out;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 4; ++column) out[row * 4 + column] = m.at(row, column);
    }
    return out;
}

// Each bone's transform in its parent's space at a time of an animation.
std::vector<Mat4> bones_at(const content::V3oModel& model, const content::VmoAnimation& animation, float seconds, bool repeat) {
    const std::size_t bones = model.bones.size();
    if (animation.times.empty() || animation.transforms.size() != animation.times.size() * bones) {
        throw content::Error("animation '" + animation.name + "' does not move the model's " + std::to_string(bones) + " bones");
    }
    const FrameTime time = frame_at(animation.times, seconds, repeat);
    std::vector<Mat4> out(bones);
    for (std::size_t bone = 0; bone < bones; ++bone) {
        out[bone] = interpolate(animation.transforms[time.frame * bones + bone], animation.transforms[time.next * bones + bone], time.blend);
    }
    return out;
}

// Turns each bone's transform in its parent's space into the one to model space.
std::vector<Mat4> chained(const content::V3oModel& model, std::vector<Mat4> bones) {
    for (std::size_t bone = 0; bone < bones.size(); ++bone) {
        // A parent comes before its children, as the model reader checks.
        if (const std::optional<std::uint32_t> parent = model.bones[bone].parent) bones[bone] = bones[*parent] * bones[bone];
    }
    return bones;
}

bool names_bones_of(const content::VmoFile* file, const content::V3oModel& model) {
    return file && std::ranges::equal(file->bones, model.bones, {}, {}, &content::V3oBone::name);
}

Vec3 rotate(const Mat4& m, Vec3 v) {
    return {m.at(0, 0) * v[0] + m.at(0, 1) * v[1] + m.at(0, 2) * v[2], m.at(1, 0) * v[0] + m.at(1, 1) * v[1] + m.at(1, 2) * v[2],
            m.at(2, 0) * v[0] + m.at(2, 1) * v[1] + m.at(2, 2) * v[2]};
}

// Stored positions are hundredths of a unit and normals have length 256.
Vec3 position_of(const std::array<std::int32_t, 3>& stored) {
    return {static_cast<float>(stored[0]) / 100, static_cast<float>(stored[1]) / 100, static_cast<float>(stored[2]) / 100};
}
Vec3 normal_of(const std::array<std::int32_t, 3>& stored) {
    return {static_cast<float>(stored[0]) / 256, static_cast<float>(stored[1]) / 256, static_cast<float>(stored[2]) / 256};
}

void set_normal(Vertex& vertex, Vec3 normal) {
    const float length = std::sqrt(dot(normal, normal));
    if (length == 0) return;
    for (int i = 0; i < 3; ++i) vertex.normal[i] = normal[i] / length;
}
}

FrameTime frame_at(std::span<const std::uint32_t> times, float seconds, bool repeat) {
    std::uint64_t total = 0;
    for (const std::uint32_t time : times) total += time;
    if (times.size() < 2 || total == 0) return {0, 0, 0};
    double milliseconds = static_cast<double>(seconds) * 1000;
    if (!repeat && milliseconds >= static_cast<double>(total - times.back())) return {times.size() - 1, times.size() - 1, 0};
    if (!repeat && !(milliseconds > 0)) return {0, 1, 0};
    milliseconds = std::fmod(milliseconds, static_cast<double>(total));
    if (milliseconds < 0) milliseconds += static_cast<double>(total);
    double start = 0;
    for (std::size_t i = 0; i < times.size(); ++i) {
        if (milliseconds < start + times[i]) return {i, (i + 1) % times.size(), static_cast<float>((milliseconds - start) / times[i])};
        start += times[i];
    }
    return {0, 1, 0};
}

const content::VmoAnimation* find_skeletal_animation(const content::V3oModel& model, const content::VmoFile* own, const content::VmoFile* shared,
                                                     std::string_view name) {
    if (!names_bones_of(own, model)) own = nullptr;
    if (!names_bones_of(shared, model)) shared = nullptr;
    for (const std::string_view wanted : {name, std::string_view("BindPose")}) {
        for (const content::VmoFile* file : {own, shared}) {
            if (const content::VmoAnimation* animation = file ? file->animation(wanted) : nullptr) return animation;
        }
    }
    return own && !own->animations.empty() ? &own->animations.front() : nullptr;
}

std::vector<Mat4> pose_bones(const content::V3oModel& model, const content::VmoAnimation& animation, float seconds, bool repeat) {
    return chained(model, bones_at(model, animation, seconds, repeat));
}

const content::VmoAnimation* named_animation(const content::V3oModel& model, const content::VmoFile* own, const content::VmoFile* shared, std::string_view name) {
    const auto same = [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); };
    for (const content::VmoFile* file : {own, shared}) {
        if (!names_bones_of(file, model)) continue;
        for (const content::VmoAnimation& animation : file->animations) {
            if (std::ranges::equal(animation.name, name, same)) return &animation;
        }
    }
    return nullptr;
}

void ClipPlayer::play(const content::V3oModel& model, const content::VmoAnimation& animation, bool repeat, float start) {
    if (animation_) from_ = bones(model);
    animation_ = &animation;
    repeat_ = repeat;
    at_ = start;
    since_ = 0;
}

void ClipPlayer::advance(float seconds) {
    at_ += seconds * speed;
    since_ += seconds;
}

std::vector<Mat4> ClipPlayer::bones(const content::V3oModel& model) const {
    std::vector<Mat4> now = bones_at(model, *animation_, at_, repeat_);
    if (from_.empty() || since_ >= blend_seconds) return now;
    for (std::size_t bone = 0; bone < now.size(); ++bone) now[bone] = interpolate(rows(from_[bone]), rows(now[bone]), since_ / blend_seconds);
    return now;
}

std::vector<Mat4> ClipPlayer::pose(const content::V3oModel& model) const { return chained(model, bones(model)); }

SkinWeights skin_weights(const content::V3oModel& model) {
    std::map<std::pair<std::uint32_t, std::uint32_t>, const content::V3oBlend*> blends;  // By vertex and bone.
    for (const content::V3oBlend& blend : model.blends) blends.emplace(std::pair(blend.vertex, blend.bone), &blend);
    SkinWeights result{.weights = {}, .bone_ends = {}, .vertices = model.vertices.size()};
    for (std::uint32_t bone = 0; bone < model.bones.size(); ++bone) {
        for (const content::V3oBone::Weight& weight : model.bones[bone].weights) {
            const auto blend = blends.find({weight.vertex, bone});
            const content::V3oVertex& vertex = model.vertices[weight.vertex];
            result.weights.push_back({.vertex = weight.vertex,
                                      .weight = static_cast<float>(weight.weight),
                                      .position = position_of(blend != blends.end() ? blend->second->position : vertex.position),
                                      .normal = normal_of(blend != blends.end() ? blend->second->normal : vertex.normal)});
        }
        result.bone_ends.push_back(result.weights.size());
    }
    return result;
}

void skin(std::span<Vertex> vertices, const content::V3oModel& model, std::span<const Mat4> model_from_bone) {
    skin(vertices, skin_weights(model), model_from_bone);
}

void skin(std::span<Vertex> vertices, const SkinWeights& weights, std::span<const Mat4> model_from_bone) {
    if (vertices.size() != weights.vertices || model_from_bone.size() != weights.bone_ends.size()) {
        throw content::Error("skinning needs one vertex per model vertex and one transform per bone");
    }
    struct Sum {
        Vec3 position{}, normal{};
        float weight = 0;
    };
    std::vector<Sum> sums(vertices.size());
    std::size_t next = 0;
    for (std::size_t bone = 0; bone < weights.bone_ends.size(); ++bone) {
        const Mat4& transform = model_from_bone[bone];
        for (; next < weights.bone_ends[bone]; ++next) {
            const SkinWeights::Weight& weight = weights.weights[next];
            const Vec3 position = transform.transform_point(weight.position);
            const Vec3 normal = rotate(transform, weight.normal);
            Sum& sum = sums[weight.vertex];
            for (int i = 0; i < 3; ++i) {
                sum.position[i] += weight.weight * position[i];
                sum.normal[i] += weight.weight * normal[i];
            }
            sum.weight += weight.weight;
        }
    }
    // Every installed skeletal model gives each vertex weights that sum to 1022 to 1024 in the
    // base game, and above zero everywhere.
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        if (sums[i].weight <= 0) continue;
        for (int axis = 0; axis < 3; ++axis) vertices[i].position[axis] = sums[i].position[axis] / sums[i].weight;
        set_normal(vertices[i], sums[i].normal);
    }
}

Box skeletal_bounds(const content::V3oModel& model, const SkinWeights& weights, const content::VmoAnimation& animation) {
    const std::size_t bones = model.bones.size();
    if (bones == 0 || animation.times.empty() || animation.transforms.size() != animation.times.size() * bones) return {};
    // For each bone chained to the root: at most how much it scales a length, and how far it
    // moves the origin.
    std::vector<double> scale(bones), shift(bones);
    for (std::size_t bone = 0; bone < bones; ++bone) {
        double most_scale = 1, most_shift = 0;
        for (std::size_t frame = 0; frame < animation.times.size(); ++frame) {
            const Rows& m = animation.transforms[frame * bones + bone];
            // The square of the largest stretch is the largest eigenvalue of M^T M, at most its
            // largest absolute row sum.
            double largest = 0;
            for (int i = 0; i < 3; ++i) {
                double row = 0;
                for (int j = 0; j < 3; ++j) {
                    double product = 0;
                    for (int k = 0; k < 3; ++k) product += static_cast<double>(m[k * 4 + i]) * m[k * 4 + j];
                    row += std::abs(product);
                }
                largest = std::max(largest, row);
            }
            most_scale = std::max(most_scale, std::sqrt(largest));
            most_shift = std::max(most_shift, std::hypot(static_cast<double>(m[3]), static_cast<double>(m[7]), static_cast<double>(m[11])));
        }
        const std::optional<std::uint32_t> parent = model.bones[bone].parent;
        scale[bone] = (parent ? scale[*parent] : 1) * most_scale;
        shift[bone] = parent ? scale[*parent] * most_shift + shift[*parent] : most_shift;
    }
    std::vector<double> total(weights.vertices), reach(weights.vertices);
    std::size_t next = 0;
    for (std::size_t bone = 0; bone < bones; ++bone) {
        for (; next < weights.bone_ends[bone]; ++next) {
            const SkinWeights::Weight& weight = weights.weights[next];
            const Vec3& p = weight.position;
            total[weight.vertex] += weight.weight;
            reach[weight.vertex] += std::abs(static_cast<double>(weight.weight)) * (scale[bone] * std::hypot(p[0], p[1], p[2]) + shift[bone]);
        }
    }
    // Vertices without weight keep their place, which the caller's own box holds.
    double radius = 0;
    for (std::size_t i = 0; i < weights.vertices; ++i) {
        if (total[i] > 0) radius = std::max(radius, reach[i] / total[i]);
    }
    const auto r = static_cast<float>(radius);
    return {.low = {-r, -r, -r}, .high = {r, r, r}};
}

Box vertex_animation_bounds(const content::V3oModel& model) {
    Box box;
    for (const content::V3oVertex& vertex : model.vertices) box.add(position_of(vertex.position));
    for (const content::V3oMuscleFrame& frame : model.muscle_frames) {
        for (const content::V3oMuscleFrame::Vertex& moved : frame.vertices) {
            const Vec3 base = position_of(model.vertices[moved.vertex].position), offset = position_of(moved.position);
            box.add({base[0] + offset[0], base[1] + offset[1], base[2] + offset[2]});
        }
    }
    return box;
}

bool play_vertex_animation(std::span<Vertex> vertices, const content::V3oModel& model, std::string_view name, float seconds, bool repeat) {
    if (vertices.size() != model.vertices.size()) throw content::Error("a vertex animation needs one vertex per model vertex");
    std::vector<const content::V3oMuscleFrame*> frames;
    std::vector<std::uint32_t> times;
    for (const content::V3oMuscleFrame& frame : model.muscle_frames) {
        const std::string_view number = std::string_view(frame.name).substr(std::min(name.size(), frame.name.size()));
        if (!frame.name.starts_with(name) || number.empty() || !std::ranges::all_of(number, [](char c) { return c >= '0' && c <= '9'; })) continue;
        frames.push_back(&frame);
        times.push_back(static_cast<std::uint32_t>(std::max(frame.value, 0)));
    }
    if (frames.empty()) return false;

    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const Vec3 position = position_of(model.vertices[i].position), normal = normal_of(model.vertices[i].normal);
        std::ranges::copy(position, vertices[i].position);
        std::ranges::copy(normal, vertices[i].normal);
    }
    const FrameTime time = frame_at(times, seconds, repeat);
    for (const auto [frame, share] : {std::pair(frames[time.frame], 1 - time.blend), std::pair(frames[time.next], time.blend)}) {
        if (share == 0) continue;
        for (const content::V3oMuscleFrame::Vertex& moved : frame->vertices) {
            Vertex& vertex = vertices[moved.vertex];
            const Vec3 offset = position_of(moved.position);
            for (int i = 0; i < 3; ++i) vertex.position[i] += share * offset[i];
            // 3% of base frame normals are zero; those vertices keep their base normal.
            if (!moved.normal || *moved.normal == std::array<std::int32_t, 3>{}) continue;
            const Vec3 base = normal_of(model.vertices[moved.vertex].normal), normal = normal_of(*moved.normal);
            for (int i = 0; i < 3; ++i) vertex.normal[i] += share * (normal[i] - base[i]);
        }
    }
    for (Vertex& vertex : vertices) set_normal(vertex, {vertex.normal[0], vertex.normal[1], vertex.normal[2]});
    return true;
}
}
