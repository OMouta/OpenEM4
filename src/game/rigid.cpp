#include "game/rigid.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <set>

namespace game {
namespace {
std::uint64_t spawn_of(const World& world, Entity entity) { return world.registry.get<Identity>(entity).spawn; }

// The objects that fall or have come to rest, in spawn order.
std::vector<Entity> falling_objects(const World& world) {
    std::vector<Entity> found;
    for (const auto [entity, falling] : world.registry.view<Falling>().each()) {
        if (!falling.frozen) found.push_back(entity);
    }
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

void drop(World& world, Entity entity, Falling& state) {
    Body& body = world.registry.get<Body>(entity);
    body.id = world.collision->fall(body.id, body.shape);
    state.frozen = state.resting = false;
}

void hold(World& world, Entity entity) {
    Body& body = world.registry.get<Body>(entity);
    body.id = world.collision->still(body.id, body.shape);
}

// The steps of 0.03 s the original's physics has made by a time: 517 every 300 ticks of 50 ms,
// by the third probe run's falling barrels, so one or two a tick.
std::int64_t steps_by(std::int64_t ms) { return ms * 517 / 15000; }
}

std::optional<std::string> fall_refusal(const World& world, Entity entity) {
    const Kind kind = world.registry.get<Identity>(entity).kind;
    if (kind == Kind::person || kind == Kind::vehicle) return label(world, entity) + " is a person or vehicle, whose falling is not implemented";
    if (!world.collision || !world.registry.all_of<Body>(entity)) return label(world, entity) + " has no body: its prototype has no physics shape, or the map no navigation";
    return std::nullopt;
}

bool simulated(const World& world, Entity entity) {
    if (world.registry.all_of<Falling>(entity)) return true;
    return world.collision && world.registry.all_of<Body>(entity) && world.registry.get<Identity>(entity).placed;
}

bool frozen(const World& world, Entity entity) {
    const Falling* state = world.registry.try_get<Falling>(entity);
    return !state || state->frozen || state->resting;
}

void enable_physics(World& world, Entity entity) {
    if (world.registry.all_of<Falling>(entity)) return;
    touch(world, entity);
    changed(world);
    drop(world, entity, world.registry.emplace<Falling>(entity));
    note(world, "physics of " + label(world, entity) + " on");
}

void disable_physics(World& world, Entity entity) {
    const Falling* state = world.registry.try_get<Falling>(entity);
    if (!state) return;
    touch(world, entity);
    changed(world);
    if (!state->frozen) hold(world, entity);
    world.registry.remove<Falling>(entity);
    note(world, "physics of " + label(world, entity) + " off");
}

void unfreeze(World& world, Entity entity) {
    if (!frozen(world, entity)) return;
    touch(world, entity);
    changed(world);
    Falling& state = world.registry.get_or_emplace<Falling>(entity, Falling{.frozen = true});
    if (state.frozen) drop(world, entity, state);
    else world.collision->wake(world.registry.get<Body>(entity).id);
    state.resting = false;
    note(world, "unfreeze " + label(world, entity));
}

void freeze(World& world, Entity entity) {
    Falling* state = world.registry.try_get<Falling>(entity);
    if (!state || state->frozen) return;
    touch(world, entity);
    changed(world);
    hold(world, entity);
    state->frozen = true;
    state->resting = false;
    note(world, "freeze " + label(world, entity));
}

void apply_force(World& world, Entity entity, Vec3 point, Vec3 force) {
    if (!simulated(world, entity)) {
        note(world, "force " + text(force) + " on " + label(world, entity) + " does nothing: its physics is not simulated");
        return;
    }
    unfreeze(world, entity);
    changed(world);
    world.collision->push(world.registry.get<Body>(entity).id, point, {force[0] * 1.5f, force[1] * 1.5f, force[2] * 1.5f});
    note(world, "force " + text(force) + " on " + label(world, entity) + " at " + text(point));
}

Vec3 fall_speed(const World& world, Entity entity) {
    const Falling* state = world.registry.try_get<Falling>(entity);
    return state && !state->frozen ? world.collision->speed(world.registry.get<Body>(entity).id) : Vec3{};
}

void set_fall_speed(World& world, Entity entity, Vec3 speed) {
    const Falling* state = world.registry.try_get<Falling>(entity);
    if (!state || state->frozen) return;
    changed(world);
    world.collision->set_speed(world.registry.get<Body>(entity).id, speed);
    note(world, "speed " + text(speed) + " of " + label(world, entity));
}

float fall_mass(const World& world, Entity entity) {
    const Falling* state = world.registry.try_get<Falling>(entity);
    return state && !state->frozen ? world.collision->mass(world.registry.get<Body>(entity).id) : 0;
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
    std::map<std::uint32_t, CollisionMode> modes;
    std::set<std::uint32_t> throwing;
    for (const auto [entity, settings, body] : registry.view<BodySettings, Body>().each()) {
        if (settings.friction) world.collision->set_friction(body.id, *settings.friction);
        if (settings.mode != CollisionMode::all) modes.emplace(body.id, settings.mode);
        if (settings.response != 0) throwing.insert(body.id);
    }
    world.collision->set_modes(std::move(modes), std::move(throwing));

    std::vector<std::pair<Entity, Entity>> told;
    for (std::int64_t step = steps_by(world.now_ms - world.step_ms); step < steps_by(world.now_ms); ++step) {
        const Collision::Touched touched = world.collision->step(0.03f);
        std::vector<std::pair<Entity, Entity>> began;
        for (const auto& [x, y] : touched.began) {
            Entity a = static_cast<Entity>(x), b = static_cast<Entity>(y);
            if (!alive(world, a) || !alive(world, b)) continue;
            const bool a_falls = !frozen(world, a), b_falls = !frozen(world, b);
            if (b_falls && (!a_falls || spawn_of(world, b) < spawn_of(world, a))) std::swap(a, b);
            began.emplace_back(a, b);
        }
        std::ranges::sort(began, {}, [&](const std::pair<Entity, Entity>& pair) { return std::pair{spawn_of(world, pair.first), spawn_of(world, pair.second)}; });
        for (const auto& [a, b] : began) {
            note(world, "touch " + label(world, a) + " and " + label(world, b));
            told.emplace_back(a, b);
            told.emplace_back(b, a);
        }
        std::vector<Entity> grounded;
        for (const std::uint64_t entity : touched.grounded) {
            if (alive(world, static_cast<Entity>(entity))) grounded.push_back(static_cast<Entity>(entity));
        }
        std::ranges::sort(grounded, {}, [&](Entity entity) { return spawn_of(world, entity); });
        for (const Entity entity : grounded) told.emplace_back(entity, entt::null);
    }

    for (const Entity entity : falling) {
        const Pose pose = world.collision->pose(registry.get<Body>(entity).id);
        registry.get<Position>(entity).value = pose.position;
        Falling& state = registry.get<Falling>(entity);
        state.rotation = pose.rotation;
        if (pose.resting && !state.resting) note(world, "rest " + label(world, entity) + " at " + text(pose.position));
        state.resting = pose.resting;
    }
    return told;
}
}
