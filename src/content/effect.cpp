#include "content/effect.hpp"
#include "content/error.hpp"
#include "content/xml.hpp"
#include <algorithm>
#include <cmath>

namespace content {
namespace {
// Every installed emitter number is a plain integer or decimal, such as "-0.088720".
// std::from_chars for float is missing from Apple's libc++.
bool parse_decimal(std::string_view text, float& value) {
    std::size_t i = 0;
    const bool negative = i < text.size() && text[i] == '-';
    if (i < text.size() && (text[i] == '-' || text[i] == '+')) ++i;
    double number = 0, scale = 1;
    std::size_t digits = 0;
    for (; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i, ++digits) number = number * 10 + (text[i] - '0');
    if (i < text.size() && text[i] == '.') {
        for (++i; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i, ++digits) number += (text[i] - '0') * (scale /= 10);
    }
    if (digits == 0 || i != text.size() || !std::isfinite(static_cast<float>(number))) return false;
    value = static_cast<float>(negative ? -number : number);
    return true;
}

// The largest values the installed files hold are 1,000 particles and 10 curve values.
constexpr float max_particles = 10000;
constexpr float max_curve_values = 64;

const XmlElement* find(const XmlElement& layer, std::string_view name) {
    const auto found = std::ranges::find(layer.children, name, &XmlElement::name);
    return found == layer.children.end() ? nullptr : &*found;
}

const XmlElement& child(const XmlElement& layer, std::string_view name, const std::string& context) {
    if (const XmlElement* element = find(layer, name)) return *element;
    throw Error(context + " has no " + std::string(name));
}

float number(const XmlElement& element, std::string_view attribute, const std::string& context) {
    const std::string* text = element.attribute(attribute);
    float value = 0;
    if (!text || !parse_decimal(*text, value)) throw Error(context + " has no number in " + element.name + " " + std::string(attribute));
    return value;
}

float not_negative(const XmlElement& element, std::string_view attribute, const std::string& context) {
    const float value = number(element, attribute, context);
    if (value < 0) throw Error(context + " has a negative " + element.name + " " + std::string(attribute));
    return value;
}

bool flag(const XmlElement& element, std::string_view attribute, const std::string& context) {
    const float value = number(element, attribute, context);
    if (value != 0 && value != 1) throw Error(context + " has " + element.name + " " + std::string(attribute) + " neither 0 nor 1");
    return value == 1;
}

std::array<float, 3> vector(const XmlElement& element, const char* x, const char* y, const char* z, const std::string& context) {
    return {number(element, x, context), number(element, y, context), number(element, z, context)};
}

// numValues values v0, v1 and so on, each times scale.
EffectCurve curve(const XmlElement& element, float scale, const std::string& context) {
    const float count = number(element, "numValues", context);
    if (count < 1 || count > max_curve_values || count != std::floor(count)) throw Error(context + " has " + element.name + " numValues outside 1 to 64");
    scale *= number(element, "scale", context);
    EffectCurve result;
    for (int i = 0; i < static_cast<int>(count); ++i) result.values.push_back(number(element, "v" + std::to_string(i), context) * scale);
    return result;
}

EffectLayer layer(const XmlElement& element, const std::string& context) {
    EffectLayer result{};
    result.burst = !flag(child(element, "Type", context), "Type", context);
    result.additive = !flag(child(element, "blending", context), "mode", context);
    result.birth_rate = not_negative(child(element, "birthrate", context), "value", context);
    const float count = not_negative(child(element, "maxparticles", context), "count", context);
    if (count > max_particles || count != std::floor(count)) throw Error(context + " has maxparticles count outside 0 to 10000");
    result.max_particles = static_cast<std::uint32_t>(count);
    const XmlElement& life = child(element, "lifetime", context);
    result.lifetime = not_negative(life, "time", context);
    result.lifetime_variation = number(life, "variation", context);
    result.delay = number(child(element, "delay", context), "time", context);
    result.prewarm = find(element, "fullinit") != nullptr;
    result.centre = vector(child(element, "center", context), "x", "y", "z", context);
    result.radius = vector(child(element, "radius", context), "x", "y", "z", context);
    const XmlElement& direction = child(element, "direction", context);
    result.direction = vector(direction, "x", "y", "z", context);
    result.direction_variation = vector(direction, "vx", "vy", "vz", context);
    // Missing in 3 installed layers and 15 in 2.
    result.world_space = direction.attribute("worldspace") && number(direction, "worldspace", context) != 0;
    result.gravity = vector(child(element, "gravity", context), "x", "y", "z", context);

    const XmlElement& speed = child(element, "speed", context);
    result.speed_variation = number(speed, "variation", context);
    const XmlElement& size = child(element, "size", context);
    const XmlElement& start = child(element, "startcolor", context);
    const XmlElement& end = child(element, "endcolor", context);
    const XmlElement* new_speed = find(element, "newspeed");
    const XmlElement* new_size = find(element, "newsize");
    result.speed = new_speed ? curve(*new_speed, 1, context) : EffectCurve{{number(speed, "start", context), number(speed, "end", context)}};
    result.size = new_size ? curve(*new_size, 1, context) : EffectCurve{{number(size, "start", context), number(size, "end", context)}};
    const auto colour = [&](const char* curve_name, const char* channel) {
        const XmlElement* values = find(element, curve_name);
        return values ? curve(*values, 1.0f / 255, context) : EffectCurve{{number(start, channel, context) / 255, number(end, channel, context) / 255}};
    };
    result.red = colour("colorRed", "r");
    result.green = colour("colorGreen", "g");
    result.blue = colour("colorBlue", "b");
    result.alpha = colour("colorAlpha", "a");

    if (const XmlElement* rotation = find(element, "rotation")) {
        result.rotation_speed = number(*rotation, "startspeed", context);
        result.rotation_variation = number(*rotation, "startvar", context);
        result.random_rotation = rotation->attribute("randomStart") && flag(*rotation, "randomStart", context);
    }
    if (const XmlElement* flip = find(element, "flipTex")) result.flip_u = flag(*flip, "u", context);
    const std::string* texture = child(element, "TexName", context).attribute("TexName");
    if (!texture || texture->empty()) throw Error(context + " names no texture");
    result.texture = *texture;
    return result;
}
}

float EffectCurve::at(float life) const {
    if (values.empty()) return 0;
    const float position = std::clamp(life, 0.0f, 1.0f) * static_cast<float>(values.size() - 1);
    const std::size_t i = std::min(static_cast<std::size_t>(position), values.size() - 1);
    if (i + 1 == values.size()) return values[i];
    return values[i] + (values[i + 1] - values[i]) * (position - static_cast<float>(i));
}

float EffectCurve::integral(float life) const {
    const float end = std::clamp(life, 0.0f, 1.0f);
    if (values.size() < 2) return values.empty() ? 0 : values[0] * end;
    const float step = 1.0f / static_cast<float>(values.size() - 1);
    float sum = 0;
    for (std::size_t i = 0; i + 1 < values.size() && static_cast<float>(i) * step < end; ++i) {
        const float from = static_cast<float>(i) * step, to = std::min(from + step, end);
        sum += (to - from) * (values[i] + at(to)) / 2;
    }
    return sum;
}

Effect read_effect(std::span<const std::byte> data) {
    const XmlElement root = read_xml(data);
    if (root.name != "effect") throw Error("not an effect: the root element is " + root.name);
    Effect effect;
    std::size_t index = 0;
    for (const XmlElement& element : root.children) {
        if (element.name != "layer") continue;
        const std::string context = "layer " + std::to_string(++index);
        if (!flag(child(element, "Enabled", context), "Enabled", context)) continue;
        // Haze is the shimmer of hot air: its texture (haze_001.dds) says how to bend what is behind
        // it. That is not drawn, and as a picture it hides the flames behind dark discs.
        if (const XmlElement* haze = find(element, "haze"); haze && flag(*haze, "enabled", context)) continue;
        effect.layers.push_back(layer(element, context));
    }
    return effect;
}

std::string effect_logical(std::string_view reference) {
    if (reference.find(':') != std::string_view::npos) return std::string(reference);
    return "mod:Emitters/" + std::string(reference) + ".xml";
}
}
