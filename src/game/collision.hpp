#pragma once
#include "content/router.hpp"
#include "game/navigation.hpp"
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

// The bodies Jolt Physics holds for one world's objects: a static body for each placed or created
// object with a physics shape, a kinematic one for each person and vehicle. The simulation asks
// them one question, how far a mover can go along its way before it meets another mover. Nothing
// here is simulated: no body falls, turns or is pushed. T08 in plan/TASKS.md gives the evidence
// for each choice marked here.
namespace game {
// Jolt's tolerances are tuned for metres; a map unit is about 1.6 cm (a placed person's stored
// height is a median 110 units). 1/64 is a power of two, so converting between map units and Jolt's
// units is exact.
inline constexpr float metres_per_unit = 1.0f / 64;

// A body's shape in model space and map units: boxes, or without any an upright cylinder standing
// on the origin.
struct BodyShape {
    std::vector<content::RouterBox> boxes;
    float radius = 0, height = 0;
};

// The direction a vehicle faces in x and y, a unit vector. Bodies are upright: a vehicle's turns
// only about z.
using Facing = std::array<float, 2>;

// What the simulation spends in Jolt, for measuring only: none of it reaches the trace or the
// capture.
struct PhysicsCost {
    std::uint64_t casts = 0, steps = 0;
    std::chrono::nanoseconds total{}, worst_step{};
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
    void move(std::uint32_t body, Vec3 position, Facing facing);
    // Brings Jolt's broad phase up to date after bodies have moved; called once a tick. With no
    // dynamic body nothing is integrated.
    void step(float seconds);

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
