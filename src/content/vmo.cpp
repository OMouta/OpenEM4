#include "content/vmo.hpp"
#include "content/bytes.hpp"
#include "content/error.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace content {
namespace {
// A name ended by a zero byte. Every installed name is printable ASCII.
std::string zero_terminated(ByteReader& reader) {
    std::string text;
    for (std::uint8_t byte = reader.u8(); byte != 0; byte = reader.u8()) {
        if (byte < 0x20 || byte > 0x7E) {
            reader.back(1);
            reader.fail("byte " + std::to_string(byte) + " in a name");
        }
        text += static_cast<char>(byte);
    }
    return text;
}
}

const VmoAnimation* VmoFile::animation(std::string_view name) const {
    for (const VmoAnimation& animation : animations) {
        if (animation.name == name) return &animation;
    }
    return nullptr;
}

VmoFile read_vmo(std::span<const std::byte> data) {
    ByteReader reader(data, "VMO");
    if (reader.u32() != 0x544F4D56) {
        reader.back(4);
        reader.fail("does not start with VMOT");
    }
    const std::uint16_t version = reader.u16();
    if (version != 0x141 && version != 0x143) {
        char hex[8];
        std::snprintf(hex, sizeof hex, "0x%x", version);
        reader.back(2);
        reader.fail(std::string("version ") + hex + " is not 0x141 or 0x143");
    }
    const std::uint16_t animation_count = reader.u16();
    const std::uint32_t total_frames = reader.u32();
    const std::uint32_t bone_count = reader.u32();
    if (animation_count == 0) reader.fail("file holds no animations");
    // Version 0x143 stores a frame's six bounds in 32 bits each, 0x141 in 16.
    const std::size_t bounds_bytes = version == 0x143 ? 24 : 12;

    VmoFile file;
    std::uint64_t frames_read = 0;
    for (std::uint16_t a = 0; a < animation_count; ++a) {
        VmoAnimation animation;
        animation.name = zero_terminated(reader);
        reader.skip(17);  // Zero in every installed animation.
        const std::uint16_t frames = reader.u16();
        const std::uint16_t bones = reader.u16();
        if (frames == 0) reader.fail("animation '" + animation.name + "' has no frames");
        if (bones != bone_count) {
            reader.fail("animation '" + animation.name + "' has " + std::to_string(bones) + " bones, the file " + std::to_string(bone_count));
        }
        // Each frame needs its bounds, time and 24 further bytes, and each bone a name and a matrix per frame.
        const std::uint64_t needed = std::uint64_t{frames} * (bounds_bytes + 4 + 24) + std::uint64_t{bones} * (1 + std::uint64_t{frames} * 64);
        if (needed > reader.remaining()) {
            reader.fail("animation '" + animation.name + "' with " + std::to_string(frames) + " frames of " + std::to_string(bones) +
                        " bones needs " + std::to_string(needed) + " bytes, " + std::to_string(reader.remaining()) + " remain");
        }

        reader.skip(frames * bounds_bytes);
        animation.times.reserve(frames);
        for (std::uint16_t f = 0; f < frames; ++f) animation.times.push_back(reader.u32());
        reader.skip(frames * std::size_t{24});  // Zero in every installed frame.

        // Stored bone by bone; kept frame by frame.
        animation.transforms.resize(std::size_t{frames} * bones);
        for (std::uint16_t b = 0; b < bones; ++b) {
            const std::string name = zero_terminated(reader);
            if (a == 0) {
                file.bones.push_back(name);
            } else if (name != file.bones[b]) {
                reader.fail("animation '" + animation.name + "' names bone " + std::to_string(b + 1) + " '" + name + "', the first animation '" + file.bones[b] + "'");
            }
            for (std::uint16_t f = 0; f < frames; ++f) {
                std::array<float, 16> matrix;
                for (float& value : matrix) {
                    value = reader.f32();
                    if (!std::isfinite(value)) {
                        reader.back(4);
                        reader.fail("bone '" + name + "' of animation '" + animation.name + "' holds a value that is not finite");
                    }
                }
                if (matrix[12] != 0 || matrix[13] != 0 || matrix[14] != 0 || matrix[15] != 1) {
                    reader.back(16);
                    reader.fail("bone '" + name + "' of animation '" + animation.name + "' has a matrix whose last row is not 0, 0, 0, 1");
                }
                std::copy_n(matrix.begin(), 12, animation.transforms[std::size_t{f} * bones + b].begin());
            }
        }
        frames_read += frames;
        file.animations.push_back(std::move(animation));
    }
    if (frames_read != total_frames) {
        throw Error("VMO declares " + std::to_string(total_frames) + " frames and holds " + std::to_string(frames_read));
    }
    if (reader.remaining() != 0) reader.fail(std::to_string(reader.remaining()) + " bytes follow the last animation");
    return file;
}
}
