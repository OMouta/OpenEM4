#include "content/packed.hpp"
#include "content/error.hpp"
#include <algorithm>
#include <array>
#include <string>
#include <zlib.h>

namespace content {
namespace {
// The largest base-game model inflates to 5 MiB and the largest installed image is 16 MiB.
constexpr std::size_t max_payload_size = 64 * 1024 * 1024;
constexpr std::size_t header_size = 20;
constexpr std::array signature{std::byte{0xD3}, std::byte{0xC0}, std::byte{0x37}, std::byte{0x13}};

std::uint32_t u32_at(std::span<const std::byte> data, std::size_t offset) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) value |= std::to_integer<std::uint32_t>(data[offset + i]) << (8 * i);
    return value;
}
}

bool is_packed(std::span<const std::byte> data) {
    return data.size() >= signature.size() && std::equal(signature.begin(), signature.end(), data.begin());
}

// Layout: signature, 4 bytes, inflated size, 8 bytes, then one zlib stream to end of file.
std::vector<std::byte> inflate_packed(std::span<const std::byte> data, bool* cut) {
    if (cut) *cut = false;
    if (data.size() < header_size) throw Error("packed file is shorter than its header");
    const std::size_t declared = u32_at(data, 8);
    const std::size_t compressed = data.size() - header_size;
    // Deflate cannot expand by more than about 1032 to 1.
    if (declared > max_payload_size || declared / 1032 > compressed) {
        throw Error("packed file declares " + std::to_string(declared) + " bytes from " + std::to_string(compressed) +
                    " compressed bytes");
    }

    std::vector<std::byte> payload(declared);
    z_stream stream{};
    stream.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(data.data() + header_size));
    stream.avail_in = static_cast<uInt>(compressed);
    stream.next_out = reinterpret_cast<Bytef*>(payload.data());
    stream.avail_out = static_cast<uInt>(declared);
    if (inflateInit(&stream) != Z_OK) throw Error("zlib failed to initialise");
    const int status = inflate(&stream, Z_FINISH);
    const std::size_t produced = stream.total_out;
    const std::size_t unread = stream.avail_in;
    const std::string damage = stream.msg ? stream.msg : "";
    inflateEnd(&stream);

    // 130 base-game models, most of LA Mod's and all 755 packed .dds images stop without the final
    // deflate block and checksum. zlib reports those as Z_BUF_ERROR, so the declared size
    // decides completeness.
    if (status != Z_STREAM_END && status != Z_BUF_ERROR) throw Error("packed stream is damaged: " + damage);
    // Three base-game models and one of a mod end early: each holds a whole number of 65,536-byte
    // pieces of compressed data and stops inside its last animation frames.
    if (cut && status == Z_BUF_ERROR && produced < declared && unread == 0) {
        payload.resize(produced);
        *cut = true;
        return payload;
    }
    if (produced != declared) {
        throw Error("packed file inflated to " + std::to_string(produced) + " bytes, header declares " + std::to_string(declared));
    }
    if (unread != 0) {
        throw Error(std::to_string(unread) + " compressed bytes remain after the declared " + std::to_string(declared) + " bytes");
    }
    return payload;
}
}
