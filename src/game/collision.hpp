#pragma once
#include "content/router.hpp"
#include "game/navigation.hpp"
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The bodies Jolt Physics holds for one world's objects: a static body for each placed or created
// object with a physics shape, a kinematic one for each person and vehicle, and the map's ground.
// The simulation asks them how far a mover can go along its way before it meets another mover.
// An object's body can be made to fall: it is then dynamic, Jolt moves it at each step, and the
// pairs of bodies that begin to touch are reported. T08 in plan/TASKS.md gives the evidence for
// each choice marked here.
namespace game {
// Jolt's tolerances are tuned for metres; a map unit is about 1.6 cm (a placed person's stored
// height is a median 110 units). 1/64 is a power of two, so converting between map units and Jolt's
// units is exact.
inline constexpr float metres_per_unit = 1.0f / 64;

// A body's shape in model space and map units: boxes, or without any an upright cylinder standing
// on the origin; and what its prototype gives it to fall with.
struct BodyShape {
    std::vector<content::RouterBox> boxes;
    float radius = 0, height = 0;
    content::PhysicsMaterial material;
};

// Where a falling body is: its origin in map units, its rotation as a quaternion (x, y, z, w), and
// whether Jolt has put it to sleep, at rest.
struct Pose {
    Vec3 position{};
    std::array<float, 4> rotation{0, 0, 0, 1};
    bool resting = false;
};

// What a body meets in a step, as SetCollisionMode sets it: everything; nothing, the ground
// included; everything, its touches reported but no body stopped or pushed by them; everything
// but the ground. Sweeps for movers do not look at it (chosen without evidence, probe 28).
enum class CollisionMode : std::uint8_t { all, none, no_response, no_world };

// The direction a vehicle faces in x and y, a unit vector. Bodies are upright: a vehicle's turns
// only about z.
using Facing = std::array<float, 2>;

// What the simulation spends in Jolt, for measuring only: none of it reaches the trace or the
// capture.
struct PhysicsCost {
    std::uint64_t casts = 0, steps = 0;
    std::chrono::nanoseconds total{}, worst_step{};
};

// A collision world as a save holds it: the shapes in the order made; every body but the ground's,
// which loading the map makes again, as its identifier, entity, shape, motion, pose in Jolt's
// metres and friction; the identifiers given and freed, so that bodies made later get the ones
// they would have got; the pairs that touched after the last step; and what Jolt keeps from step
// to step (speeds, sleep, contacts), as its state recorder writes it.
struct CollisionState {
    enum class Motion : std::uint8_t { still, mover, falling };
    struct Body {
        std::uint32_t id = 0;
        std::uint64_t entity = 0;
        std::uint32_t shape = 0;
        Motion motion = Motion::still;
        std::array<float, 3> position{};
        std::array<float, 4> rotation{0, 0, 0, 1};
        float friction = 0;
    };
    std::vector<BodyShape> shapes;
    std::optional<std::uint32_t> ground;  // The ground's identifier.
    std::vector<Body> bodies;             // By identifier.
    std::vector<std::uint8_t> sequences;  // The last sequence number each index was given.
    std::vector<std::uint32_t> freed;     // Indices free for reuse, the next one last.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> touching;
    std::string jolt;
};

class Collision {
public:
    Collision();
    ~Collision();
    Collision(const Collision&) = delete;
    Collision& operator=(const Collision&) = delete;

    // A shape bodies can share, as an index. Throws std::runtime_error if Jolt refuses it.
    std::uint32_t shape(const BodyShape& shape);
    const BodyShape& shape_of(std::uint32_t shape) const;
    // Adds a body of a shape for an entity at a position, kinematic for a mover, static otherwise.
    // rotation holds the rows of the object's placed rotation; a mover's body turns only by its
    // facing. Returns the body's identifier. Throws std::runtime_error when Jolt has no room.
    std::uint32_t add(std::uint64_t entity, std::uint32_t shape, bool mover, Vec3 position, const std::array<float, 9>& rotation, Facing facing);
    void remove(std::uint32_t body);
    // Puts a body at a position, a static or kinematic one turned to facing. A falling body keeps
    // its rotation and speed, and one that rests goes on resting, in the air if put there.
    void move(std::uint32_t body, Vec3 position, Facing facing);
    // The map's ground as a static body that falling bodies land on; no sweep meets it. The grid
    // must be square. Throws std::runtime_error otherwise or if Jolt refuses it.
    void ground(const Heights& heights);
    // Makes an object's static body of a shape fall: a dynamic body of that shape where it
    // stands, for the same entity. Returns the new body's identifier; the old one is gone.
    std::uint32_t fall(std::uint32_t body, std::uint32_t shape);
    // The other way about: a static body of the shape where the falling one is.
    std::uint32_t still(std::uint32_t body, std::uint32_t shape);
    // Wakes a falling body that rests.
    void wake(std::uint32_t body);
    // Adds an impulse to a falling body at a point in map coordinates: its mass times a speed in
    // map units a second.
    void push(std::uint32_t body, Vec3 point, Vec3 impulse);
    // A falling body's speed in map units a second, and the mass it falls with.
    Vec3 speed(std::uint32_t body) const;
    void set_speed(std::uint32_t body, Vec3 speed);
    float mass(std::uint32_t body) const;
    // Sets a body's friction, in the unit of its prototype's geoms, as fall takes theirs.
    void set_friction(std::uint32_t body, float friction);
    // The modes of the bodies that meet other than everything, and the bodies that throw back what
    // falls on them, replacing those set before.
    void set_modes(std::map<std::uint32_t, CollisionMode> modes, std::set<std::uint32_t> throwing);
    Pose pose(std::uint32_t body) const;
    // Brings Jolt's broad phase up to date after bodies have moved and moves the falling bodies;
    // called at each physics step. Returns the entities of each pair of bodies, one of them
    // falling, that touch now and did not after the last step, in the order of their bodies'
    // identifiers, and those of the bodies that touch the ground now. A pair whose bodies both
    // sleep still touches, and a sleeping body is not among those on the ground.
    struct Touched {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> began;
        std::vector<std::uint64_t> grounded;
    };
    Touched step(float seconds);

    // The movers whose shapes the shape of body, turned to facing, would meet if moved from where
    // it stands by way, a vector in map units: the entity of each and how far along way the shapes
    // touch, in map units, or, at distance 0, one it overlaps already and way leads further into.
    // One it overlaps that way leads out of is not met. Those counts rejects are left out.
    // Unordered.
    struct Hit {
        std::uint64_t entity = 0;
        double distance = 0;
        bool overlapping = false;
    };
    std::vector<Hit> sweep(std::uint32_t body, Facing facing, const std::array<double, 3>& way, const std::function<bool(std::uint64_t entity)>& counts);

    std::size_t movers() const;
    std::size_t stills() const;
    std::size_t shapes() const;
    const PhysicsCost& cost() const;

    CollisionState state() const;
    // Puts a collision world made by loading the same map, with its ground and placed bodies, in
    // the state given: its other bodies go, and those of the state are made. Throws
    // std::runtime_error if the ground differs or Jolt refuses the state.
    void restore(const CollisionState& state);

private:
    struct State;
    std::unique_ptr<State> state_;
};

// The facing of an object placed with a rotation's rows: its model x axis, which points along the
// way for 844 of 871 vehicles placed on forward paths, seen from above. (1, 0) if that axis is
// vertical or the rotation is zero.
Facing facing_of(const std::array<float, 9>& rotation);
// The facing of a way in x and y, or nothing if it has no length there.
std::optional<Facing> facing_along(const std::array<double, 3>& way);
}
