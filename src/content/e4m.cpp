#include "content/e4m.hpp"
#include "content/bytes.hpp"
#include "content/error.hpp"

namespace content {
namespace {
// Two outlines follow the terrain name, each a point list and a bounding box. Their meaning is
// not established, so they are checked for shape and skipped.
void skip_outline(ByteReader& reader) {
    if (const std::uint32_t marker = reader.u32(); marker != 0x102) {
        reader.back(4);
        reader.fail("expected outline marker 258, found " + std::to_string(marker));
    }
    const std::uint32_t points = reader.count(12, "outline point");
    reader.skip(std::size_t{points} * 12 + 4 + 24);
}
}

E4mHeader read_e4m_header(std::span<const std::byte> data) {
    ByteReader reader(data, "E4M");
    if (reader.u32() != 0x4D334D45) throw Error("not an E4M map, the file does not start with EM3M");
    const std::uint32_t version = reader.u32();
    E4mHeader header{};
    header.revision = reader.u32();
    if (version != 0x103 || (header.revision != 291 && header.revision != 292)) {
        throw Error("E4M version " + std::to_string(version) + " revision " + std::to_string(header.revision) +
                    " is not supported");
    }
    if (header.revision == 292) reader.skip(1);
    reader.skip(4);

    constexpr std::uint32_t max_side = 4097;
    header.height_columns = reader.u32();
    header.height_rows = reader.u32();
    if (header.height_columns < 1 || header.height_columns > max_side || header.height_rows < 1 || header.height_rows > max_side) {
        reader.back(8);
        reader.fail("height grid of " + std::to_string(header.height_columns) + " by " +
                    std::to_string(header.height_rows) + " is outside 1 to " + std::to_string(max_side));
    }
    const std::size_t samples = std::size_t{header.height_columns} * header.height_rows;
    if (samples > reader.remaining() / 2) reader.fail("file ends inside the height grid");
    header.heights.reserve(samples);
    for (std::size_t i = 0; i < samples; ++i) header.heights.push_back(reader.u16());

    header.terrain = reader.ascii_string();
    reader.skip(1);
    skip_outline(reader);
    skip_outline(reader);
    reader.skip(4);

    // Each entry is a name and a 16-bit value that is zero in every installed map.
    const std::uint32_t prototypes = reader.count(6, "prototype");
    header.prototypes.reserve(prototypes);
    for (std::uint32_t i = 0; i < prototypes; ++i) {
        header.prototypes.push_back(reader.utf16_string());
        reader.skip(2);
    }
    return header;
}
}
