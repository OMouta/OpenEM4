#pragma once
#include <array>
#include <cstdint>

// The authored textured triangle that proves the device, shaders and presentation work.
namespace triangle {
inline constexpr std::uint32_t width = 2;
inline constexpr std::uint32_t height = 2;
inline constexpr std::array<std::uint8_t, width * height * 4> rgba{
    250, 105, 60, 255,   40, 180, 235, 255,
    240, 210, 55, 255,   95, 195, 110, 255
};

// Shows the triangle in a window until it is closed.
void show();
// Draws the triangle offscreen at two sizes and throws unless every texture colour is read back.
void smoke_test();
}
