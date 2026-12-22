#pragma once
#include "content/dds.hpp"
#include "content/effect.hpp"
#include "content/e4p.hpp"
#include "content/files.hpp"
#include "content/v3o.hpp"
#include "content/vmo.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace content {
struct TextureFile {
    std::filesystem::path file;  // Empty when no file was found for the surface.
    std::optional<DdsInfo> dds;  // Set when a .dds file was found.
};

// A light's polygon drawn in one colour while the light is on, such as the glass of a lamp.
struct LitPolygon {
    std::uint32_t colour;                      // 0xAARRGGBB.
    std::vector<std::array<float, 3>> points;  // A convex outline in model units.
};

// What switches a light on, from its lighttype value. The original's scripts switch blue lights
// with EnableBlueLights, headlights with EnableHeadLights, special lights with EnableSpecialLights,
// signals with EnableTrafficLight and indicators with EnableBlinker. What switches rear lights is
// not established.
enum class LightType { fixed, rear, blue, head, special, green, yellow, red, left, right };

// One element of a prototype's lights list. The light's colour, light map and radiate flag, which
// light up the ground around it, are not read.
struct PrototypeLight {
    LightType type;
    bool night_only;        // lightvis 1 or 2. 0 shows by day and by night.
    float flash_frequency;  // Flashes per second. Below 0.01 the light is steady.
    float flash_offset;     // How far ahead in its period the light flashes, as a fraction of it.
    bool corona;
    std::string corona_texture;        // A file name looked up in Textures/Coronas.
    std::filesystem::path corona_file;  // Set by load_prototype when the texture is found.
    float corona_size;                  // Width of the corona in model units.
    std::array<float, 3> position;      // Of the corona, in model units.
    std::vector<LitPolygon> lit_polygons;
};

// Reads the light elements of a prototype's lights element in file order. Throws Error naming the
// light that lacks a value or holds one out of range.
std::vector<PrototypeLight> read_lights(const E4pFile& prototype);

struct PrototypeAssets {
    E4pFile prototype;
    std::string model_reference;  // The prototype's ModelName, a logical path.
    std::filesystem::path model_file;  // The file model_reference selects. Empty for a particle effect.
    V3oModel model;
    std::vector<TextureFile> textures;  // One per model surface, in order.
    // The .vmo file beside a skeletal model, if there is one. 183 installed mod models have none.
    std::optional<VmoFile> animations;
    // The name in the prototype's defanim element, "none" when it plays nothing. Empty if it has none.
    std::string default_animation;
    std::vector<PrototypeLight> lights;
    // Set instead of a model for a particle effect: a prototype with isparticle 1, whose ModelName
    // names a file in Emitters. Each layer's texture is in effect_textures.
    std::optional<Effect> effect;
    std::vector<TextureFile> effect_textures;
};

// Whether a prototype plays an animation once and holds its last frame: its animations element
// lists the name with mode 0. Other animations repeat. Mode 0 marks one-shot animations such as
// open and close, and mode 1 repeating ones such as wind, rotate and idle.
bool plays_once(const E4pFile& prototype, std::string_view animation);

// The animations shared by every model with the adult person skeleton. Only Data holds the file.
inline constexpr std::string_view adult_animations = "mod:Models/Persons/adult_anim.vmo";
// Those of them that play once and hold their last frame: mode 0 in the adultset of
// Specs/animationinfo.xml. None if no root holds that file.
std::vector<std::string> adult_animations_once(Roots roots);

// Loads a prototype, the model it names and the header of each texture the model's surfaces name,
// or the particle effect it names and the header of each layer's texture.
// A texture is looked up in the model's directory in each root in search order, then at the top
// of each root, then in the last root's basedata directory, the order the original game opened
// them. One found nowhere leaves its TextureFile empty. A skeletal model's .vmo file has the
// model's path with that extension. Errors name the logical file that failed and the file that
// named it.
PrototypeAssets load_prototype(Roots roots, std::string_view logical);

// How a door of a vehicle or an object opens: its Door element. A number it lacks is 0.
struct DoorSwing {
    std::array<float, 3> axis{};  // Through the door's own origin.
    float angle = 0;              // In degrees.
    std::int32_t type = 0;        // 0 swings. 1 is on the lockers of fire engines, which have roller shutters.
    std::int32_t action = 0;      // Who opens it: 1 one who takes equipment, 2 a passenger, 3 one who uses the rear.
    std::int32_t group = 0;       // Doors with the same number open together, 0 opens alone.
};

// Where a prototype attaches another, such as a wheel or a door: a Child entry directly under one
// of its top-level elements.
struct ChildPlacement {
    std::string group;      // Name of the element that lists it, e.g. "Wheels" or "Doors".
    std::string name;       // Its Name, empty for most.
    std::string reference;  // Logical path of the child prototype.
    std::array<float, 3> position;
    std::array<float, 9> rotation;  // The nine values in file order.
    std::optional<DoorSwing> door;  // Of one that opens.
};

// The Child entries of the prototype read from logical, in file order. Throws Error naming the
// entry without a position or a Rotation of nine numbers.
std::vector<ChildPlacement> child_placements(const E4pFile& prototype, std::string_view logical);

// A prototype attached to another, loaded.
struct PrototypeChild : ChildPlacement {
    PrototypeAssets assets;
};

struct PrototypeTree {
    PrototypeAssets root;
    std::vector<PrototypeChild> children;
    std::vector<std::string> unloaded_children;  // One message per child that failed to load.
};

// Loads a prototype and every Child entry directly under its top-level elements. Children of
// children are not followed. A child that fails to load is listed in unloaded_children.
PrototypeTree load_prototype_tree(Roots roots, std::string_view logical);
}
