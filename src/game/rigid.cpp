#include "game/rigid.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>

namespace game {
namespace {
std::uint64_t spawn_of(const World& world, Entity entity) { return world.registry.get<Identity>(entity).spawn; }

// The objects set falling, in spawn order.
std::vector<Entity> falling_objects(const World& world) {
    const auto view = world.registry.view<Falling>();
    std::vector<Entity> found(view.begin(), view.end());
    std::ranges::sort(found, {}, [&](Entity entity) { return spawn_of(world, entity); });
    return found;
}

std::string number(float value) {
    char text[64];
    std::snprintf(text, sizeof text, "%.3f", value);
    return text;
}

BodySettings& settings_of(World& world, Entity entity) {
    touch(world, entity);
    changed(world);
    return world.registry.get_or_emplace<BodySettings>(entity);
}
}

std::optional<std::string> fall_refusal(const World& world, Entity entity) {
    const Kind kind = world.registry.get<Identity>(entity).kind;
    if (kind == Kind::person || kind == Kind::vehicle) return label(world, entity) + " is a person or vehicle, whose falling is not implemented";
    if (!world.collision || !world.registry.all_of<Body>(entity)) return label(world, entity) + " has no body: its prototype has no physics shape, or the map no navigation";
    return std::nullopt;
}

void unfreeze(World& world, Entity entity) {
    if (world.registry.all_of<Falling>(entity)) return;
    touch(world, entity);
    changed(world);
    world.registry.emplace<Falling>(entity);
    note(world, "unfreeze " + label(world, entity));
}

void apply_force(World& world, Entity entity, Vec3 point, Vec3 force) {
    unfreeze(world, entity);
    changed(world);
    world.forces.push_back({entity, point, force});
    note(world, "force " + text(force) + " on " + label(world, entity) + " at " + text(point));
}

std::optional<std::string> settings_refusal(const World& world, Entity entity) {
    if (!world.collision || !world.registry.all_of<Body>(entity)) return label(world, entity) + " has no body: its prototype has no physics shape, or the map no navigation";
    return std::nullopt;
}

void set_friction(World& world, Entity entity, float friction) {
    settings_of(world, entity).friction = friction;
    note(world, "friction " + number(friction) + " of " + label(world, entity));
}

void set_response(World& world, Entity entity, float response) {
    settings_of(world, entity).response = response;
    note(world, "response by forces " + number(response) + " of " + label(world, entity));
}

void set_collision_mode(World& world, Entity entity, CollisionMode mode) {
    settings_of(world, entity).mode = mode;
    constexpr const char* names[]{"all", "none", "no response", "no world"};
    note(world, "collision mode " + std::string(names[static_cast<int>(mode)]) + " of " + label(world, entity));
}

std::vector<std::pair<Entity, Entity>> step_bodies(World& world) {
    Registry& registry = world.registry;
    const std::vector<Entity> falling = falling_objects(world);
    for (const Entity entity : falling) {
        Falling& state = registry.get<Falling>(entity);
        if (state.started) continue;
        Body& body = registry.get<Body>(entity);
        body.id = world.collision->fall(body.id, body.shape);
        state.started = true;
    }
    // What scripts set reaches Jolt only here, after the callbacks that might have been undone.
    std::map<std::uint32_t, CollisionMode> modes;
    for (const auto [entity, settings, body] : registry.view<BodySettings, Body>().each()) {
        if (settings.friction) world.collision->set_friction(body.id, *settings.friction);
        if (settings.mode != CollisionMode::all) modes.emplace(body.id, settings.mode);
    }
    world.collision->set_modes(std::move(modes));
    const float seconds = static_cast<float>(world.step_ms) / 1000;
    for (const auto& [x, y] : world.collision->touching()) {
        const auto a = static_cast<Entity>(x), b = static_cast<Entity>(y);
        if (!alive(world, a) || !alive(world, b)) continue;
        for (const auto& [from, pushed] : {std::pair{a, b}, std::pair{b, a}}) {
            const BodySettings* settings = registry.try_get<BodySettings>(from);
            const Falling* state = registry.try_get<Falling>(pushed);
            if (settings && settings->response != 0 && state && state->started) {
                world.collision->shove(registry.get<Body>(pushed).id, registry.get<Position>(from).value, settings->response * seconds);
            }
        }
    }
    for (const Force& force : world.forces) {
        if (alive(world, force.entity)) world.collision->push(registry.get<Body>(force.entity).id, force.point, force.force);
    }
    world.forces.clear();

    const std::vector<std::pair<std::uint64_t, std::uint64_t>> touched = world.collision->step(static_cast<float>(world.step_ms) / 1000);

    for (const Entity entity : falling) {
        const Pose pose = world.collision->pose(registry.get<Body>(entity).id);
        registry.get<Position>(entity).value = pose.position;
        Falling& state = registry.get<Falling>(entity);
        state.rotation = pose.rotation;
        if (pose.resting && !state.resting) note(world, "rest " + label(world, entity) + " at " + text(pose.position));
        state.resting = pose.resting;
    }

    std::vector<std::pair<Entity, Entity>> began;
    for (const auto& [x, y] : touched) {
        Entity a = static_cast<Entity>(x), b = static_cast<Entity>(y);
        if (!alive(world, a) || !alive(world, b)) continue;
        const bool a_falls = registry.all_of<Falling>(a), b_falls = registry.all_of<Falling>(b);
        if (b_falls && (!a_falls || spawn_of(world, b) < spawn_of(world, a))) std::swap(a, b);
        began.emplace_back(a, b);
    }
    std::ranges::sort(began, {}, [&](const std::pair<Entity, Entity>& pair) { return std::pair{spawn_of(world, pair.first), spawn_of(world, pair.second)}; });
    for (const auto& [a, b] : began) note(world, "touch " + label(world, a) + " and " + label(world, b));
    return began;
}
}
