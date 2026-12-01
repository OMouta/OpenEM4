#include "content/router.hpp"
#include "content/error.hpp"
#include <cmath>
#include <cstddef>
#include <cstdint>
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
}

std::vector<RouterBox> router_boxes(const E4pFile& prototype) {
    const E4pElement* physics = child(prototype.root, "PhysicsObject");
    const E4pElement* router = child(prototype.root, "RouterCollisions");
    if (!physics || !router || physics->attribute("FileRef")) return {};
    std::vector<const E4pElement*> bodies;
    for (const E4pElement& body : physics->children) {
        if (body.name == "RigidBody") bodies.push_back(&body);
    }
    const std::array<double, 3> shift{number(prototype, *physics, "modelTransX", "PhysicsObject"), number(prototype, *physics, "modelTransY", "PhysicsObject"),
                                      number(prototype, *physics, "modelTransZ", "PhysicsObject")};

    std::vector<RouterBox> boxes;
    std::size_t index = 0;
    for (const E4pElement& entry : router->children) {
        const std::string context = "router collision " + std::to_string(++index);
        if (entry.name != "Collision") throw Error(prototype.path + ": " + context + " is a <" + entry.name + "> element");
        if (number(prototype, entry, "collision", context) == 0) continue;
        const double body_number = number(prototype, entry, "body", context), geom_number = number(prototype, entry, "geom", context);
        if (body_number < 0 || body_number >= static_cast<double>(bodies.size())) {
            throw Error(prototype.path + ": " + context + " names body " + std::to_string(static_cast<long long>(body_number)) + " of " + std::to_string(bodies.size()));
        }
        const E4pElement& body = *bodies[static_cast<std::size_t>(body_number)];
        std::vector<const E4pElement*> geoms;
        for (const E4pElement& geom : body.children) {
            if (geom.name == "Geom") geoms.push_back(&geom);
        }
        if (geom_number < 0 || geom_number >= static_cast<double>(geoms.size())) {
            throw Error(prototype.path + ": " + context + " names geom " + std::to_string(static_cast<long long>(geom_number)) + " of " + std::to_string(geoms.size()) +
                        " in body " + std::to_string(static_cast<long long>(body_number)));
        }
        const E4pElement& geom = *geoms[static_cast<std::size_t>(geom_number)];
        const std::string geom_context = context + "'s geom";
        const auto value = [&](std::string_view name) { return number(prototype, geom, name, geom_context); };

        std::array<double, 3> size{};
        switch (const auto kind = static_cast<std::int64_t>(value("class"))) {
        case 1: size = {value("width"), value("height"), value("length")}; break;
        case 2: size = {2 * value("radius"), 2 * value("radius"), 2 * value("radius")}; break;
        case 3:
        case 4: size = {2 * value("radius"), 2 * value("radius"), value("length") + 2 * value("radius")}; break;
        default: throw Error(prototype.path + ": " + geom_context + " has class " + std::to_string(kind) + ", not 1 to 4");
        }
        const Matrix turn = multiply(multiply(about_x(value("Yaw")), about_y(value("Pitch"))), about_z(value("Roll")));
        Matrix placing{};
        for (std::size_t i = 0; i < 9; ++i) placing[i] = number(prototype, body, "R" + std::to_string(i), "body " + std::to_string(static_cast<long long>(body_number)));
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
            box.centre[row] = static_cast<float>(moved + shift[row]);
            box.half[row] = static_cast<float>(size[row] / 2);
        }
        for (std::size_t i = 0; i < 9; ++i) box.rotation[i] = static_cast<float>(rotation[i]);
        boxes.push_back(box);
    }
    return boxes;
}
}
