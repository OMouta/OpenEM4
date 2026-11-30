#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace content {
struct DdsInfo {
    std::uint32_t width;
    std::uint32_t height;
    std::string four_cc;  // "DXT1" and so on. Empty for uncompressed pixel formats.
};

// Reads the 128-byte header. Throws Error if it is not a DDS header.
DdsInfo read_dds_header(std::span<const std::byte> data);
}
