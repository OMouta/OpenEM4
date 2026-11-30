#pragma once
#include "content/prototype.hpp"
#include <cstdint>

namespace scene {
// The game state the viewer stands in for. In the original, scripts switch vehicle, special and
// signal lights, and the map's time of day decides whether it is night.
struct LightSwitches {
    bool night = false;
    std::uint32_t types = 0;  // A bit for each content::LightType switched on. Fixed lights need none.
};

// Whether a light shows at a time. A light other than a fixed one needs its type switched on, and
// one marked for the night needs night. A flashing light is on for the first half of each period;
// its offset moves the flashing that fraction of a period ahead.
bool light_on(const content::PrototypeLight& light, const LightSwitches& switches, float seconds);
}
