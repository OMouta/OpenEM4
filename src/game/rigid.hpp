#pragma once
#include "game/world.hpp"
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Objects that fall: mission 01's collapse unfreezes two pieces of its church, and pushes the
// barrel when one of them meets it. An object a script sets falling keeps its body's shape and
// turns dynamic at the next step, from where it stands; from then on Jolt moves it under gravity
// against the ground, the objects, persons and vehicles, and the object stands where its body is
// after each step. What the original simulates is probe 28's to measure; each choice made
// without evidence is marked here or in collision.cpp.
namespace game {
// Why an object cannot be set falling or pushed, or nothing: it needs a body, on a map with a
// collision world, and must be no person or vehicle, whose bodies move with their orders.
std::optional<std::string> fall_refusal(const World& world, Entity entity);
// Sets an object falling, traced; one already falling is left as it is. The object must pass
// fall_refusal. In a callback that fails it is undone, as its body has not changed yet.
void unfreeze(World& world, Entity entity);
// Applies a force, in Jolt's newtons, to an object's body at a point in map coordinates, through
// the next step, traced. An object that is not falling is set falling first (chosen without
// evidence, probe 28). The object must pass fall_refusal.
void apply_force(World& world, Entity entity, Vec3 point, Vec3 force);
// Why an entity's body cannot be given settings, or nothing: it needs a body, on a map with a
// collision world. Persons and vehicles have theirs.
std::optional<std::string> settings_refusal(const World& world, Entity entity);
// Settings of an entity's body (BodySettings), traced, which Jolt takes at the next step: in a
// callback that fails they are undone and never reach it. The entity must pass settings_refusal.
//
// The friction replaces its prototype's geoms', in their unit (collision.cpp's jolt_friction);
// it acts where the body touches a falling one, and on the body itself once it falls.
void set_friction(World& world, Entity entity, float friction);
// A falling body that touched it after a step is pushed away from its origin, across the ground,
// by an acceleration of response metres a second squared through the next step, whether it moves
// or not; 0 pushes nothing. Mission 15's getaway car takes 5, mission 14's sliding waggons 50
// (chosen without evidence, probe 28).
void set_response(World& world, Entity entity, float response);
// What the body meets in Jolt's steps (CollisionMode). No sweep of a mover looks at it.
void set_collision_mode(World& world, Entity entity, CollisionMode mode);
// One tick's physics, called once a tick on a map with a collision world: the bodies of objects
// set falling turn dynamic, all bodies take their settings, falling bodies take the forces
// applied and the pushes of what they touch, Jolt steps, and each falling object moves
// to its body. An object whose body comes to rest is traced. Returns the pairs of objects that
// began to touch, each traced, the falling one first, or of two falling ones the earlier spawned;
// in the order of the first, then the second, by spawn. A pair with a deleted object is left out.
std::vector<std::pair<Entity, Entity>> step_bodies(World& world);
}
