#pragma once
#include "content/dds.hpp"
#include "content/e4p.hpp"
#include "content/v3o.hpp"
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

// Maps "mod:Dir/file.ext" onto a single content root. Search order across a mod and the base
// installation is not established yet, so there is exactly one root.
std::filesystem::path resolve_logical(const std::filesystem::path& root, std::string_view logical);

// Loads a prototype, the model it names and the header of each texture the model's surfaces name.
// Textures are looked up next to the model file. Errors name the logical file that failed.
PrototypeAssets load_prototype(const std::filesystem::path& root, std::string_view logical);
}
