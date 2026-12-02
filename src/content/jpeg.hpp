#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content {
struct JpegImage {
    std::uint32_t width;
    std::uint32_t height;
    std::vector<std::uint8_t> pixels;  // RGBA, top row first, with full alpha.
};

// Whether data starts as a JPEG file does.
bool is_jpeg(std::span<const std::byte> data);

// Reads a baseline or progressive JPEG image of at most 16384 pixels a side whose pixels, as red,
// green, blue and alpha bytes, take at most 1,032 times the file's size. Throws Error for anything
// else.
JpegImage read_jpeg(std::span<const std::byte> data);
}
