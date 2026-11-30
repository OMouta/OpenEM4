#include "content/map.hpp"

namespace content {
MapTerrain load_map_terrain(Roots roots, std::string_view logical_map) {
    MapTerrain result;
    result.map = reading(logical_map, [&] { return read_e4m(read_file(find_logical(roots, logical_map))); });
    result.terrain_file = reading(logical_map, [&] { return find_logical(roots, result.map.terrain); });
    result.terrain = reading(logical_map, [&] {
        return reading(result.map.terrain, [&] {
            std::error_code error;
            const std::uintmax_t size = std::filesystem::file_size(result.terrain_file, error);
            if (error) throw Error("cannot size " + result.terrain_file.generic_string());
            return read_eft_layout(read_file_start(result.terrain_file, EftLayout::header_bytes), size);
        });
    });
    return result;
}
}
