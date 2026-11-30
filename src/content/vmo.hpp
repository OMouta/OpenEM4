#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace content {
// One skeletal animation: a transform for every bone at every frame.
struct VmoAnimation {
    std::string name;
    // Per frame, the milliseconds until the next frame. The last frame holds 1 in every installed file.
    std::vector<std::uint32_t> times;
    // Frame after frame, one per bone in the file's bone order, so bone b of frame f is at
    // f * bone count + b. Each is the bone's transform relative to its parent: the first three
    // rows of a 4x4 matrix acting on column vectors, with translations in whole model units. The
    // fourth row is 0, 0, 0, 1 in every installed matrix, and the reader requires it.
    std::vector<std::array<float, 12>> transforms;
};

// A .vmo file. Its bones carry the names and order of the K records of the models it animates.
struct VmoFile {
    std::vector<std::string> bones;
    std::vector<VmoAnimation> animations;

    // First animation with this exact name, or null.
    const VmoAnimation* animation(std::string_view name) const;
};

// Reads versions 0x141 and 0x143. Throws Error unless the whole input is one well-formed file.
VmoFile read_vmo(std::span<const std::byte> data);
}
