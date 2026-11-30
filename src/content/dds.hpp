#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace content {
struct DdsInfo {
    std::uint32_t width;
    std::uint32_t height;
    std::string four_cc;  // "DXT1" and so on. Empty for uncompressed pixel formats.
};

// Reads the 128-byte header. Throws Error if it is not a DDS header.
DdsInfo read_dds_header(std::span<const std::byte> data);

// Where each mip level of a DXT1, DXT3 or DXT5 image sits in its file, largest level first.
struct DdsImage {
    struct Level {
        std::uint32_t width;
        std::uint32_t height;
        std::size_t offset;
        std::size_t size;
    };
    DdsInfo info;
    std::vector<Level> levels;
};

// Throws Error for other pixel formats and when the file is too short for its first level.
// Levels the header promises but the file does not hold are left out.
DdsImage read_dds(std::span<const std::byte> data);

// The alpha of each texel of the largest level, row by row, from 0 to 255. The image must come
// from read_dds on the same data. A DXT1 texel is 0
// where its block uses three colours and the texel takes the fourth entry, and 255 elsewhere.
std::vector<std::uint8_t> read_dds_alpha(std::span<const std::byte> data, const DdsImage& image);
}
