#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace content {
// The leading part of a map: terrain heights, the ground texture it names and the prototypes
// it uses. Placed objects and everything after the prototype table are not read yet.
struct E4mHeader {
    std::uint32_t revision;  // 291 in most base maps, 292 in Deluxe and mod maps.

    // Heights in stored order, height_columns values per row. How rows and columns map to
    // world axes and to the ground texture has not been compared with the original.
    std::uint32_t height_columns;
    std::uint32_t height_rows;
    std::vector<std::uint16_t> heights;

    std::string terrain;                  // Logical path of the EFT, e.g. "mod:Maps/campaign.eft".
    std::vector<std::string> prototypes;  // Logical paths, in table order.
};

// Throws Error for malformed input and for revisions other than 291 and 292.
E4mHeader read_e4m_header(std::span<const std::byte> data);
}
