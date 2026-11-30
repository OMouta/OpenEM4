#pragma once
#include "content/e4m.hpp"
#include "content/eft.hpp"
#include "content/files.hpp"
#include <filesystem>
#include <string_view>

namespace content {
struct MapTerrain {
    E4mMap map;
    std::filesystem::path terrain_file;
    EftLayout terrain;
};

// Loads a map and finds and validates the ground texture it names. The texture's
// tiles stay on disk. Errors name the logical file that failed and the map that named it.
MapTerrain load_map_terrain(Roots roots, std::string_view logical_map);
}
