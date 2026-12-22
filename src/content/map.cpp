#include "content/map.hpp"

namespace content {
namespace {
EftLayout layout_of(const std::filesystem::path& file, const std::string& logical, std::size_t root) {
    return reading(logical + " in " + root_name(root), [&] {
        std::error_code error;
        const std::uintmax_t size = std::filesystem::file_size(file, error);
        if (error) throw Error("cannot size the file");
        return read_eft_layout(read_file_start(file, EftLayout::header_bytes), size);
    });
}
}

EftLayout read_terrain_layout(Roots roots, const E4mMap& map) {
    std::size_t root = 0;
    const std::filesystem::path file = find_logical(roots, map.terrain, &root);
    return layout_of(file, map.terrain, root);
}

MapTerrain load_map_terrain(Roots roots, std::string_view logical_map) {
    MapTerrain result;
    result.map = read_logical(roots, logical_map, [](std::span<const std::byte> data) { return read_e4m(data); });
    result.terrain_file = reading(logical_map, [&] { return find_logical(roots, result.map.terrain, &result.terrain_root); });
    result.terrain = reading(logical_map, [&] { return layout_of(result.terrain_file, result.map.terrain, result.terrain_root); });
    return result;
}

std::vector<std::byte> read_terrain_tiles(const MapTerrain& map, std::string_view logical_map) {
    return reading(logical_map, [&] {
        return reading(map.map.terrain + " in " + root_name(map.terrain_root), [&] {
            const std::uint64_t size = map.terrain.tile_offset(0, map.terrain.rows);
            // One byte more tells a file that has grown from one that has not.
            std::vector<std::byte> data = read_file_start(map.terrain_file, static_cast<std::size_t>(size) + 1);
            if (data.size() != size) {
                throw Error("the file no longer holds the " + std::to_string(size) + " bytes it held when the map loaded");
            }
            const EftLayout again = read_eft_layout(std::span(data).first(EftLayout::header_bytes), data.size());
            if (again.columns != map.terrain.columns || again.rows != map.terrain.rows) {
                throw Error("the file's grid is now " + std::to_string(again.columns) + " by " + std::to_string(again.rows) + " tiles, " +
                            std::to_string(map.terrain.columns) + " by " + std::to_string(map.terrain.rows) + " when the map loaded");
            }
            return data;
        });
    });
}
}
