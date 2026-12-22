#include "content/video.hpp"
#include "pl_mpeg.h"
#include <algorithm>
#include <cmath>
#include <memory>

namespace content {
std::int64_t video_ms(std::span<const std::byte> mpeg) {
    // The decoder only reads the memory it is given.
    auto* const bytes = const_cast<std::uint8_t*>(reinterpret_cast<const std::uint8_t*>(mpeg.data()));
    const std::unique_ptr<plm_t, void (*)(plm_t*)> decoder(plm_create_with_memory(bytes, mpeg.size(), false), plm_destroy);
    return std::max<std::int64_t>(std::llround(plm_get_duration(decoder.get()) * 1000), 0);
}
}
