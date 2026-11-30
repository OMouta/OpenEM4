#include "content/dds.hpp"
#include "content/error.hpp"
#include <algorithm>

namespace content {
namespace {
constexpr std::size_t header_size = 128;

std::uint32_t u32_at(std::span<const std::byte> data, std::size_t offset) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) value |= std::to_integer<std::uint32_t>(data[offset + i]) << (8 * i);
    return value;
}
}

DdsInfo read_dds_header(std::span<const std::byte> data) {
    constexpr std::uint32_t magic = 0x20534444;  // "DDS "
    constexpr std::uint32_t pixel_format_has_four_cc = 0x4;
    if (data.size() < header_size || u32_at(data, 0) != magic || u32_at(data, 4) != 124 || u32_at(data, 76) != 32) {
        throw Error("not a DDS header");
    }

    DdsInfo info{.width = u32_at(data, 16), .height = u32_at(data, 12), .four_cc = {}};
    if (u32_at(data, 80) & pixel_format_has_four_cc) {
        for (std::size_t i = 0; i < 4; ++i) info.four_cc += std::to_integer<char>(data[84 + i]);
    }
    return info;
}

DdsImage read_dds(std::span<const std::byte> data) {
    constexpr std::uint32_t has_mip_count = 0x20000;
    constexpr std::uint32_t max_side = 16384;
    DdsImage image{.info = read_dds_header(data), .levels = {}};
    const std::size_t block_bytes = image.info.four_cc == "DXT1" ? 8 : image.info.four_cc == "DXT3" || image.info.four_cc == "DXT5" ? 16 : 0;
    if (block_bytes == 0) {
        throw Error("DDS pixel format '" + image.info.four_cc + "' is not supported, only DXT1, DXT3 and DXT5");
    }
    if (image.info.width < 1 || image.info.width > max_side || image.info.height < 1 || image.info.height > max_side) {
        throw Error("DDS of " + std::to_string(image.info.width) + " by " + std::to_string(image.info.height) + " pixels is outside 1 to 16384");
    }

    const std::uint32_t declared = (u32_at(data, 8) & has_mip_count) ? std::clamp<std::uint32_t>(u32_at(data, 28), 1, 15) : 1;
    std::size_t offset = header_size;
    std::uint32_t width = image.info.width, height = image.info.height;
    for (std::uint32_t level = 0; level < declared; ++level) {
        const std::size_t size = std::size_t{(width + 3) / 4} * ((height + 3) / 4) * block_bytes;
        if (size > data.size() - offset) break;
        image.levels.push_back({.width = width, .height = height, .offset = offset, .size = size});
        offset += size;
        if (width == 1 && height == 1) break;
        width = std::max<std::uint32_t>(1, width / 2);
        height = std::max<std::uint32_t>(1, height / 2);
    }
    if (image.levels.empty()) throw Error("DDS file ends inside its first level");
    return image;
}
}
