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
}
