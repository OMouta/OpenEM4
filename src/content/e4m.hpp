#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace content {
// An object placed on a map. Fields the reader does not understand are checked for shape and
// skipped, so this holds only what has a known meaning.
struct E4mObject {
    // As stored: 2 for plain objects, 4 houses, 8 vehicles, 16 persons, 8192 open-house parts.
    std::uint32_t type;
    std::uint32_t id;
    std::string name;
    std::string category;   // Equals the prototype's folder name in the maps examined.
    std::string prototype;  // Logical path.
    std::array<float, 3> position;
    std::array<float, 9> rotation;        // Nine values in file order.
    std::array<float, 6> bounds;          // Minimum x, y, z then maximum, in map coordinates.
    std::string animation;                // "none" when the object has no animation set.
    std::vector<std::uint32_t> children;  // IDs of other objects on the map.
};

// A map up to the end of its placed objects. Later sections are not read yet.
struct E4mMap {
    std::uint32_t revision;  // 291 in most base maps, 292 in Deluxe and mod maps.

    // Heights in stored order, height_columns values per row. How rows and columns map to
    // world axes and to the ground texture has not been compared with the original.
    std::uint32_t height_columns;
    std::uint32_t height_rows;
    std::vector<std::uint16_t> heights;

    std::string terrain;                  // Logical path of the EFT, e.g. "mod:Maps/campaign.eft".
    std::vector<std::string> prototypes;  // Logical paths, in table order.
    std::vector<E4mObject> objects;
};

// Throws Error for malformed input, for revisions other than 291 and 292, and for object
// types and record versions the reader does not know.
E4mMap read_e4m(std::span<const std::byte> data);
}
