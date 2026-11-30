#pragma once
#include <array>
#include <cstdint>

namespace triangle {
inline constexpr std::uint32_t width = 2;
inline constexpr std::uint32_t height = 2;
inline constexpr std::array<std::uint8_t, width * height * 4> rgba{
    250, 105, 60, 255,   40, 180, 235, 255,
    240, 210, 55, 255,   95, 195, 110, 255
};
}
