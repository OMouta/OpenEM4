#pragma once
#include "game/world.hpp"
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Objects that fall: mission 01's collapse unfreezes two pieces of its church, and pushes the
// barrel when one of them meets it. An object whose physics a script switches on keeps its body's
// shape and turns dynamic where it stands; from then on Jolt moves it under gravity against the
// ground, the objects, persons and vehicles, and the object stands where its body is after each
// step. The steps, gravity and pushes are the third probe run's (inventory section 8); each choice
// made without evidence is marked here or in collision.cpp.
namespace game {
// Why an object's physics cannot be switched on, or nothing: it needs a body, on a map with a
// collision world, and must be no person or vehicle, whose bodies move with their orders. An
// object must pass it before the calls below down to set_fall_speed.
std::optional<std::string> fall_refusal(const World& world, Entity entity);
// Whether an object's physics is on: a script switched it on, or the map placed the object, whatever
// its prototype says. One a script created starts with it off. As on the original.
bool simulated(const World& world, Entity entity);
// Whether it stands still: frozen by a script or never set moving, or come to rest.
bool frozen(const World& world, Entity entity);
// Switches an object's physics on, so that it falls, or off, so that it stands where it is, traced
// when it changes. Switching it on again leaves one that rests or is frozen as it is.
void enable_physics(World& world, Entity entity);
void disable_physics(World& world, Entity entity);
// Sets an object falling that stands still, on or off, and stops one until it is unfrozen; traced
// when it changes.
void unfreeze(World& world, Entity entity);
void freeze(World& world, Entity entity);
// Pushes an object's body at a point in map coordinates, traced: an impulse of 1.5 times the force
// in its mass times map units a second, by the third probe run's falling barrel. One that stands
// still is set falling; one whose physics is off stays, as on the original.
void apply_force(World& world, Entity entity, Vec3 point, Vec3 force);
// A falling object's speed in map units a second, none for any other, and the mass it falls with,
// 0 while its physics is off or it is frozen.
Vec3 fall_speed(const World& world, Entity entity);
void set_fall_speed(World& world, Entity entity, Vec3 speed);
float fall_mass(const World& world, Entity entity);
// Why an entity's body cannot be given settings, or nothing: it needs a body, on a map with a
// collision world. Persons and vehicles have theirs.
std::optional<std::string> settings_refusal(const World& world, Entity entity);
// Settings of an entity's body (BodySettings), traced, which Jolt takes at the next step. The
// entity must pass settings_refusal.
//
// The friction replaces its prototype's geoms', in their unit (collision.cpp's jolt_friction);
// it acts where the body touches a falling one, and on the body itself once it falls.
void set_friction(World& world, Entity entity, float friction);
// With any response but 0 a falling body that meets it bounces by the mean of 1 and its own
// bounce. In the third probe run barrels that fell 440 units on piles with responses of 5 and 50
// were thrown up about 145 and 170; what the value scales is not known.
void set_response(World& world, Entity entity, float response);
// What the body meets in Jolt's steps (CollisionMode). No sweep of a mover looks at it.
void set_collision_mode(World& world, Entity entity, CollisionMode mode);
// One tick's physics, called once a tick on a map with a collision world: all bodies take their
// settings, Jolt steps once or twice, and each falling object moves to its body. An object whose
// body comes to rest is traced. Returns what the mission's OnCollision hears of, in the order it
// happened, step by step: each pair of objects that began to touch in a step, traced, the falling
// one first, or of two falling ones the earlier spawned, and then the other way round, in the
// order of the first, then the second, by spawn; then each object that touches the ground, with a
// null one. A pair with a deleted object is left out.
std::vector<std::pair<Entity, Entity>> step_bodies(World& world);
}
