#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace content {
using E4pValue = std::variant<std::int32_t, float, std::string>;

struct E4pAttribute {
    std::string name;
    E4pValue value;
};

struct E4pElement {
    std::string name;
    std::vector<E4pElement> children;
    std::vector<E4pAttribute> attributes;

    // First attribute with this exact name, or null.
    const E4pValue* attribute(std::string_view attribute_name) const;
};

struct E4pFile {
    std::string path;  // The logical path the file stores for itself.
    E4pElement root;
};

// Strings are returned as UTF-8. Throws Error unless the whole input is one well-formed tree.
E4pFile read_e4p(std::span<const std::byte> data);
}
