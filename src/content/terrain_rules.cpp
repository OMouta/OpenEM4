#include "content/terrain_rules.hpp"
#include "content/error.hpp"
#include "content/xml.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <variant>

namespace content {
namespace {
constexpr std::array<std::string_view, mover_class_count> class_names = {
    "anything", "car", "truck", "offroad", "track", "boat", "ship", "diver",
    "airplane", "civilian", "squad", "squadcar", "helilanding", "animal", "virtualfloor", "traffic"};

// The installed values are plain decimals such as "0.3". std::from_chars for float is missing
// from Apple's libc++.
bool parse_decimal(std::string_view text, float& value) {
    double number = 0, scale = 1;
    std::size_t i = 0, digits = 0;
    for (; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i, ++digits) number = number * 10 + (text[i] - '0');
    if (i < text.size() && text[i] == '.') {
        for (++i; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i, ++digits) number += (text[i] - '0') * (scale /= 10);
    }
    if (digits == 0 || i != text.size() || !std::isfinite(static_cast<float>(number))) return false;
    value = static_cast<float>(number);
    return true;
}
}

std::vector<TerrainRule> read_terrain_rules(std::span<const std::byte> data) {
    const XmlElement root = read_xml(data);
    if (root.name != "terrains") throw Error("terrain rules start with <" + root.name + ">, expected <terrains>");
    std::vector<TerrainRule> rules;
    for (const XmlElement& terrain : root.children) {
        const std::string context = "terrain " + std::to_string(rules.size() + 1);
        if (terrain.name != "terrain") throw Error(context + " is a <" + terrain.name + "> element");
        const std::string* name = terrain.attribute("name");
        if (!name) throw Error(context + " has no name");
        if (std::ranges::contains(rules, *name, &TerrainRule::name)) throw Error("terrain '" + *name + "' is listed twice");
        TerrainRule rule{.name = *name, .factors = {}};
        for (const XmlElement& entry : terrain.children) {
            const auto found = std::ranges::find(class_names, entry.name);
            if (found == class_names.end()) throw Error("terrain '" + *name + "' rates an unknown class '" + entry.name + "'");
            std::optional<float>& factor = rule.factors[static_cast<std::size_t>(found - class_names.begin())];
            if (factor) throw Error("terrain '" + *name + "' rates " + entry.name + " twice");
            const std::string* text = entry.attribute("value");
            float value = 0;
            if (!text || !parse_decimal(*text, value) || value > 1) {
                throw Error("terrain '" + *name + "' has no value from 0 to 1 for " + entry.name);
            }
            factor = value;
        }
        rules.push_back(std::move(rule));
    }
    return rules;
}

MoverClass mover_class(const E4pFile& prototype) {
    const E4pValue* value = prototype.root.attribute("TerrainClass");
    if (!value || !std::holds_alternative<std::int32_t>(*value)) throw Error(prototype.path + " has no integer TerrainClass");
    const std::int32_t number = std::get<std::int32_t>(*value);
    if (number < 0 || number >= static_cast<std::int32_t>(mover_class_count)) {
        throw Error(prototype.path + " has TerrainClass " + std::to_string(number) + ", not 0 to 15");
    }
    return static_cast<MoverClass>(number);
}
}
