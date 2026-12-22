#pragma once
#include "content/v3o.hpp"
#include "content/vmo.hpp"
#include "scene/math.hpp"
#include "scene/mesh.hpp"
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace scene {
// Where a time falls in an animation: blend of the way from frame to next.
struct FrameTime {
    std::size_t frame;
    std::size_t next;
    float blend;
};

// times holds each frame's milliseconds until the next frame, as VMO files and V3O vertex frames
// store them. A repeating animation's last frame leads back to the first; one that plays once
// holds its last frame. A frame with no time is passed over.
FrameTime frame_at(std::span<const std::uint32_t> times, float seconds, bool repeat);

// The skeletal animation a model plays under a name: from its own file, else from the shared one.
// A file is used only if it names the model's bones in the model's order. When neither holds the
// name, the model shows its bind pose: BindPose from either file, else its own file's first
// animation. Null when neither file names the model's bones.
const content::VmoAnimation* find_skeletal_animation(const content::V3oModel& model, const content::VmoFile* own, const content::VmoFile* shared,
                                                     std::string_view name);

// The skeletal animation of that name, compared without case, that a model can play from its own
// file or else from the shared one. Null if there is none.
const content::VmoAnimation* named_animation(const content::V3oModel& model, const content::VmoFile* own, const content::VmoFile* shared, std::string_view name);

// The transform from each bone's space to model space at a time of an animation whose bones are
// the model's, in its order. Between frames, rotations turn along the shorter arc and
// translations move in a straight line. Throws content::Error if the bone counts differ.
std::vector<Mat4> pose_bones(const content::V3oModel& model, const content::VmoAnimation& animation, float seconds, bool repeat);

// Plays a skeletal model's animations one after another. Each new one starts from the pose the last
// left the bones in and takes blend_seconds to take over.
class ClipPlayer {
public:
    static constexpr float blend_seconds = 0.25f;  // The game's e4_animtranstime.

    float speed = 1;  // Of the animation, not of the blending.
    // Plays an animation from start seconds in it. The animation must outlive the player.
    void play(const content::V3oModel& model, const content::VmoAnimation& animation, bool repeat, float start = 0);
    void advance(float seconds);
    // As pose_bones. There must be an animation playing.
    std::vector<Mat4> pose(const content::V3oModel& model) const;

private:
    std::vector<Mat4> bones(const content::V3oModel& model) const;  // Each in its parent's space.
    const content::VmoAnimation* animation_ = nullptr;
    bool repeat_ = true;
    float at_ = 0, since_ = 0;    // The time in the animation, and since it began.
    std::vector<Mat4> from_;      // The bones when it began, empty for the first animation.
};

// A skeletal model's weights, looked up once for posing it many times: each bone's weighted
// vertices, with the position and normal in the bone's space that skinning moves.
struct SkinWeights {
    struct Weight {
        std::uint32_t vertex;
        float weight;
        Vec3 position, normal;
    };
    std::vector<Weight> weights;         // Bone by bone, in the model's order.
    std::vector<std::size_t> bone_ends;  // Where each bone's weights end.
    std::size_t vertices = 0;
};
SkinWeights skin_weights(const content::V3oModel& model);

// Places the vertices of a skeletal model, built by build_mesh, with posed bones. A vertex sits
// at the weighted mean of where its bones put it, from its BP position in a bone that has one and
// its D position in the other.
void skin(std::span<Vertex> vertices, const SkinWeights& weights, std::span<const Mat4> model_from_bone);
void skin(std::span<Vertex> vertices, const content::V3oModel& model, std::span<const Mat4> model_from_bone);

// A box around every place skin can put the model's vertices with bones posed by pose_bones from
// the animation, at any time. Each bone's transform scales lengths by at most its largest key's
// and moves its origin by at most its largest key's translation, since blending turns by unit
// rotations and moves in a straight line. Chained to the root, that bounds where each bone puts
// a point, and a vertex's weighted mean by its weights' share. The box is around the model's
// origin and larger than the poses, never smaller.
Box skeletal_bounds(const content::V3oModel& model, const SkinWeights& weights, const content::VmoAnimation& animation);

// A box around every place play_vertex_animation can put the model's vertices: their base
// positions and those every frame gives them, which blending only mixes.
Box vertex_animation_bounds(const content::V3oModel& model);

// Places the vertices of a static model, built by build_mesh, at a time of its vertex animation:
// the frames named name followed by a number, in file order. Each frame offsets the vertices it
// lists from their base positions and gives their normals; the others keep their base. Positions
// and normals are interpolated between frames. Returns false and changes nothing if the model has
// no such frames.
bool play_vertex_animation(std::span<Vertex> vertices, const content::V3oModel& model, std::string_view name, float seconds, bool repeat);
}
