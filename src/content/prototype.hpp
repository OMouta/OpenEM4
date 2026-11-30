#pragma once
#include "content/dds.hpp"
#include "content/e4p.hpp"
#include "content/files.hpp"
#include "content/v3o.hpp"
#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace content {
struct TextureFile {
    std::filesystem::path file;
    std::optional<DdsInfo> dds;  // Set when the surface names a .dds file.
};

struct PrototypeAssets {
    E4pFile prototype;
    std::string model_reference;  // The prototype's ModelName, a logical path.
    V3oModel model;
    std::vector<TextureFile> textures;  // One per model surface, in order.
};

// Loads a prototype, the model it names and the header of each texture the model's surfaces name.
// Textures are looked up next to the model file. Errors name the logical file that failed.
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
};

// Loads a prototype and every Child entry directly under its top-level elements. Children of
// children are not followed.
PrototypeTree load_prototype_tree(Roots roots, std::string_view logical);
}
