#include "scene/particles.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace scene {
namespace {
// A number from 0 up to 1 that depends only on its arguments.
float random(std::uint32_t seed, std::uint64_t particle, std::uint32_t draw) {
    std::uint32_t h = seed * 0x9E3779B1u ^ static_cast<std::uint32_t>(particle) * 0x85EBCA77u ^ static_cast<std::uint32_t>(particle >> 32) * 0x27D4EB2Fu ^
                      draw * 0xC2B2AE3Du;
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return static_cast<float>(h >> 8) / 16777216.0f;
}

// From -1 up to 1.
float spread(std::uint32_t seed, std::uint64_t particle, std::uint32_t draw) { return 2 * random(seed, particle, draw) - 1; }

Vec3 rotate(const Mat4& m, Vec3 v) {
    return {m.at(0, 0) * v[0] + m.at(0, 1) * v[1] + m.at(0, 2) * v[2], m.at(1, 0) * v[0] + m.at(1, 1) * v[1] + m.at(1, 2) * v[2],
            m.at(2, 0) * v[0] + m.at(2, 1) * v[1] + m.at(2, 2) * v[2]};
}

// The most particles one layer shows. The installed layers hold at most 1,000.
constexpr std::uint64_t most_particles = 65536;
}

std::vector<Particle> particles_at(const content::EffectLayer& layer, const Mat4& world_from_effect, float seconds, std::uint32_t seed) {
    std::vector<Particle> particles;
    const double longest = static_cast<double>(layer.lifetime) + std::abs(layer.lifetime_variation);
    if (layer.birth_rate <= 0 || layer.max_particles == 0 || longest <= 0) return particles;

    double rate = layer.birth_rate, start = layer.delay;
    if (!layer.burst && layer.lifetime > 0) rate = std::min(rate, layer.max_particles / static_cast<double>(layer.lifetime));
    if (!layer.burst && layer.prewarm) start -= longest;
    const double since = seconds - start;
    if (since < 0) return particles;
    // The particles born in the last longest life.
    std::uint64_t last = static_cast<std::uint64_t>(std::floor(since * rate));
    if (layer.burst) last = std::min<std::uint64_t>(last, layer.max_particles - 1);
    std::uint64_t first = since > longest ? static_cast<std::uint64_t>(std::ceil((since - longest) * rate)) : 0;
    if (first > last) return particles;
    first = std::max(first, last >= most_particles ? last - most_particles + 1 : 0);

    const Vec3 gravity = layer.world_space ? layer.gravity : rotate(world_from_effect, layer.gravity);
    for (std::uint64_t i = first; i <= last; ++i) {
        const float age = static_cast<float>(since - static_cast<double>(i) / rate);
        const float life = layer.lifetime + spread(seed, i, 0) * layer.lifetime_variation;
        if (life <= 0 || age < 0 || age >= life) continue;
        const float lived = age / life;

        Vec3 offset, direction;
        for (int axis = 0; axis < 3; ++axis) {
            offset[axis] = layer.centre[axis] + spread(seed, i, 1 + axis) * layer.radius[axis];
            direction[axis] = layer.direction[axis] + spread(seed, i, 4 + axis) * layer.direction_variation[axis];
        }
        const float length = std::sqrt(dot(direction, direction));
        if (length > 1e-6f) direction = {direction[0] / length, direction[1] / length, direction[2] / length};
        if (!layer.world_space) direction = rotate(world_from_effect, direction);
        const float distance = life * layer.speed.integral(lived) + spread(seed, i, 7) * layer.speed_variation * age;
        const Vec3 origin = world_from_effect.transform_point(offset);

        Particle particle{};
        for (int axis = 0; axis < 3; ++axis) particle.position[axis] = origin[axis] + direction[axis] * distance + gravity[axis] * age * age / 2;
        particle.size = layer.size.at(lived);
        particle.angle = (layer.random_rotation ? 2 * std::numbers::pi_v<float> * random(seed, i, 8) : 0) +
                         (layer.rotation_speed + spread(seed, i, 9) * layer.rotation_variation) * age;
        particle.colour = {layer.red.at(lived), layer.green.at(lived), layer.blue.at(lived), layer.alpha.at(lived)};
        particles.push_back(particle);
    }
    return particles;
}
}
