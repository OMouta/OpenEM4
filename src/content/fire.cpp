#include "content/fire.hpp"
#include "content/error.hpp"
#include "content/xml.hpp"
#include <cctype>
#include <charconv>
#include <cmath>
#include <limits>
#include <cstdlib>
#include <string_view>
#include <utility>
#include <variant>

namespace content {
namespace {
std::string lower(std::string_view text) {
    std::string result(text);
    for (char& c : result) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return result;
}

// A decimal number of the whole text, at least 0, as the installed files write them ("2500.00").
float amount(const std::string& text, const std::string& context) {
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (text.empty() || end != text.c_str() + text.size() || !std::isfinite(value) || value < 0 || value > 3.4e38) {
        throw Error(context + " is '" + text + "', not a number from 0");
    }
    return static_cast<float>(value);
}

// A number as messages give it, the same on every system: a whole number as such, NaN and the
// infinities by name, anything else in the shortest form that reads back.
std::string shown(double value) {
    if (std::isnan(value)) return "NaN";
    if (std::isinf(value)) return value > 0 ? "infinity" : "minus infinity";
    if (value == std::floor(value) && std::fabs(value) < 1e15) return std::to_string(static_cast<long long>(value));
    char text[32];
    return {text, std::to_chars(text, text + sizeof text, value).ptr};
}

// An attribute stored as a float or an integer, as the installed prototypes store positions and
// radii as floats and IDs and flags as integers.
double number(const E4pFile& prototype, const E4pElement& element, std::string_view name, const std::string& context) {
    if (const E4pValue* value = element.attribute(name)) {
        if (const auto* integer = std::get_if<std::int32_t>(value)) return *integer;
        if (const auto* real = std::get_if<float>(value)) return *real;
    }
    throw Error(prototype.path + ": " + context + " has no number " + std::string(name));
}
}

std::vector<Material> read_materials(std::span<const std::byte> data) {
    const XmlElement root = read_xml(data);
    if (root.name != "Materials") throw Error("materials file's root is <" + root.name + ">, not <Materials>");
    std::vector<Material> materials;
    std::vector<std::string> names;
    for (const XmlElement& element : root.children) {
        const std::string context = "material " + std::to_string(materials.size() + 1);
        if (element.name != "material") throw Error(context + " is a <" + element.name + "> element");
        Material material;
        float* const numbers[]{&material.combustion, &material.max_temperature, &material.burn_time, &material.charge_time, &material.cooling,
                               &material.resistance, &material.blast_force, &material.blast_radius};
        constexpr std::string_view number_names[]{"combustion", "maxtemp", "burntime", "chargetime", "cooling", "heatres", "force", "forceradius"};
        std::uint32_t seen = 0;  // A bit for each of the ten: the numbers, name, explode.
        for (const auto& [name, value] : element.attributes) {
            const std::string field = context + "'s " + name;
            std::uint32_t bit = 0;
            for (std::size_t i = 0; i < std::size(number_names); ++i) {
                if (name != number_names[i]) continue;
                *numbers[i] = amount(value, field);
                bit = std::uint32_t{1} << i;
            }
            if (name == "name") {
                material.name = value;
                bit = 1u << 8;
            } else if (name == "explode") {
                if (value != "0" && value != "1") throw Error(field + " is '" + value + "', neither 0 nor 1");
                material.explode = value == "1";
                bit = 1u << 9;
            }
            if (bit == 0) throw Error(field + " is not a material parameter");
            if (seen & bit) throw Error(context + " gives " + name + " twice");
            seen |= bit;
        }
        if (seen != 0x3FF) throw Error(context + " has " + std::to_string(element.attributes.size()) + " of the 10 attributes a material has");
        const std::string key = lower(material.name);
        for (const std::string& earlier : names) {
            if (earlier == key) throw Error(context + " is named '" + material.name + "', as an earlier one is");
        }
        names.push_back(key);
        materials.push_back(std::move(material));
    }
    return materials;
}

std::vector<FireChild> fire_children(const E4pFile& prototype) {
    std::vector<FireChild> children;
    for (const E4pElement& group : prototype.root.children) {
        if (group.name != "Children") continue;
        for (const E4pElement& element : group.children) {
            if (element.name != "FireChild") continue;
            const std::string context = "fire child " + std::to_string(children.size() + 1);
            const auto text = [&](std::string_view name) {
                const E4pValue* value = element.attribute(name);
                if (!value || !std::holds_alternative<std::string>(*value)) throw Error(prototype.path + ": " + context + " has no text " + std::string(name));
                return std::get<std::string>(*value);
            };
            const auto value = [&](std::string_view name) { return number(prototype, element, name, context); };
            FireChild child;
            // An ID stored as a float may be NaN, a fraction or out of range, none of which
            // converts to an integer with a defined result.
            const double id = value("ID");
            if (!(id >= std::numeric_limits<std::int32_t>::min() && id <= std::numeric_limits<std::int32_t>::max()) || id != std::floor(id)) {
                throw Error(prototype.path + ": " + context + " has ID " + shown(id) + ", not a whole number of 32 bits");
            }
            child.id = static_cast<std::int32_t>(id);
            child.name = text("Name");
            child.position = {static_cast<float>(value("PosX")), static_cast<float>(value("PosY")), static_cast<float>(value("PosZ"))};
            child.inner_radius = static_cast<float>(value("InnerRadius"));
            child.outer_radius = static_cast<float>(value("OuterRadius"));
            child.material = text("Material");
            child.inhouse = value("Inhouse") != 0;
            if (!(child.inner_radius >= 0) || !(child.outer_radius >= child.inner_radius)) {
                throw Error(prototype.path + ": " + context + " has radii " + std::to_string(child.inner_radius) + " and " + std::to_string(child.outer_radius) +
                            ", not an inner one from 0 up to the outer one");
            }
            children.push_back(std::move(child));
        }
    }
    return children;
}

std::vector<std::vector<FireEffect>> fire_effects(const E4pFile& prototype) {
    std::vector<std::vector<FireEffect>> effects;
    for (const E4pElement& group : prototype.root.children) {
        if (group.name != "Children") continue;
        for (const E4pElement& child : group.children) {
            if (child.name != "FireChild") continue;
            std::vector<FireEffect>& shown = effects.emplace_back();
            const auto number = [](const E4pElement& from, std::string_view attribute) {
                const E4pValue* found = from.attribute(attribute);
                const float* real = found ? std::get_if<float>(found) : nullptr;
                return real && std::isfinite(*real) ? *real : 0.0f;
            };
            // Unlinked, an effect stands where its numbers say in the model, else that far from its fire
            // object: of the 1,479 in Data that are on their model by one of the two only, 1,461 fit.
            const E4pValue* unlink = child.attribute("Unlink");
            std::array<float, 3> from{};
            if (!unlink || *unlink != E4pValue(1)) from = {number(child, "PosX"), number(child, "PosY"), number(child, "PosZ")};
            for (const E4pElement& element : child.children) {
                if (element.name != "SmallFire" && element.name != "LargeFire") continue;
                const E4pValue* name = element.attribute("Effect");
                const std::string* effect = name ? std::get_if<std::string>(name) : nullptr;
                if (!effect || effect->empty()) continue;
                shown.push_back({.effect = *effect,
                                 .position = {from[0] + number(element, "PosX"), from[1] + number(element, "PosY"), from[2] + number(element, "PosZ")},
                                 .yaw = number(element, "RotX"),
                                 .large = element.name == "LargeFire"});
            }
        }
    }
    return effects;
}
}
