#pragma once
#include "content/e4p.hpp"
#include "content/v3o.hpp"
#include "scene/math.hpp"
#include <cstdint>
#include <span>
#include <vector>

namespace scene {
// How a surface's texels combine with what is already drawn.
enum class Blend {
    opaque,       // Texture alpha is ignored.
    alpha_test,   // Texels under half alpha are cut out and the rest drawn opaque.
    alpha_blend,  // Mixed over what is behind by alpha, after every opaque draw, without depth writes.
    additive,     // Added to what is behind, weighted by alpha, ordered and drawn like alpha_blend.
};

struct Material {
    Blend blend = Blend::opaque;
    bool two_sided = false;  // Drawn whichever way its triangles face.
};

// What a texture's alpha holds, as shares of the texels of its largest level.
struct TextureAlpha {
    float transparent = 0;  // Under half alpha: what a cut-out removes.
    float partial = 0;      // From a quarter to three quarters alpha.
    bool one_bit = false;   // DXT1, whose texels are opaque or stored as transparent and black.
};

TextureAlpha measure_alpha(std::span<const std::uint8_t> alpha);

// A DXT1 texture's transparent texels are cut out on every surface. Otherwise a surface uses its
// texture's alpha as transparency only where its SRF record holds 2 in the value after 517,
// fields[6], and its prototype does not set AlphaReflection. It then blends if an eighth or more
// of the texels are partly transparent, is cut out if any texel is under half alpha, and is
// otherwise opaque. A 1 in fields[11] draws it from both sides.
Material surface_material(const content::V3oSurface& surface, const TextureAlpha& texture, const content::E4pFile& prototype);

struct DrawKey {
    Blend blend;
    Vec3 centre;  // Where the draw sits in the world, for ordering blended draws.
};

// Indices into draws in the order to submit them: opaque and cut-out draws in the order given,
// then blended and additive draws together from the farthest centre to the nearest.
std::vector<std::uint32_t> draw_order(std::span<const DrawKey> draws, Vec3 eye);
}
