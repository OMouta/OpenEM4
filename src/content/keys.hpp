#pragma once
#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace content {
// A line of Specs/keys.xml: an input, as "Keyboard0.PgUp", "Mouse0.Button0" or "Mouse0.Z0+", and
// the action it gives, as "TiltCamDown".
struct KeyBinding {
    std::string key, action;
};

// Reads a <keys> element of <binding key="..." action="..."/> elements, in file order. Throws
// Error for another root, another element or a binding without both attributes.
std::vector<KeyBinding> read_key_bindings(std::span<const std::byte> data);
}
