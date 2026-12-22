#pragma once
#include "content/e4p.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace content {
// A material of Specs/materials.xml: what fire objects, and the persons and vehicles whose
// prototypes name it, do with heat. The meanings are the editor manual's (section 20); T08 item 4
// in plan/TASKS.md gives the installed values.
struct Material {
    std::string name;
    float combustion = 0;       // Energy received before it burns, or explodes.
    float max_temperature = 0;  // maxtemp: the highest temperature it burns at.
    float burn_time = 0;        // burntime: how long it burns, on average, in seconds.
    float charge_time = 0;      // chargetime: seconds from starting to burn to max_temperature.
    float cooling = 0;          // Energy lost a second while it receives none; 0 keeps it.
    float resistance = 0;       // heatres: a fire hotter than this where it stands is felt.
    float blast_force = 0, blast_radius = 0;  // force and forceradius, for explosions.
    bool explode = false;       // Explodes instead of burning when combustion is reached.
};

// The materials of a Specs/materials.xml file in file order. Throws Error naming the material
// that lacks one of the ten attributes, holds an unknown one or a value that is not a number at
// least 0, or whose name an earlier material holds, ignoring case.
std::vector<Material> read_materials(std::span<const std::byte> data);

// A prototype's fire object, the editor's fire editing object: a point in the model that burns,
// with its material, and the radius of its hottest core inside the radius its energy reaches.
struct FireChild {
    std::int32_t id = 0;
    std::string name;
    std::array<float, 3> position{};  // Model space, model units.
    float inner_radius = 0, outer_radius = 0;
    std::string material;  // A material's name; "none" or empty on fire objects that never burn.
    bool inhouse = false;  // The dialog's Inhouse Fire.
};

// The FireChild elements under the prototype's Children element, in file order. Their
// burn marks are not read. Throws Error naming the fire child that lacks a value or
// whose radii are below 0 or the inner one beyond the outer.
std::vector<FireChild> fire_children(const E4pFile& prototype);

// A particle effect a fire object shows while it burns: one of its SmallFire elements, for a fire
// that has just begun, or of its LargeFire ones, for one at its height.
struct FireEffect {
    std::string effect;               // A prototype's name in Prototypes/Objects/Particles.
    std::array<float, 3> position{};  // From the fire object, model units.
    float yaw = 0;                    // RotX: how far it turns counter-clockwise seen from above, in degrees.
    bool large = false;
};
// The effects of each of the prototype's fire children, in the order fire_children gives those. A
// number an element lacks is 0, and one without an effect's name is left out.
std::vector<std::vector<FireEffect>> fire_effects(const E4pFile& prototype);
}
