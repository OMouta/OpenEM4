#include "content/jpeg.hpp"
#include "content/error.hpp"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <string>

namespace {
// stb_image allocates through operator new, so what it holds counts with the rest of the
// program's heap, and a failed allocation fails the decode rather than the program.
void* stb_allocate(std::size_t size) noexcept {
    try {
        return ::operator new(size);
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
}
[[maybe_unused]] void* stb_reallocate(void* block, std::size_t old_size, std::size_t new_size) noexcept {
    void* moved = stb_allocate(new_size);
    if (moved && block) std::memcpy(moved, block, std::min(old_size, new_size));
    if (moved) ::operator delete(block);
    return moved;
}
void stb_free(void* block) noexcept { ::operator delete(block); }
}

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 16384
#define STBI_MALLOC(size) stb_allocate(size)
#define STBI_REALLOC_SIZED(block, old_size, new_size) stb_reallocate(block, old_size, new_size)
#define STBI_FREE(block) stb_free(block)
#include <stb_image.h>

namespace content {
bool is_jpeg(std::span<const std::byte> data) {
    return data.size() >= 3 && data[0] == std::byte{0xFF} && data[1] == std::byte{0xD8} && data[2] == std::byte{0xFF};
}

JpegImage read_jpeg(std::span<const std::byte> data) {
    if (data.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) throw Error("JPEG file is larger than 2 GiB");
    const auto* bytes = reinterpret_cast<const stbi_uc*>(data.data());
    const int size = static_cast<int>(data.size());
    int width = 0, height = 0, channels = 0;
    if (!stbi_info_from_memory(bytes, size, &width, &height, &channels)) throw Error(std::string("JPEG image does not decode: ") + stbi_failure_reason());
    // stb_image sizes its buffers from the header before it reads any pixel, and decodes data that
    // ends early as if zeros followed. Like the packed container's, a JPEG may decode to at most
    // 1,032 times its own size: the one installed JPEG decodes to 363 times its size.
    const std::uint64_t decoded = std::uint64_t{static_cast<std::uint32_t>(width)} * static_cast<std::uint32_t>(height) * 4;
    if (decoded > std::uint64_t{1032} * data.size()) {
        throw Error("JPEG of " + std::to_string(width) + " by " + std::to_string(height) + " pixels in " + std::to_string(data.size()) +
                    " bytes would decode to more than 1,032 times its size");
    }
    const std::unique_ptr<stbi_uc, void (*)(void*)> pixels(stbi_load_from_memory(bytes, size, &width, &height, &channels, 4), stbi_image_free);
    if (!pixels) throw Error(std::string("JPEG image does not decode: ") + stbi_failure_reason());
    JpegImage image{.width = static_cast<std::uint32_t>(width), .height = static_cast<std::uint32_t>(height), .pixels = {}};
    image.pixels.assign(pixels.get(), pixels.get() + std::size_t{image.width} * image.height * 4);
    return image;
}
}
