#include "scene/light.hpp"
#include <cmath>

namespace scene {
bool light_on(const content::PrototypeLight& light, const LightSwitches& switches, float seconds) {
    if (light.type != content::LightType::fixed && !(switches.types & (1u << static_cast<unsigned>(light.type)))) return false;
    if (light.night_only && !switches.night) return false;
    // 3,676 installed lights hold a frequency under 0.00001, a period of over a day, and none holds
    // one between that and 0.2. Such lights are steady.
    if (light.flash_frequency < 0.01f) return true;
    const double phase = static_cast<double>(seconds) * light.flash_frequency + light.flash_offset;
    return phase - std::floor(phase) < 0.5;
}
}
