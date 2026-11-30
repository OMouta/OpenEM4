#include "scene/mesh.hpp"
#include "content/error.hpp"
#include <algorithm>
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

Mat4 child_transform(const content::PrototypeChild& child) {
    Mat4 transform;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) transform.at(row, column) = child.rotation[row * 3 + column];
        transform.at(row, 3) = child.position[row];
    }
    return transform;
}
}
