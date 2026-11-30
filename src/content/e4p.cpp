#include "content/e4p.hpp"
#include "content/bytes.hpp"
#include "content/error.hpp"
#include <algorithm>
#include <array>
#include <bit>

namespace content {
namespace {
constexpr std::size_t max_depth = 32;

void marker(ByteReader& reader) {
    if (const std::uint32_t value = reader.u32(); value != 1) {
        reader.back(4);
        reader.fail("expected marker 1, found " + std::to_string(value));
    }
}

E4pElement element(ByteReader& reader, std::size_t depth) {
    if (depth > max_depth) reader.fail("elements nest deeper than " + std::to_string(max_depth));
    marker(reader);
    E4pElement result;
    result.name = reader.utf16_string();

    // The smallest element is a marker, an empty name and two zero counts. No room is reserved:
    // each depth would hold room for as many children as the rest of the file could fit.
    const std::uint32_t children = reader.count(16, "child");
    for (std::uint32_t i = 0; i < children; ++i) result.children.push_back(element(reader, depth + 1));

    // The smallest attribute is an empty name, a type and a four-byte value.
    const std::uint32_t attributes = reader.count(12, "attribute");
    result.attributes.reserve(attributes);
    for (std::uint32_t i = 0; i < attributes; ++i) {
        E4pAttribute attribute;
        attribute.name = reader.utf16_string();
        switch (const std::uint32_t type = reader.u32()) {
        case 1: attribute.value = std::bit_cast<std::int32_t>(reader.u32()); break;
        case 2: attribute.value = std::bit_cast<float>(reader.u32()); break;
        case 4: attribute.value = reader.utf16_string(); break;
        default:
            reader.back(4);
            reader.fail("attribute '" + attribute.name + "' has unsupported type " + std::to_string(type));
        }
        result.attributes.push_back(std::move(attribute));
    }
    return result;
}
}

const E4pValue* E4pElement::attribute(std::string_view attribute_name) const {
    for (const E4pAttribute& candidate : attributes) {
        if (candidate.name == attribute_name) return &candidate.value;
    }
    return nullptr;
}

E4pFile read_e4p(std::span<const std::byte> data) {
    // Two base-game person prototypes are UTF-16 XML text under the same extension.
    constexpr std::array xml_start{std::byte{0xFF}, std::byte{0xFE}, std::byte{'<'}, std::byte{0}};
    if (data.size() >= xml_start.size() && std::equal(xml_start.begin(), xml_start.end(), data.begin())) {
        throw Error("E4P is XML text, only the binary form is supported");
    }
    ByteReader reader(data, "E4P");
    E4pFile file;
    file.path = reader.utf16_string();
    marker(reader);
    file.root = element(reader, 0);
    if (reader.remaining() != 0) {
        reader.fail(std::to_string(reader.remaining()) + " bytes follow the root element");
    }
    return file;
}
}
