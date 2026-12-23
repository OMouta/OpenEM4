#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace content {
// A value over a particle's life: the values are spread evenly from birth to death.
struct EffectCurve {
    std::vector<float> values;

    // The value a fraction of the way through the life, between the two nearest values.
    float at(float life) const;
    // The integral of the value from birth to a fraction of the way through the life, per life.
    float integral(float life) const;
};

// One layer of a particle effect. Distances are model units and times seconds.
struct EffectLayer {
    bool burst;     // Type 0 emits max_particles once. Type 1 emits continuously.
    bool additive;  // blending 0, used by flames and sparks. 1 mixes by alpha, as smoke does.
    float birth_rate;  // Particles a second.
    std::uint32_t max_particles;
    float lifetime;
    float lifetime_variation;  // A particle's life is up to this much shorter or longer.
    float delay;               // Before the first particle.
    bool prewarm;              // fullinit: a continuous layer starts as if it had run a lifetime.
    std::array<float, 3> centre;
    std::array<float, 3> radius;  // Particles start in the box this far around the centre.
    std::array<float, 3> direction;
    std::array<float, 3> direction_variation;  // Added to the direction, up to this much either way.
    bool world_space;  // Direction and gravity in world axes rather than the effect's.
    EffectCurve speed;  // Units a second along the particle's direction.
    float speed_variation;
    std::array<float, 3> gravity;  // Units a second squared.
    EffectCurve size;              // Width of the particle.
    EffectCurve red, green, blue, alpha;  // 0 to 1.
    float rotation_speed;  // Radians a second.
    float rotation_variation;
    bool random_rotation;  // Each particle starts at its own angle.
    bool flip_u;
    std::string texture;  // Logical path.
};

struct Effect {
    std::vector<EffectLayer> layers;  // Enabled layers in file order, without haze.
};

// Reads an Emitters/*.xml file. 2,909 of the 3,097 installed layers give speed, size and colour
// as curves (newspeed, newsize, colorRed and so on), which this reads in place of the start and
// end values they repeat; the others get a curve from those two values. Throws Error naming the
// layer and value that is missing or out of range.
Effect read_effect(std::span<const std::byte> data);

// The logical path of an effect a prototype names: a bare name such as "funnelsmoke04", as in an
// isparticle prototype's ModelName or a fire's Effect, is a file in Emitters; a logical path, as
// in Explosion/Emitter, is kept.
std::string effect_logical(std::string_view reference);
}
