#pragma once
#include "content/e4m.hpp"
#include "content/router.hpp"
#include "content/terrain_rules.hpp"
#include "game/navigation.hpp"
#include "jobs/scheduler.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class dtNavMesh;

// The ground persons walk and vehicles drive off the streets: a Recast navigation mesh built from
// a map's height grid and the boxes of its placed objects that block the mover, which Detour
// searches. T08 in plan/TASKS.md gives the evidence for each choice marked here.
namespace game {
// The mover a mesh is built for, in map units, and the cells Recast samples the ground in. A
// tile is that many cells a side.
struct Agent {
    float radius = 0, height = 0, climb = 0;
    float slope = 0;  // The steepest walkable ground, in degrees.
    float cell = 0, cell_height = 0;
    int tile = 0;
};

// Persons: the median height of the 11,374 placed persons' stored bounds, 110 units. Facing x,
// their bounds are a median 22 units deep and 67 wide; the radius of 20 lies between half of each
// (chosen without evidence, probe 25). The climb of 30 units and the slope of 45 degrees, Recast's
// default, are chosen; 1.4% of the installed maps' grid cells are steeper.
inline constexpr Agent person_agent{.radius = 20, .height = 110, .climb = 30, .slope = 45, .cell = 10, .cell_height = 2, .tile = 128};
// Vehicles: half the median width of the 4,732 placed vehicles facing x, 90.5 units, and the
// 90th percentile of all placed vehicles' height, 126. Climb and slope as persons'.
inline constexpr Agent vehicle_agent{.radius = 45, .height = 126, .climb = 30, .slope = 45, .cell = 15, .cell_height = 2, .tile = 128};

// What a mesh is built from.
struct WalkInput {
    const Heights* heights = nullptr;
    // The corners of each router box of the objects the map places, in map space.
    std::vector<std::array<Vec3, 8>> obstacles;
    // Areas mark the polygons they cover, so that a query can rate them by terrain.
    const std::vector<Area>* areas = nullptr;
    std::array<float, 4> extent{};  // Least x and y, then greatest.
};

// The part of a map a mesh covers: the height grid's square, as the original's persons and cars went
// where a map has nothing placed. Zero size if the map has no objects, paths, streets, virtual
// objects or triggers.
std::array<float, 4> walk_extent(const content::E4mMap& map);

// The corners of a router box placed by an object's position and nine rotation values, applied
// as rows to columns, as the renderer places models.
std::array<Vec3, 8> place_box(const content::RouterBox& box, const content::E4mObject& object);

struct WalkMesh {
    Agent agent;
    std::unique_ptr<dtNavMesh, void (*)(dtNavMesh*)> mesh{nullptr, nullptr};
    // For each tile, by its index in the mesh, the areas covering the ground of each area number
    // its polygons carry, from 1: covers[tile][number - 1].
    std::vector<std::vector<std::vector<std::uint32_t>>> covers;
    std::size_t tiles = 0, polygons = 0, bytes = 0;  // Tiles holding polygons, and their data.
};

// Builds a mesh tile by tile on the scheduler's workers, each tile from the input alone, then adds
// the tiles in order, so the mesh does not depend on the number of workers. Throws
// std::runtime_error if Recast or Detour fails, naming the tile.
WalkMesh build_walk_mesh(const WalkInput& input, const Agent& agent, jobs::Scheduler& jobs);

// The way over a mesh from one point to another for a class of mover.
struct WalkRoute {
    std::vector<Vec3> via;  // The points after the start, the last the end. Empty if none.
    double length = 0;      // Along via from the start.
    std::string failure;    // Why there is none.
    bool start_off = false, end_off = false;  // The failure is that this end lies too far from the mesh.
};

// The point of the mesh nearest a point within across units in x and y and up units up or down,
// Detour's findNearestPoly, on the ground there (ground_height); none if no polygon lies so near.
std::optional<Vec3> nearest_walkable(const Heights& heights, const WalkMesh& mesh, Vec3 point, float across, float up);

// The quickest way over the mesh: Detour's A* over polygons, each part's length over the terrain
// factor of the areas covering it, through no polygon closed to the class except where the mover
// stands; then the corners of the polygons it passes, pulled tight. The start and the end move
// onto the mesh within 200 units across and 400 up or down. Corners lie on the ground (ground_height);
// the end is the target where it lies on the mesh.
WalkRoute walk(const Navigation& navigation, const WalkMesh& mesh, const std::vector<std::int32_t>& terrains, content::MoverClass mover, Vec3 from, Vec3 to);

// Whether the straight line from a point of the mesh to another stays on it, and out of the areas
// closed to the class but those the mover stands in. walk goes round slow ground on such a line.
bool walks_straight(const Navigation& navigation, const WalkMesh& mesh, const std::vector<std::int32_t>& terrains, content::MoverClass mover, Vec3 from, Vec3 to);
}
