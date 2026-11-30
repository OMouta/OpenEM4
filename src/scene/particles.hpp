#pragma once
#include "content/effect.hpp"
#include "scene/math.hpp"
#include "scene/sprite.hpp"
#include <cstdint>
#include <vector>

namespace scene {
struct Particle {
    Vec3 position;  // World space.
    float size;
    float angle;  // Radians, counter-clockwise as seen.
    Colour colour;
};

// The particles of an effect layer alive at a time. The result depends on the time and seed alone,
// not on earlier calls, so any frame rate shows the same particles.
//
// Particle i of a continuous layer is born i / rate seconds after its delay, at the layer's birth
// rate limited to max_particles per lifetime; a prewarmed one starts a longest life early. A burst
// layer stops after max_particles. Each particle draws its start in the box around the centre, its
// direction, its speed, life and rotation from the seed and its number. It moves along its
// direction by its speed over its life, and falls by gravity. Its size and colour follow the
// layer's curves.
std::vector<Particle> particles_at(const content::EffectLayer& layer, const Mat4& world_from_effect, float seconds, std::uint32_t seed);
}
