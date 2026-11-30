#include "content/dds.hpp"
#include "content/error.hpp"

namespace content {
DdsInfo read_dds_header(std::span<const std::byte> data) {
    const auto u32 = [&](std::size_t offset) {
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < 4; ++i) value |= std::to_integer<std::uint32_t>(data[offset + i]) << (8 * i);
        return value;
    };
    constexpr std::uint32_t magic = 0x20534444;  // "DDS "
    constexpr std::uint32_t pixel_format_has_four_cc = 0x4;
    if (data.size() < 128 || u32(0) != magic || u32(4) != 124 || u32(76) != 32) {
        throw Error("not a DDS header");
    }

    DdsInfo info{.width = u32(16), .height = u32(12), .four_cc = {}};
    if (u32(80) & pixel_format_has_four_cc) {
        for (std::size_t i = 0; i < 4; ++i) info.four_cc += std::to_integer<char>(data[84 + i]);
    }
    return info;
}
}
