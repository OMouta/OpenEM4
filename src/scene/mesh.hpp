#pragma once
#include "content/map.hpp"
#include "content/prototype.hpp"
#include "scene/math.hpp"
#include <cstdint>
#include <vector>

namespace scene {
struct Vertex {
    float position[3];
    float normal[3];
    float uv[2];
};

// A run of indices drawn with one surface's texture.
struct MeshGroup {
    std::uint32_t surface;
    std::uint32_t first_index;
    std::uint32_t index_count;
};

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<MeshGroup> groups;  // Ordered by surface.
};

// Converts a model to floating-point vertices: positions in model units (stored value / 100),
// unit-length normals (/ 256) and texture coordinates (/ 1024). Triangles are grouped by the
// surface each names. Throws content::Error if a triangle names a surface the model lacks. A
// skeletal model's vertices stay in the space of their bones until skin places them.
Mesh build_mesh(const content::V3oModel& model);

// The centre of the box around the vertices a group's triangles use.
Vec3 group_centre(const Mesh& mesh, const MeshGroup& group);

// A position and nine rotation values as a transform. The rotation values are the rows of a
// matrix applied to column vectors. On the base ambulance this closes both doors flush.
Mat4 placement(const std::array<float, 3>& position, const std::array<float, 9>& rotation);

// The ground under one terrain tile: a vertex at every height sample the tile covers, with the
// tile's texture stretched across it. Throws content::Error if the height grid's samples do
// not fall on tile edges.
Mesh build_terrain_tile(const content::E4mMap& map, const content::EftLayout& layout, std::uint32_t column, std::uint32_t row);
}
