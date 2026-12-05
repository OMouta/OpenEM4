#include "game/world.hpp"
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

// Trains and their waggons: world.hpp states the rules (couple). Arithmetic is in double, one
// operation a statement, as T07's movement, so that every platform rounds the same.
namespace game {
namespace {
Facing facing_of(const World& world, Entity entity) {
    if (const Faces* faces = world.registry.try_get<Faces>(entity)) return faces->value;
    const auto placed = world.placed_facings.find(world.registry.get<Identity>(entity).map_id);
    return placed != world.placed_facings.end() ? placed->second : Facing{1, 0};
}

// The way from one point to another in x and y, as a unit, and how far it is; none for points that
// coincide there.
struct Way {
    double x = 0, y = 0, length = 0;
};
Way way(Vec3 from, Vec3 to) {
    const double dx = static_cast<double>(to[0]) - from[0];
    const double dy = static_cast<double>(to[1]) - from[1];
    const double dx2 = dx * dx;
    const double dy2 = dy * dy;
    const double length = std::sqrt(dx2 + dy2);
    if (length == 0) return {};
    return {dx / length, dy / length, length};
}

Entity last_car(const World& world, Entity train) {
    const Train* hauled = world.registry.try_get<Train>(train);
    return hauled && !hauled->waggons.empty() ? hauled->waggons.back().entity : train;
}
}

void couple(World& world, Entity train, Entity waggon) {
    const Registry& registry = world.registry;
    if (waggon == train) throw std::invalid_argument(label(world, train) + " cannot draw itself");
    if (registry.get<Identity>(waggon).kind == Kind::person) throw std::invalid_argument(label(world, waggon) + " is a person");
    if (const Coupled* coupled = registry.try_get<Coupled>(waggon)) throw std::invalid_argument(label(world, waggon) + " is coupled to " + label(world, coupled->train) + " already");
    if (const Train* hauled = registry.try_get<Train>(waggon); hauled && !hauled->waggons.empty()) throw std::invalid_argument(label(world, waggon) + " draws waggons of its own");
    if (const Coupled* coupled = registry.try_get<Coupled>(train)) throw std::invalid_argument(label(world, train) + " is a waggon of " + label(world, coupled->train));
    const Entity ahead = last_car(world, train);
    const Vec3 at = registry.get<Position>(waggon).value;
    const Way back = way(registry.get<Position>(ahead).value, at);
    const Facing facing = facing_of(world, waggon);
    // Faces away from the car ahead: its facing points the way from that car to it.
    const double x_x = facing[0] * back.x;
    const double y_y = facing[1] * back.y;
    const bool reversed = x_x + y_y > 0;
    touch(world, train);
    touch(world, waggon);
    changed(world);
    world.registry.get_or_emplace<Train>(train).waggons.push_back({waggon, static_cast<float>(back.length), reversed});
    world.registry.emplace<Coupled>(waggon, train);
    char gap[32];
    std::snprintf(gap, sizeof gap, "%.2f", back.length);
    note(world, "couple " + label(world, waggon) + " to " + label(world, train) + " behind " + label(world, ahead) + " at " + gap + " units" + (reversed ? ", facing away" : ""));
}

void uncouple(World& world, Entity train, Entity waggon, std::string_view why) {
    touch(world, train);
    touch(world, waggon);
    changed(world);
    std::vector<Waggon>& waggons = world.registry.get<Train>(train).waggons;
    for (std::size_t i = 0; i < waggons.size(); ++i) {
        if (waggons[i].entity != waggon) continue;
        if (i + 1 < waggons.size()) {
            touch(world, waggons[i + 1].entity);
            waggons[i + 1].gap += waggons[i].gap;
        }
        waggons.erase(waggons.begin() + static_cast<std::ptrdiff_t>(i));
        break;
    }
    if (waggons.empty()) world.registry.remove<Train>(train);
    world.registry.remove<Coupled>(waggon);
    note(world, "uncouple " + label(world, waggon) + " from " + label(world, train) + ": " + std::string(why));
}

void haul(World& world, Entity train) {
    Vec3 ahead = world.registry.get<Position>(train).value;
    for (const Waggon& waggon : world.registry.get<Train>(train).waggons) {
        Vec3& at = world.registry.get<Position>(waggon.entity).value;
        const Way back = way(ahead, at);
        // A waggon standing on the car ahead in x and y stays where it is.
        if (back.length > 0) {
            const double gap = waggon.gap;
            const double dx = back.x * gap;
            const double dy = back.y * gap;
            at = {static_cast<float>(ahead[0] + dx), static_cast<float>(ahead[1] + dy), at[2]};
            if (Faces* faces = world.registry.try_get<Faces>(waggon.entity)) {
                faces->value = waggon.reversed ? Facing{static_cast<float>(back.x), static_cast<float>(back.y)} : Facing{static_cast<float>(-back.x), static_cast<float>(-back.y)};
            }
        }
        if (const Body* body = world.registry.try_get<Body>(waggon.entity); body && world.collision) {
            const Faces* faces = world.registry.try_get<Faces>(waggon.entity);
            world.collision->move(body->id, at, faces ? faces->value : Facing{1, 0});
        }
        ahead = at;
    }
}
}
