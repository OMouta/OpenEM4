#include "scene/material.hpp"
#include <algorithm>
#include <functional>
#include <numeric>
#include <string_view>

namespace scene {
TextureAlpha measure_alpha(std::span<const std::uint8_t> alpha) {
    if (alpha.empty()) return {};
    const auto share = [&](auto test) { return static_cast<float>(std::ranges::count_if(alpha, test)) / static_cast<float>(alpha.size()); };
    return {.transparent = share([](std::uint8_t a) { return a < 128; }), .partial = share([](std::uint8_t a) { return a >= 64 && a < 192; })};
}

Material surface_material(const content::V3oSurface& surface, const TextureAlpha& texture, const content::E4pFile& prototype) {
    // In base models with the value 2, the texture's alpha cuts out leaves, fences and cables or
    // tints glass; with 0 it is mostly under half, as on persons, who must still show. Mod tools
    // write 2 on most surfaces whatever the texture holds.
    constexpr std::size_t alpha_field = 6;
    // Base surfaces with alpha and the value 1 rarely repeat a triangle wound the other way; those
    // without it often do. Flags and banners have it.
    constexpr std::size_t two_sided_field = 11;
    const auto value = [&](std::size_t i) { return i < surface.fields.size() ? std::string_view(surface.fields[i]) : std::string_view(); };

    Material material{.blend = Blend::opaque, .two_sided = value(two_sided_field) == "1"};
    // DXT1 marks a texel transparent only where the source image had alpha. Base surfaces with 0
    // sample such texels as railings, gratings and broken signs, and ten base prototypes use a
    // texture transparent at every texel for objects scripts treat as invisible helpers.
    if (texture.one_bit) {
        if (texture.transparent > 0) material.blend = Blend::alpha_test;
        return material;
    }
    // AlphaReflection makes the alpha weight a reflection, which is not drawn.
    const content::E4pValue* reflection = prototype.root.attribute("AlphaReflection");
    if (value(alpha_field) != "2" || (reflection && *reflection == content::E4pValue(1))) return material;
    // Glass sits at or above an eighth in the base game and foliage below it.
    if (texture.partial >= 1.0f / 8) {
        material.blend = Blend::alpha_blend;
    } else if (texture.transparent > 0) {
        material.blend = Blend::alpha_test;
    }
    return material;
}

std::vector<std::uint32_t> draw_order(std::span<const DrawKey> draws, Vec3 eye) {
    std::vector<std::uint32_t> order(draws.size());
    std::iota(order.begin(), order.end(), 0u);
    const auto blended = std::ranges::stable_partition(order, [&](std::uint32_t i) { return draws[i].blend != Blend::alpha_blend && draws[i].blend != Blend::additive; });
    std::ranges::stable_sort(blended, std::greater{}, [&](std::uint32_t i) {
        const Vec3 offset = draws[i].centre - eye;
        return dot(offset, offset);
    });
    return order;
}
}
