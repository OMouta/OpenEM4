#include "content/eft.hpp"
#include "content/bytes.hpp"
#include "content/error.hpp"

namespace content {
EftLayout read_eft_layout(std::span<const std::byte> header, std::uint64_t file_size) {
    constexpr std::uint32_t lookup_side = 16;
    if (header.size() < EftLayout::header_bytes) throw Error("EFT is shorter than its header");
    ByteReader reader(header, "EFT");
    const std::uint32_t first = reader.u32();
    const std::uint32_t second = reader.u32();
    if (first != 0 || second != 0x101) {
        throw Error("EFT header starts with " + std::to_string(first) + ", " + std::to_string(second) +
                    ", expected 0, 257");
    }

    const EftLayout layout{.columns = reader.u32(), .rows = reader.u32()};
    if (layout.columns < 1 || layout.columns > lookup_side || layout.rows < 1 || layout.rows > lookup_side) {
        throw Error("EFT grid of " + std::to_string(layout.columns) + " by " + std::to_string(layout.rows) +
                    " tiles is outside 1 to 16");
    }
    const std::uint64_t expected = layout.tile_offset(0, layout.rows);
    if (file_size != expected) {
        throw Error("EFT of " + std::to_string(layout.columns) + " by " + std::to_string(layout.rows) +
                    " tiles should be " + std::to_string(expected) + " bytes, file is " + std::to_string(file_size));
    }

    // A 16x16 table follows. In every installed file it centres the grid and repeats it to fill
    // the table. A file that differs would need the table itself to place tiles, so reject it.
    const std::uint32_t left = (lookup_side - layout.columns) / 2;
    const std::uint32_t top = (lookup_side - layout.rows) / 2;
    for (std::uint32_t y = 0; y < lookup_side; ++y) {
        for (std::uint32_t x = 0; x < lookup_side; ++x) {
            const std::uint32_t column = (x + layout.columns - left % layout.columns) % layout.columns;
            const std::uint32_t row = (y + layout.rows - top % layout.rows) % layout.rows;
            if (const std::uint32_t tile = reader.u32(); tile != row * layout.columns + column) {
                reader.back(4);
                reader.fail("tile table entry is " + std::to_string(tile) + ", the centred layout has " +
                            std::to_string(row * layout.columns + column));
            }
        }
    }
    return layout;
}
}
