#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content {
struct TgaImage {
    std::uint32_t width;
    std::uint32_t height;
    std::vector<std::uint8_t> pixels;  // RGBA, top row first.
};

// Reads a true-colour TGA image of 24 or 32 bits, uncompressed (type 2) or run-length encoded
// (type 10), the kinds the installed corona textures use, of at most 16384 pixels a side. 24-bit
// images get full alpha. Throws Error for other kinds, larger images and data that ends early.
TgaImage read_tga(std::span<const std::byte> data);
}
