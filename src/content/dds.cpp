#include "content/dds.hpp"
#include "content/error.hpp"
#include <algorithm>
#include <array>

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
    constexpr std::uint32_t pixel_format_has_alpha = 0x1, pixel_format_has_four_cc = 0x4, pixel_format_rgb = 0x40;
    if (data.size() < header_size || u32_at(data, 0) != magic || u32_at(data, 4) != 124 || u32_at(data, 76) != 32) {
        throw Error("not a DDS header");
    }

    DdsInfo info{.width = u32_at(data, 16), .height = u32_at(data, 12), .four_cc = {}, .pixel_bytes = 0};
    const std::uint32_t flags = u32_at(data, 80);
    if (flags & pixel_format_has_four_cc) {
        for (std::size_t i = 0; i < 4; ++i) info.four_cc += std::to_integer<char>(data[84 + i]);
    } else if ((flags & pixel_format_rgb) && u32_at(data, 92) == 0xFF0000 && u32_at(data, 96) == 0xFF00 && u32_at(data, 100) == 0xFF) {
        // All but two of the installed uncompressed images, of 8 and 16 bits, use these layouts.
        const std::uint32_t bits = u32_at(data, 88);
        if (bits == 24 && !(flags & pixel_format_has_alpha)) info.pixel_bytes = 3;
        if (bits == 32 && (flags & pixel_format_has_alpha) && u32_at(data, 104) == 0xFF000000) info.pixel_bytes = 4;
    }
    return info;
}

DdsImage read_dds(std::span<const std::byte> data) {
    constexpr std::uint32_t has_mip_count = 0x20000;
    constexpr std::uint32_t max_side = 16384;
    DdsImage image{.info = read_dds_header(data), .levels = {}};
    const std::size_t block_bytes = image.info.four_cc == "DXT1" ? 8 : image.info.four_cc == "DXT3" || image.info.four_cc == "DXT5" ? 16 : 0;
    const std::size_t pixel_bytes = image.info.pixel_bytes;
    if (block_bytes == 0 && pixel_bytes == 0) {
        const std::string format = image.info.four_cc.empty() ? "of " + std::to_string(u32_at(data, 88)) + " bits" : "'" + image.info.four_cc + "'";
        throw Error("DDS pixel format " + format + " is not supported, only DXT1, DXT3, DXT5 and blue, green and red bytes with or without alpha");
    }
    if (image.info.width < 1 || image.info.width > max_side || image.info.height < 1 || image.info.height > max_side) {
        throw Error("DDS of " + std::to_string(image.info.width) + " by " + std::to_string(image.info.height) + " pixels is outside 1 to 16384");
    }

    const std::uint32_t declared = (u32_at(data, 8) & has_mip_count) ? std::clamp<std::uint32_t>(u32_at(data, 28), 1, 15) : 1;
    std::size_t offset = header_size;
    std::uint32_t width = image.info.width, height = image.info.height;
    for (std::uint32_t level = 0; level < declared; ++level) {
        const std::size_t size = pixel_bytes ? std::size_t{width} * height * pixel_bytes : std::size_t{(width + 3) / 4} * ((height + 3) / 4) * block_bytes;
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

std::vector<std::uint8_t> read_dds_alpha(std::span<const std::byte> data, const DdsImage& image) {
    const DdsImage::Level& level = image.levels.at(0);
    if (image.info.pixel_bytes != 0) {
        const std::vector<std::uint8_t> rgba = read_dds_rgba(data, image, 0);
        std::vector<std::uint8_t> alpha(rgba.size() / 4);
        for (std::size_t i = 0; i < alpha.size(); ++i) alpha[i] = rgba[4 * i + 3];
        return alpha;
    }
    const std::size_t block_bytes = image.info.four_cc == "DXT1" ? 8 : 16;
    const std::uint32_t blocks_across = (level.width + 3) / 4;
    std::vector<std::uint8_t> alpha(std::size_t{level.width} * level.height);
    for (std::uint32_t block_y = 0; block_y < (level.height + 3) / 4; ++block_y) {
        for (std::uint32_t block_x = 0; block_x < blocks_across; ++block_x) {
            const std::span<const std::byte> block = data.subspan(level.offset + (std::size_t{block_y} * blocks_across + block_x) * block_bytes, block_bytes);
            const auto byte = [&](std::size_t i) { return std::to_integer<std::uint32_t>(block[i]); };
            std::array<std::uint8_t, 16> texels{};
            if (image.info.four_cc == "DXT1") {
                const bool three_colours = (byte(0) | byte(1) << 8) <= (byte(2) | byte(3) << 8);
                const std::uint32_t indices = u32_at(block, 4);
                for (std::uint32_t k = 0; k < 16; ++k) texels[k] = three_colours && ((indices >> (2 * k)) & 3) == 3 ? 0 : 255;
            } else if (image.info.four_cc == "DXT3") {
                for (std::uint32_t k = 0; k < 16; ++k) texels[k] = static_cast<std::uint8_t>(((byte(k / 2) >> (4 * (k % 2))) & 15) * 17);
            } else {
                const std::uint32_t a0 = byte(0), a1 = byte(1);
                std::array<std::uint32_t, 8> palette{a0, a1};
                if (a0 > a1) {
                    for (std::uint32_t j = 1; j < 7; ++j) palette[1 + j] = ((7 - j) * a0 + j * a1) / 7;
                } else {
                    for (std::uint32_t j = 1; j < 5; ++j) palette[1 + j] = ((5 - j) * a0 + j * a1) / 5;
                    palette[6] = 0;
                    palette[7] = 255;
                }
                std::uint64_t indices = 0;
                for (std::size_t i = 0; i < 6; ++i) indices |= std::uint64_t{byte(2 + i)} << (8 * i);
                for (std::uint32_t k = 0; k < 16; ++k) texels[k] = static_cast<std::uint8_t>(palette[(indices >> (3 * k)) & 7]);
            }
            for (std::uint32_t k = 0; k < 16; ++k) {
                const std::uint32_t x = block_x * 4 + k % 4, y = block_y * 4 + k / 4;
                if (x < level.width && y < level.height) alpha[std::size_t{y} * level.width + x] = texels[k];
            }
        }
    }
    return alpha;
}

std::vector<std::uint8_t> read_dds_rgba(std::span<const std::byte> data, const DdsImage& image, std::size_t level) {
    const DdsImage::Level& from = image.levels.at(level);
    const std::size_t pixel_bytes = image.info.pixel_bytes;
    if (pixel_bytes == 0) throw Error("DDS image is not uncompressed");
    std::vector<std::uint8_t> rgba(std::size_t{from.width} * from.height * 4);
    for (std::size_t i = 0; i < rgba.size() / 4; ++i) {
        const std::span<const std::byte> pixel = data.subspan(from.offset + i * pixel_bytes, pixel_bytes);
        for (std::size_t c = 0; c < 3; ++c) rgba[4 * i + c] = std::to_integer<std::uint8_t>(pixel[2 - c]);
        rgba[4 * i + 3] = pixel_bytes == 4 ? std::to_integer<std::uint8_t>(pixel[3]) : 255;
    }
    return rgba;
}
}
