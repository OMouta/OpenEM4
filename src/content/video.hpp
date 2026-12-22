#pragma once
#include <cstddef>
#include <cstdint>
#include <span>

namespace content {
// How long an MPEG-1 program stream's video lasts, by its time stamps, in milliseconds; 0 for one
// without video.
std::int64_t video_ms(std::span<const std::byte> mpeg);
}
