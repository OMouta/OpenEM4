#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content {
// Where a character sits in its font's image: the cell from (left, top) up to (right, bottom),
// in texels. The cell holds the glyph with its spacing and, in most fonts, its shadow.
struct Glyph {
    std::uint16_t code;  // A Latin-1 character code, or 0 for the glyph shown for missing ones.
    std::uint16_t left, top, right, bottom;
};

// A font of the UI, "base:Fonts/<name>": <name>.def gives the glyphs and <name>.dds holds them.
struct FontDef {
    std::vector<Glyph> glyphs;  // By code, rising.

    // The glyph of a code, else that of code 0, else null.
    const Glyph* find(std::uint32_t code) const;
};

// Reads a .def file: ten-byte records of code, left, top, right and bottom, little-endian 16-bit
// numbers, codes rising. The installed fonts hold code 0 and codes 32 to 255 but 127 to 159.
// Throws Error for a size that is not a whole number of records, no records, codes out of order
// or a cell whose right or bottom edge lies before its left or top.
FontDef read_font_def(std::span<const std::byte> data);
}
