#pragma once
#include "content/e4p.hpp"
#include "content/v3o.hpp"
#include <array>
#include <optional>
#include <vector>

namespace content {
// A box of a prototype's physics geometry that the route finder treats as a barricade, in model
// space and model units. A point of the box is centre + rotation * (a, b, c) with |a|, |b| and
// |c| at most half[0], half[1] and half[2]; rotation holds the rows of the matrix. A round one is
// the box around a cylinder along its z, which its body falls as.
struct RouterBox {
    std::array<float, 3> centre;
    std::array<float, 9> rotation;
    std::array<float, 3> half;
    bool round = false;
};

// The boxes of the geoms a prototype's RouterCollisions entries name with collision 1, in the
// entries' order: the editor's "router collision" box, checked. Entries with 0 name walkable
// floors, decks, roofs and flat debris. T08 in plan/TASKS.md gives the evidence for each rule:
//
// - Each entry names a RigidBody of the PhysicsObject and a Geom of that body, both counted
//   from 0.
// - A geom of class 1 is a box whose width, height and length are its full extents along its own
//   x, y and z. Its centre is the geom's x, y and z plus the PhysicsObject's modelTransX, Y and
//   Z. Yaw, Pitch and Roll, in radians, turn it about x, y and z: rotation is Rx(Yaw) Ry(-Pitch)
//   Rz(Roll), each counter-clockwise looking down its axis: of the 48 orders and signs the one
//   whose boxes hold most of the base models they belong to, for the 52 geoms with all three
//   angles 0.94 of the most any holds against 0.80 for the next. In the third probe run debris
//   slid down mission 01's crane as this has it.
// - Classes 2 (radius) and 4 (radius and length) give the box around a sphere and around a
//   capsule along the geom's z, the caps included (chosen; probe 24). Class 3 (radius and length)
//   gives the box around a cylinder of that length: in the third probe run mission 01's barrel
//   stood on its geom's flat end and came to rest a radius above the ground when it lay.
// - A body's x, y and z and the rows R0 to R8 place its geoms. Every single-body prototype has
//   the identity at the origin; for the 63 with several bodies this is chosen.
// - A physics object whose FileRef names another file, as 557 persons' and five carried ladders'
//   do, gives no boxes.
//
// Throws Error for an entry naming a body or geom that does not exist, a geom of another class or
// a missing number.
std::vector<RouterBox> router_boxes(const E4pFile& prototype);

// Whether a prototype closes the ground under the whole box of its model: its Collision is 1 and it
// has no body whose geoms router_boxes could name. 740 installed objects are like this, among them
// fences, poles and bus stops. In the third probe run a bus stop and a pole held up walkers, and
// cars went round a fence.
bool blocks_whole(const E4pFile& prototype);

// The box around a model's vertices, in model units; none for a model without any.
std::optional<RouterBox> model_box(const V3oModel& model);

// Every geom of every body of the prototype's PhysicsObject as a box, in file order, placed as
// router_boxes places those its entries name, router collision set or not: the shapes the physics
// object collides with. None for a physics object that names another file, as persons' do. Throws
// Error for a geom of another class or a missing number.
std::vector<RouterBox> physics_boxes(const E4pFile& prototype);

// What the geoms of a prototype's physics object give a body that falls: the sum of their mass,
// and the friction and bounce of the first; zero for a number a geom lacks. A physics object that
// names another file or has no geom gives nothing.
struct PhysicsMaterial {
    float mass = 0, friction = 0, bounce = 0;
};
PhysicsMaterial physics_material(const E4pFile& prototype);
}
