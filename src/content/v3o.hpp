#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace content {
struct V3oSurface {
    std::string name;
    std::string texture;              // File name as written, no directory.
    std::vector<std::string> fields;  // Every value of the SRF record, including the two above.
};

// Values are kept as stored. In the base ambulance model, positions are hundredths of a model
// unit and normals have length 256. Units of the remaining fields are not established. In a
// skeletal model the position and normal are in the space of the one bone that moves the vertex
// without a V3oBlend.
struct V3oVertex {
    std::array<std::int32_t, 3> position;
    std::array<std::int32_t, 3> normal;
    std::array<std::int32_t, 2> uv;
    std::array<std::int32_t, 4> rest;  // The last is zero for records with 11 values.
};

struct V3oTriangle {
    std::array<std::uint32_t, 3> vertices;  // Zero-based. The file stores them one-based.
    std::array<std::int32_t, 16> rest;  // The last is zero for records with 19 values.
};

// One frame of a vertex ("muscle") animation: an M record and the A records under it.
// Values are kept as stored. The positions read as offsets from the base vertex: added to it,
// they keep the model's shape in 223 of the 225 base models with frames.
struct V3oMuscleFrame {
    struct Vertex {
        std::uint32_t vertex;  // Zero-based. The file stores it one-based.
        std::array<std::int32_t, 3> position;
        std::optional<std::array<std::int32_t, 3>> normal;  // Records with 12 values hold none.
    };
    std::string name;    // Animation name with a frame number appended, e.g. "open0".
    std::int32_t value;  // Second field of the M record.
    std::vector<Vertex> vertices;
};

// A bone of a skeletal model: a K record. Its animation frames are in a separate .vmo file
// beside the model, which names the bones in the same order.
struct V3oBone {
    struct Weight {
        std::uint32_t vertex;  // Zero-based. The file stores it one-based.
        std::int32_t weight;   // 1024 when the bone alone moves the vertex.
    };
    std::string name;
    // Zero-based, or none. The file stores them one-based with 0 for none. A parent always
    // comes before its children.
    std::optional<std::uint32_t> parent, next_sibling, first_child;
    std::array<std::int32_t, 6> bounds;   // Min x, y, z then max x, y, z of its vertices, in its space.
    std::array<std::int32_t, 16> matrix;  // 16384 is 1. The identity in every base model.
    std::array<std::int32_t, 8> rest;
    std::vector<Weight> weights;
};

// A vertex moved by more than one bone: its position and normal in the space of one more of
// them. A BP record.
struct V3oBlend {
    std::uint32_t vertex;  // Zero-based, like bone. The file stores both one-based.
    std::uint32_t bone;
    std::array<std::int32_t, 3> position;
    std::array<std::int32_t, 3> normal;
};

struct V3oModel {
    std::string version;  // VNUM, empty when the file has none.
    std::vector<V3oSurface> surfaces;
    std::vector<V3oVertex> vertices;
    std::vector<V3oTriangle> triangles;
    std::optional<std::array<std::int32_t, 6>> box;  // BOX record: min x, y, z then max x, y, z.
    std::vector<V3oMuscleFrame> muscle_frames;
    std::vector<V3oBone> bones;  // Empty unless the model is skeletal.
    std::vector<V3oBlend> blends;
};

// Reads a packed or plain-text model, with its vertex animation frames and bones if it has them.
// Throws Error for malformed input.
V3oModel read_v3o(std::span<const std::byte> data);
}
