#pragma once
#include "content/e4p.hpp"
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace content {
// The kinds of mover Specs/terrain.xml rates, in the order its terrains list them. A prototype's
// TerrainClass selects one by its number here: in the installed prototypes 1 to 6 and 8 to 10
// mark cars, emergency vehicles, offroad vehicles, trains, the fire boat, ships, helicopters,
// civilians and squad members, and 0 marks prototypes that do not move. The numbers of diver
// and of squadcar to traffic follow from the file's order alone; no prototype uses them.
enum class MoverClass { anything, car, truck, offroad, track, boat, ship, diver, airplane, civilian, squad, squadcar, helilanding, animal, virtualfloor, traffic };
inline constexpr std::size_t mover_class_count = 16;

// One terrain a virtual object can set. For each class, the editor manual's "how fast it may move"
// there: 0 where it may not enter, otherwise 0.3, 0.5 or 1 in the installed file.
struct TerrainRule {
    std::string name;
    // Indexed by MoverClass. Empty where the terrain gives the class no value, as the installed
    // file does for anything in 23 terrains and for diver in one.
    std::array<std::optional<float>, mover_class_count> factors;
};

// Reads Specs/terrain.xml. Throws Error for a class name not in MoverClass, a value that is not
// a number from 0 to 1, a terrain named twice or a class given twice in one terrain.
std::vector<TerrainRule> read_terrain_rules(std::span<const std::byte> data);

// The class a prototype's TerrainClass attribute selects. Throws Error if it has none or the
// number is outside 0 to 15.
MoverClass mover_class(const E4pFile& prototype);
}
