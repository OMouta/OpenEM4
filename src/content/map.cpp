#include "content/map.hpp"

namespace content {
MapTerrain load_map_terrain(Roots roots, std::string_view logical_map) {
    MapTerrain result;
    result.map = read_logical(roots, logical_map, [](std::span<const std::byte> data) { return read_e4m(data); });
    std::size_t terrain_root = 0;
    result.terrain_file = reading(logical_map, [&] { return find_logical(roots, result.map.terrain, &terrain_root); });
    result.terrain = reading(logical_map, [&] {
        return reading(result.map.terrain + " in " + root_name(terrain_root), [&] {
            std::error_code error;
            const std::uintmax_t size = std::filesystem::file_size(result.terrain_file, error);
            if (error) throw Error("cannot size the file");
            return read_eft_layout(read_file_start(result.terrain_file, EftLayout::header_bytes), size);
        });
    });
    return result;
}
}
