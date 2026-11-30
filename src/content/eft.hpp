#pragma once
#include <cstddef>
#include <cstdint>
#include <span>

namespace content {
// A ground texture is a grid of 512x512 DXT1 tiles stored in row order after a fixed header.
struct EftLayout {
    static constexpr std::uint32_t tile_pixels = 512;
    static constexpr std::size_t tile_bytes = 512 * 512 / 2;
    static constexpr std::size_t header_bytes = 1040;

    std::uint32_t columns;
    std::uint32_t rows;

    // Where a tile's DXT1 blocks start in the file. Row 0 is the first row stored. Which
    // edge of the map that is has not been compared with the original.
    std::uint64_t tile_offset(std::uint32_t column, std::uint32_t row) const {
        return header_bytes + (std::uint64_t{row} * columns + column) * tile_bytes;
    }
};

// Validates the first header_bytes of a file against its total size. Throws Error.
EftLayout read_eft_layout(std::span<const std::byte> header, std::uint64_t file_size);
}
