#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace content {
// A ground texture is a grid of 512x512 DXT1 tiles stored in row order after a fixed header.
struct EftLayout {
    static constexpr std::uint32_t tile_pixels = 512;
    static constexpr std::size_t tile_bytes = 512 * 512 / 2;
    static constexpr std::size_t header_bytes = 1040;
    // One texel covers 4 map units, so a tile is 2048 units on a side.
    static constexpr float tile_units = 2048;

    std::uint32_t columns;
    std::uint32_t rows;

    // Where a tile's DXT1 blocks start in the file. Row 0 is the first row stored.
    std::uint64_t tile_offset(std::uint32_t column, std::uint32_t row) const {
        return header_bytes + (std::uint64_t{row} * columns + column) * tile_bytes;
    }

    // The square of the map a tile covers: minimum x, minimum y, maximum x, maximum y. The map
    // origin is the centre of a 16 by 16 tile square, and the grid sits in the middle of that
    // square, rounded toward its first column and row. Row 0 is the edge with the largest y, and
    // a texture row further down the image has a smaller y.
    std::array<float, 4> tile_bounds(std::uint32_t column, std::uint32_t row) const {
        const float left = (static_cast<float>(column + (16 - columns) / 2) - 8) * tile_units;
        const float top = (8 - static_cast<float>(row + (16 - rows) / 2)) * tile_units;
        return {left, top - tile_units, left + tile_units, top};
    }

    // The rectangle of the map all the tiles cover together, as tile_bounds gives one's.
    std::array<float, 4> bounds() const {
        const std::array<float, 4> first = tile_bounds(0, 0), last = tile_bounds(columns - 1, rows - 1);
        return {first[0], last[1], last[2], first[3]};
    }
};

// Validates the first header_bytes of a file against its total size. Throws Error.
EftLayout read_eft_layout(std::span<const std::byte> header, std::uint64_t file_size);
}
