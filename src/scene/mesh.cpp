#include "scene/mesh.hpp"
#include "content/error.hpp"
#include <algorithm>
#include <cmath>
#include <string>

namespace scene {
Mesh build_mesh(const content::V3oModel& model) {
    // In every multi-surface base-game model this field runs from 1 to the surface count.
    constexpr std::size_t surface_field = 4;

    Mesh mesh;
    mesh.vertices.reserve(model.vertices.size());
    for (const content::V3oVertex& source : model.vertices) {
        Vertex vertex;
        for (int i = 0; i < 3; ++i) vertex.position[i] = static_cast<float>(source.position[i]) / 100;
        for (int i = 0; i < 3; ++i) vertex.normal[i] = static_cast<float>(source.normal[i]) / 256;
        for (int i = 0; i < 2; ++i) vertex.uv[i] = static_cast<float>(source.uv[i]) / 1024;
        mesh.vertices.push_back(vertex);
    }

    std::vector<const content::V3oTriangle*> ordered;
    ordered.reserve(model.triangles.size());
    for (const content::V3oTriangle& triangle : model.triangles) {
        const std::int32_t surface = triangle.rest[surface_field];
        if (surface < 1 || static_cast<std::size_t>(surface) > model.surfaces.size()) {
            throw content::Error("triangle names surface " + std::to_string(surface) + " of " + std::to_string(model.surfaces.size()));
        }
        ordered.push_back(&triangle);
    }
    std::ranges::stable_sort(ordered, {}, [](const content::V3oTriangle* triangle) { return triangle->rest[surface_field]; });

    mesh.indices.reserve(ordered.size() * 3);
    for (const content::V3oTriangle* triangle : ordered) {
        const auto surface = static_cast<std::uint32_t>(triangle->rest[surface_field] - 1);
        if (mesh.groups.empty() || mesh.groups.back().surface != surface) {
            mesh.groups.push_back({.surface = surface, .first_index = static_cast<std::uint32_t>(mesh.indices.size()), .index_count = 0});
        }
        mesh.indices.insert(mesh.indices.end(), triangle->vertices.begin(), triangle->vertices.end());
        mesh.groups.back().index_count += 3;
    }
    return mesh;
}

Vec3 group_centre(const Mesh& mesh, const MeshGroup& group) {
    Vec3 low{1e30f, 1e30f, 1e30f}, high{-1e30f, -1e30f, -1e30f};
    for (std::uint32_t i = group.first_index; i < group.first_index + group.index_count; ++i) {
        const Vertex& vertex = mesh.vertices[mesh.indices[i]];
        for (int axis = 0; axis < 3; ++axis) {
            low[axis] = std::min(low[axis], vertex.position[axis]);
            high[axis] = std::max(high[axis], vertex.position[axis]);
        }
    }
    return {(low[0] + high[0]) / 2, (low[1] + high[1]) / 2, (low[2] + high[2]) / 2};
}

Mat4 placement(const std::array<float, 3>& position, const std::array<float, 9>& rotation) {
    Mat4 transform;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) transform.at(row, column) = rotation[row * 3 + column];
        transform.at(row, 3) = position[row];
    }
    return transform;
}

Mesh build_terrain_tile(const content::E4mMap& map, const content::EftLayout& layout, std::uint32_t column, std::uint32_t row) {
    // The height grid spans 16 tiles a side, so each tile must cover a whole number of cells.
    if ((map.height_columns - 1) % 16 != 0 || (map.height_rows - 1) % 16 != 0) {
        throw content::Error("height grid of " + std::to_string(map.height_columns) + " by " + std::to_string(map.height_rows) +
                             " does not divide into 16 tiles a side");
    }
    const std::uint32_t cells_x = (map.height_columns - 1) / 16, cells_y = (map.height_rows - 1) / 16;
    const std::uint32_t first_column = (column + (16 - layout.columns) / 2) * cells_x;
    const std::uint32_t first_row = (row + (16 - layout.rows) / 2) * cells_y;

    const auto point = [&](std::int64_t sample_column, std::int64_t sample_row) {
        const auto [x, y, z] = map.ground_point(static_cast<std::uint32_t>(std::clamp<std::int64_t>(sample_column, 0, map.height_columns - 1)),
                                                static_cast<std::uint32_t>(std::clamp<std::int64_t>(sample_row, 0, map.height_rows - 1)));
        return Vec3{x, y, z};
    };

    Mesh mesh;
    for (std::uint32_t j = 0; j <= cells_y; ++j) {
        for (std::uint32_t i = 0; i <= cells_x; ++i) {
            const std::int64_t sample_column = first_column + i, sample_row = first_row + j;
            const Vec3 here = point(sample_column, sample_row);
            // Slope from the neighbouring samples. Rows run toward smaller y.
            const Vec3 east = point(sample_column + 1, sample_row) - point(sample_column - 1, sample_row);
            const Vec3 north = point(sample_column, sample_row - 1) - point(sample_column, sample_row + 1);
            const Vec3 normal = normalized(cross(east, north));
            mesh.vertices.push_back({.position = {here[0], here[1], here[2]},
                                     .normal = {normal[0], normal[1], normal[2]},
                                     .uv = {static_cast<float>(i) / static_cast<float>(cells_x), static_cast<float>(j) / static_cast<float>(cells_y)}});
        }
    }
    for (std::uint32_t j = 0; j < cells_y; ++j) {
        for (std::uint32_t i = 0; i < cells_x; ++i) {
            const std::uint32_t top_left = j * (cells_x + 1) + i, bottom_left = top_left + cells_x + 1;
            // Counter-clockwise seen from above.
            mesh.indices.insert(mesh.indices.end(), {top_left, bottom_left, bottom_left + 1, top_left, bottom_left + 1, top_left + 1});
        }
    }
    mesh.groups.push_back({.surface = 0, .first_index = 0, .index_count = static_cast<std::uint32_t>(mesh.indices.size())});
    return mesh;
}
}
