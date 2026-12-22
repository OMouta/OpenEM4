#pragma once
#include "game/world.hpp"
#include <cstdint>
#include <string_view>
#include <vector>

// Which animation a person's model shows for what the person does. Drawing only: nothing in the
// simulation reads it.
namespace game {
struct Animation {
    // The model plays the first of these it has. They are Data's names and hold while the world
    // does not change.
    std::vector<std::string_view> names;
    float speed = 1;  // How fast it plays, 1 as its file times it.
    // An animation that plays once starts over when this changes.
    std::int64_t take = 0;
};

// The animation of a person who moves over the ground at a speed in map units a second, 0 for one
// that stands. gender is its prototype's: 0 man, 1 woman, 2 child, 3 animal.
//
// The names are from Em4.exe's own lists and from the scripts. Walking and running clips are sped
// up or slowed down to what the person covers, so that its feet do not slide. Which clip goes with
// which tool is chosen by how it holds its hands, and what a person does after an injury, with a
// tool and in a fight are chosen too, all without evidence.
Animation animation_of(const World& world, Entity person, std::int32_t gender, float speed);

// How far ahead of the one who carries it over the shoulder the model of a person carried is drawn:
// its animations (idleinjured02, walkinjured02) hold it as far behind its own origin.
inline constexpr float shoulder_offset = 52;
}
