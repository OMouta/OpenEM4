#include "content/tga.hpp"
#include "content/bytes.hpp"
#include "content/error.hpp"
#include <algorithm>
#include <string>

namespace content {
TgaImage read_tga(std::span<const std::byte> data) {
    ByteReader reader(data, "TGA");
    const std::uint8_t id_length = reader.u8();
    const std::uint8_t colour_map = reader.u8();
    const std::uint8_t type = reader.u8();
    if (colour_map != 0 || (type != 2 && type != 10)) {
        reader.fail("image type " + std::to_string(type) + " with colour map " + std::to_string(colour_map) + " is not supported, only true colour");
    }
    reader.skip(9);
    TgaImage image{.width = reader.u16(), .height = reader.u16(), .pixels = {}};
    const std::uint8_t bits = reader.u8();
    const std::uint8_t descriptor = reader.u8();
    if (bits != 24 && bits != 32) reader.fail(std::to_string(bits) + " bits per pixel are not supported");
    if (image.width == 0 || image.height == 0) reader.fail("image has no pixels");
    // The viewer draws no image larger than this, and a run-length image may claim 32 pixels for
    // each byte it holds, so the side is checked before the pixels are allocated.
    constexpr std::uint32_t max_side = 16384;
    if (image.width > max_side || image.height > max_side) {
        reader.fail("image of " + std::to_string(image.width) + " by " + std::to_string(image.height) + " pixels is larger than 16384 a side");
    }
    reader.skip(id_length);

    // A run-length packet takes at least four bytes, a header and a 24-bit pixel, for 128 pixels.
    const std::size_t count = std::size_t{image.width} * image.height;
    if (count > reader.remaining() * (type == 10 ? 32 : 1)) reader.fail("file is too short for " + std::to_string(count) + " pixels");
    image.pixels.resize(count * 4);
    const auto pixel = [&](std::size_t at) {
        image.pixels[at * 4 + 2] = reader.u8();
        image.pixels[at * 4 + 1] = reader.u8();
        image.pixels[at * 4 + 0] = reader.u8();
        image.pixels[at * 4 + 3] = bits == 32 ? reader.u8() : 255;
    };
    for (std::size_t at = 0; at < count;) {
        if (type == 2) {
            pixel(at++);
            continue;
        }
        const std::uint8_t header = reader.u8();
        const std::size_t run = std::size_t{header & 0x7Fu} + 1;
        if (run > count - at) reader.fail("a packet runs past the last pixel");
        if (header & 0x80) {
            pixel(at);
            for (std::size_t i = 1; i < run; ++i) std::copy_n(image.pixels.begin() + static_cast<std::ptrdiff_t>(at * 4), 4, image.pixels.begin() + static_cast<std::ptrdiff_t>((at + i) * 4));
        } else {
            for (std::size_t i = 0; i < run; ++i) pixel(at + i);
        }
        at += run;
    }
    // Rows are stored bottom first unless bit 5 of the descriptor says otherwise.
    if (!(descriptor & 0x20)) {
        const std::size_t row = std::size_t{image.width} * 4;
        for (std::uint32_t y = 0; y < image.height / 2; ++y) {
            std::swap_ranges(image.pixels.begin() + static_cast<std::ptrdiff_t>(y * row), image.pixels.begin() + static_cast<std::ptrdiff_t>((y + 1) * row),
                             image.pixels.begin() + static_cast<std::ptrdiff_t>((image.height - 1 - y) * row));
        }
    }
    return image;
}
}
