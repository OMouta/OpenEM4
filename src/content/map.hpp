#pragma once
#include "content/e4m.hpp"
#include "content/eft.hpp"
#include "content/files.hpp"
#include <cstddef>
#include <filesystem>
#include <string_view>
#include <vector>

namespace content {
struct MapTerrain {
    E4mMap map;
    std::filesystem::path terrain_file;
    std::size_t terrain_root = 0;  // The index of the root terrain_file is in.
    EftLayout terrain;
};

// Loads a map and finds and validates the ground texture it names. The texture's
// tiles stay on disk. Errors name the logical file that failed and the map that named it.
MapTerrain load_map_terrain(Roots roots, std::string_view logical_map);

// The layout of the ground texture a map names, found and validated the same way.
EftLayout read_terrain_layout(Roots roots, const E4mMap& map);

// The terrain file of a map load_map_terrain loaded, read again for its tiles: exactly the bytes
// the layout it validated covers, so every tile_offset lies inside them. Reads at most one byte
// more than that. Throws Error naming the map and the terrain if the file no longer has that
// size or that header.
std::vector<std::byte> read_terrain_tiles(const MapTerrain& map, std::string_view logical_map);
}
