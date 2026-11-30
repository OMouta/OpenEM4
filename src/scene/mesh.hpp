#pragma once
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
// surface each names. Throws content::Error if a triangle names a surface the model lacks.
Mesh build_mesh(const content::V3oModel& model);

// Where a child prototype sits relative to its parent. The nine rotation values are read as
// rows of a matrix applied to column vectors. Not yet compared with the original.
Mat4 child_transform(const content::PrototypeChild& child);
}
