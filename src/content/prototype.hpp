#pragma once
#include "content/dds.hpp"
#include "content/e4p.hpp"
#include "content/files.hpp"
#include "content/v3o.hpp"
#include "content/vmo.hpp"
#include <array>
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

struct PrototypeAssets {
    E4pFile prototype;
    std::string model_reference;  // The prototype's ModelName, a logical path.
    V3oModel model;
    std::vector<TextureFile> textures;  // One per model surface, in order.
    // The .vmo file beside a skeletal model, if there is one. 183 installed mod models have none.
    std::optional<VmoFile> animations;
    // The name in the prototype's defanim element, "none" when it plays nothing. Empty if it has none.
    std::string default_animation;
};

// Whether a prototype plays an animation once and holds its last frame: its animations element
// lists the name with mode 0. Other animations repeat. Mode 0 marks one-shot animations such as
// open and close, and mode 1 repeating ones such as wind, rotate and idle.
bool plays_once(const E4pFile& prototype, std::string_view animation);

// The animations shared by every model with the adult person skeleton. Only Data holds the file.
inline constexpr std::string_view adult_animations = "mod:Models/Persons/adult_anim.vmo";

// Loads a prototype, the model it names and the header of each texture the model's surfaces name.
// A texture is looked up in the model's directory in each root in search order, then at the top
// of each root, then in the last root's basedata directory, the order the original game opened
// them. One found nowhere leaves its TextureFile empty. A skeletal model's .vmo file has the
// model's path with that extension. Errors name the logical file that failed and the file that
// named it.
PrototypeAssets load_prototype(Roots roots, std::string_view logical);

// A prototype attached to another, such as a wheel or a door.
struct PrototypeChild {
    std::string group;      // Name of the element that lists it, e.g. "Wheels" or "Doors".
    std::string reference;  // Logical path of the child prototype.
    std::array<float, 3> position;
    std::array<float, 9> rotation;  // The nine values in file order.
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
