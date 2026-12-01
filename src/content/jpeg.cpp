#include "content/jpeg.hpp"
#include "content/error.hpp"
#include <limits>
#include <string>

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 16384
#include <stb_image.h>

namespace content {
bool is_jpeg(std::span<const std::byte> data) {
    return data.size() >= 3 && data[0] == std::byte{0xFF} && data[1] == std::byte{0xD8} && data[2] == std::byte{0xFF};
}

JpegImage read_jpeg(std::span<const std::byte> data) {
    if (data.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) throw Error("JPEG file is larger than 2 GiB");
    int width = 0, height = 0, channels = 0;
    stbi_uc* decoded = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(data.data()), static_cast<int>(data.size()), &width, &height, &channels, 4);
    if (!decoded) throw Error(std::string("JPEG image does not decode: ") + stbi_failure_reason());
    JpegImage image{.width = static_cast<std::uint32_t>(width), .height = static_cast<std::uint32_t>(height), .pixels = {}};
    image.pixels.assign(decoded, decoded + std::size_t{image.width} * image.height * 4);
    stbi_image_free(decoded);
    return image;
}
}
