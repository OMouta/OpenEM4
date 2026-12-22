#include "content/router.hpp"
#include "content/error.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace content {
namespace {
using Matrix = std::array<double, 9>;

const E4pElement* child(const E4pElement& element, std::string_view name) {
    for (const E4pElement& candidate : element.children) {
        if (candidate.name == name) return &candidate;
    }
    return nullptr;
}

// An attribute stored as a float or an integer. The installed files store sizes and positions as
// floats and classes and indices as integers.
double number(const E4pFile& prototype, const E4pElement& element, std::string_view name, const std::string& context) {
    if (const E4pValue* value = element.attribute(name)) {
        if (const auto* integer = std::get_if<std::int32_t>(value)) return *integer;
        if (const auto* real = std::get_if<float>(value)) return *real;
    }
    throw Error(prototype.path + ": " + context + " has no number " + std::string(name));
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

// Whether value names one of count things counted from 0. NaN names none.
bool index_of(double value, std::size_t count) { return value >= 0 && value < static_cast<double>(count) && value == std::floor(value); }

Matrix multiply(const Matrix& a, const Matrix& b) {
    Matrix out{};
    for (std::size_t row = 0; row < 3; ++row) {
        for (std::size_t column = 0; column < 3; ++column) {
            double sum = 0;
            for (std::size_t k = 0; k < 3; ++k) {
                const double product = a[row * 3 + k] * b[k * 3 + column];
                sum += product;
            }
            out[row * 3 + column] = sum;
        }
    }
    return out;
}

// Counter-clockwise looking down the axis toward the origin.
Matrix about_x(double angle) { return {1, 0, 0, 0, std::cos(angle), -std::sin(angle), 0, std::sin(angle), std::cos(angle)}; }
Matrix about_y(double angle) { return {std::cos(angle), 0, std::sin(angle), 0, 1, 0, -std::sin(angle), 0, std::cos(angle)}; }
Matrix about_z(double angle) { return {std::cos(angle), -std::sin(angle), 0, std::sin(angle), std::cos(angle), 0, 0, 0, 1}; }

std::vector<const E4pElement*> children_named(const E4pElement& element, std::string_view name) {
    std::vector<const E4pElement*> found;
    for (const E4pElement& candidate : element.children) {
        if (candidate.name == name) found.push_back(&candidate);
    }
    return found;
}

// The physics object's bodies, and the modelTrans shift that applies to all their geoms. Null if
// the prototype has no physics object or one that names another file.
struct Physics {
    std::vector<const E4pElement*> bodies;
    std::array<double, 3> shift{};
};

std::optional<Physics> physics_of(const E4pFile& prototype) {
    const E4pElement* physics = child(prototype.root, "PhysicsObject");
    if (!physics || physics->attribute("FileRef")) return std::nullopt;
    return Physics{children_named(*physics, "RigidBody"),
                   {number(prototype, *physics, "modelTransX", "PhysicsObject"), number(prototype, *physics, "modelTransY", "PhysicsObject"),
                    number(prototype, *physics, "modelTransZ", "PhysicsObject")}};
}

// A geom of a body as a box in model space, as router.hpp states.
RouterBox geom_box(const E4pFile& prototype, const Physics& physics, const E4pElement& body, double body_number, const E4pElement& geom, const std::string& context) {
    const auto value = [&](std::string_view name) { return number(prototype, geom, name, context); };
    std::array<double, 3> size{};
    // A class stored as a float is compared as one: converting NaN or one out of range to an
    // integer would be undefined.
    if (const double kind = value("class"); kind == 1) {
        size = {value("width"), value("height"), value("length")};
    } else if (kind == 2) {
        size = {2 * value("radius"), 2 * value("radius"), 2 * value("radius")};
    } else if (kind == 3) {
        size = {2 * value("radius"), 2 * value("radius"), value("length")};
    } else if (kind == 4) {
        size = {2 * value("radius"), 2 * value("radius"), value("length") + 2 * value("radius")};
    } else {
        throw Error(prototype.path + ": " + context + " has class " + shown(kind) + ", not 1 to 4");
    }
    const Matrix turn = multiply(multiply(about_x(value("Yaw")), about_y(-value("Pitch"))), about_z(value("Roll")));
    Matrix placing{};
    for (std::size_t i = 0; i < 9; ++i) placing[i] = number(prototype, body, "R" + std::to_string(i), "body " + shown(body_number));
    const std::array<double, 3> offset{number(prototype, body, "x", "body"), number(prototype, body, "y", "body"), number(prototype, body, "z", "body")};
    const std::array<double, 3> at{value("x"), value("y"), value("z")};
    const Matrix rotation = multiply(placing, turn);

    RouterBox box{};
    for (std::size_t row = 0; row < 3; ++row) {
        double moved = offset[row];
        for (std::size_t k = 0; k < 3; ++k) {
            const double product = placing[row * 3 + k] * at[k];
            moved += product;
        }
        box.centre[row] = static_cast<float>(moved + physics.shift[row]);
        box.half[row] = static_cast<float>(size[row] / 2);
    }
    for (std::size_t i = 0; i < 9; ++i) box.rotation[i] = static_cast<float>(rotation[i]);
    box.round = value("class") == 3;
    return box;
}
}

std::vector<RouterBox> router_boxes(const E4pFile& prototype) {
    const E4pElement* router = child(prototype.root, "RouterCollisions");
    if (!router) return {};
    const std::optional<Physics> physics = physics_of(prototype);
    if (!physics) return {};

    std::vector<RouterBox> boxes;
    std::size_t index = 0;
    for (const E4pElement& entry : router->children) {
        const std::string context = "router collision " + std::to_string(++index);
        if (entry.name != "Collision") throw Error(prototype.path + ": " + context + " is a <" + entry.name + "> element");
        if (number(prototype, entry, "collision", context) == 0) continue;
        const double body_number = number(prototype, entry, "body", context), geom_number = number(prototype, entry, "geom", context);
        // Indices stored as floats may be NaN, which every comparison fails, or fractions.
        if (!index_of(body_number, physics->bodies.size())) {
            throw Error(prototype.path + ": " + context + " names body " + shown(body_number) + " of " + std::to_string(physics->bodies.size()));
        }
        const E4pElement& body = *physics->bodies[static_cast<std::size_t>(body_number)];
        const std::vector<const E4pElement*> geoms = children_named(body, "Geom");
        if (!index_of(geom_number, geoms.size())) {
            throw Error(prototype.path + ": " + context + " names geom " + shown(geom_number) + " of " + std::to_string(geoms.size()) + " in body " + shown(body_number));
        }
        boxes.push_back(geom_box(prototype, *physics, body, body_number, *geoms[static_cast<std::size_t>(geom_number)], context + "'s geom"));
    }
    return boxes;
}

bool blocks_whole(const E4pFile& prototype) {
    const E4pValue* collision = prototype.root.attribute("Collision");
    const auto* set = collision ? std::get_if<std::int32_t>(collision) : nullptr;
    if (!set || *set != 1) return false;
    const E4pElement* physics = child(prototype.root, "PhysicsObject");
    return !physics || (!physics->attribute("FileRef") && !child(*physics, "RigidBody"));
}

std::optional<RouterBox> model_box(const V3oModel& model) {
    if (model.vertices.empty()) return std::nullopt;
    std::array<std::int32_t, 3> least = model.vertices.front().position, most = least;
    for (const V3oVertex& vertex : model.vertices) {
        for (std::size_t i = 0; i < 3; ++i) {
            least[i] = std::min(least[i], vertex.position[i]);
            most[i] = std::max(most[i], vertex.position[i]);
        }
    }
    RouterBox box{{}, {1, 0, 0, 0, 1, 0, 0, 0, 1}, {}};
    for (std::size_t i = 0; i < 3; ++i) {
        const double low = least[i] / 100.0, high = most[i] / 100.0;
        box.centre[i] = static_cast<float>((low + high) / 2);
        box.half[i] = static_cast<float>((high - low) / 2);
    }
    return box;
}

std::vector<RouterBox> physics_boxes(const E4pFile& prototype) {
    const std::optional<Physics> physics = physics_of(prototype);
    if (!physics) return {};
    std::vector<RouterBox> boxes;
    for (std::size_t b = 0; b < physics->bodies.size(); ++b) {
        const std::vector<const E4pElement*> geoms = children_named(*physics->bodies[b], "Geom");
        for (std::size_t g = 0; g < geoms.size(); ++g) {
            const std::string context = "body " + std::to_string(b) + " geom " + std::to_string(g);
            boxes.push_back(geom_box(prototype, *physics, *physics->bodies[b], static_cast<double>(b), *geoms[g], context));
        }
    }
    return boxes;
}

PhysicsMaterial physics_material(const E4pFile& prototype) {
    const std::optional<Physics> physics = physics_of(prototype);
    if (!physics) return {};
    // Every installed geom has the three numbers; one a geom lacks counts as 0.
    const auto value = [](const E4pElement& geom, std::string_view name) -> float {
        if (const E4pValue* stored = geom.attribute(name)) {
            if (const auto* integer = std::get_if<std::int32_t>(stored)) return static_cast<float>(*integer);
            if (const auto* real = std::get_if<float>(stored)) return *real;
        }
        return 0;
    };
    PhysicsMaterial material;
    bool first = true;
    for (const E4pElement* body : physics->bodies) {
        for (const E4pElement* geom : children_named(*body, "Geom")) {
            material.mass += value(*geom, "mass");
            if (!first) continue;
            material.friction = value(*geom, "friction");
            material.bounce = value(*geom, "bounce");
            first = false;
        }
    }
    return material;
}
}
