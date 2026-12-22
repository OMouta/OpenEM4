#pragma once
#include "game/world.hpp"
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

// Which animation a person's model shows for what the person does. Drawing only: nothing in the
// simulation reads it.
namespace game {
// What a person has with it: the model of a prototype in Prototypes/Objects/Equipment, which the
// original hangs on the bone hand_r. How each lies in the hand is chosen by how it looks there.
struct InHand {
    enum class Lie : std::uint8_t {
        along,    // As its model is made, its x axis along the fingers.
        turned,   // Half round, so that a saw's blade points forward.
        hanging,  // Upright below a hand that hangs down.
        ground,   // Not in the hand but upright on the ground, in the person's own space.
    };
    std::string_view equipment;  // The prototype's name, or empty for nothing.
    Lie lie = Lie::along;
    std::array<float, 3> by{};  // How far the model is moved in its own space, in map units.
};

struct Animation {
    // The model plays the first of these it has. They are Data's names and hold while the world
    // does not change.
    std::vector<std::string_view> names;
    float speed = 1;  // How fast it plays, 1 as its file times it.
    // An animation that plays once starts over when this changes.
    std::int64_t take = 0;
    InHand hand;
};

// The animation of a person who moves over the ground at a speed in map units a second, 0 for one
// that stands. gender is its prototype's: 0 man, 1 woman, 2 child, 3 animal.
//
// The names are from Em4.exe's own lists and from the scripts. Walking and running clips are sped
// up or slowed down to what the person covers, so that its feet do not slide. Which clip goes with
// which tool is chosen by how it holds its hands, and what a person does after an injury, with a
// tool and in a fight are chosen too, all without evidence.
//
// bag names the equipment the person carries while it has no tool, or is empty.
Animation animation_of(const World& world, Entity person, std::int32_t gender, float speed, std::string_view bag = {});

// How far ahead of the one who carries it over the shoulder the model of a person carried is drawn:
// its animations (idleinjured02, walkinjured02) hold it as far behind its own origin.
inline constexpr float shoulder_offset = 52;
}
