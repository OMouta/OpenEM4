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
// unit and normals have length 256. Units of the remaining fields are not established.
struct V3oVertex {
    std::array<std::int32_t, 3> position;
    std::array<std::int32_t, 3> normal;
    std::array<std::int32_t, 2> uv;
    std::array<std::int32_t, 4> rest;
};

struct V3oTriangle {
    std::array<std::uint32_t, 3> vertices;  // Zero-based. The file stores them one-based.
    std::array<std::int32_t, 16> rest;
};

struct V3oModel {
    std::string version;  // VNUM, empty when the file has none.
    std::vector<V3oSurface> surfaces;
    std::vector<V3oVertex> vertices;
    std::vector<V3oTriangle> triangles;
    std::optional<std::array<std::int32_t, 6>> box;  // BOX record: min x, y, z then max x, y, z.
};

// Reads a packed or plain-text static model. Throws Error for malformed input and for
// animated models, whose records are not decoded yet.
V3oModel read_v3o(std::span<const std::byte> data);
}
