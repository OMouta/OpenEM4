#pragma once
#include "content/effect.hpp"
#include "content/prototype.hpp"
#include "scene/math.hpp"
#include <array>

namespace scene {
// What a view can show: the four planes through the eye at the edges of the picture, and the
// plane through the eye facing the way it looks. Pipelines clamp depth rather than clip it, so
// whatever lies between the eye and the near plane draws, and nothing lies past the far plane,
// which reaches beyond everything placed. As a, b, c, d with a unit normal pointing inward.
struct Frustum {
    std::array<std::array<float, 4>, 5> planes;
};
Frustum frustum(const Mat4& clip_from_world);

// Whether a box lies wholly outside one of the planes, with a margin of a unit and a ten-thousandth
// of its distance from the origin for rounding: nothing in it can then cover a pixel.
bool outside(const Frustum& frustum, const Box& box);

// A box around every particle scene::particles_at can give a layer placed so, at any time, with
// the squares that draw them. A particle starts in the layer's box, travels at most a longest
// life times its fastest speed and speed variation along a unit direction, falls by gravity for
// at most a longest life, and reaches at most half its largest size's diagonal from its centre.
Box effect_layer_bounds(const content::EffectLayer& layer, const Mat4& world_from_effect);

// A box around what a light placed so draws: its corona, which moves up to half its width toward
// the eye and reaches half its diagonal from there, and its lit polygons, which move a unit.
Box light_bounds(const content::PrototypeLight& light, const Mat4& world_from_part);
}
