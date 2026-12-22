#pragma once
#include "content/e4m.hpp"
#include "content/terrain_rules.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

// What vehicles route over and what decides where movers may go, built once from a map: the
// street network, the paths placed objects follow, and the areas virtual objects draw with the
// terrain rules. It does not change while the world runs, so route jobs read it from workers
// without locks; the terrain each area is set to, which scripts change, is kept apart in a vector
// replaced whole on each change. T08 in plan/TASKS.md gives the evidence for each choice marked
// here.
namespace game {
using Vec3 = std::array<float, 3>;
struct WalkMesh;

// Whether a point lies inside an outline seen from above: a ray from the point towards +x
// crosses it an odd number of times. A point on a left or lower edge is inside and one on a right
// or upper edge is not. The last point joins the first.
bool inside(const std::vector<std::array<float, 2>>& outline, Vec3 point);

// A map's ground: heights as content::E4mMap stores them, a grid over the square of 32768 units
// centred on the origin, its first row along the largest y.
struct Heights {
    std::uint32_t columns = 0, rows = 0;
    std::vector<std::uint16_t> values;
};
// The ground's z at (x, y), bilinear between the four samples around it, clamped to the grid's
// edge; 0 without a grid.
float ground_height(const Heights& heights, float x, float y);

// An area a virtual object draws.
struct Area {
    std::uint32_t id = 0;  // The map's.
    std::string name;
    std::vector<std::array<float, 2>> outline;  // x and y of each point, in the map's order.
    // It applies to points inside the outline whose z lies from bottom to top: from 100 units below
    // the outline's lowest point to its highest point plus the object's height. Bridge decks drawn
    // over water mostly lie above the water's top, and one LA freeplay street runs above a
    // Barricade's top. The 100 units are chosen without evidence (probe 20).
    float bottom = 0, top = 0;
    std::array<float, 4> box{};  // Least x and y, then greatest.
};

// Whether an area applies at a point: inside its outline, from its bottom to its top.
bool covers(const Area& area, Vec3 point);

// A straight stretch a mover drives along, split where it crosses an area's outline, with the
// areas covering each part.
struct Piece {
    double length = 0;
    std::uint32_t first = 0, count = 0;  // Into the network's covers.
};

struct Stretch {
    Vec3 start{}, end{};
    double length = 0;
    std::uint32_t first = 0, count = 0;  // Into the network's pieces.
};

// One direction of travel along a stretch of street between two nodes, at the street segment's
// lane offset to the right of the centre line.
struct Lane {
    std::uint32_t from = 0, to = 0;  // Nodes.
    std::uint32_t reverse = 0;       // The lane the other way along the same stretch.
    Stretch stretch;
    std::uint32_t first_turn = 0, turns = 0;  // The turns out of its end.
};

// From the end of one lane to the start of another at the node between them: a straight line.
struct Turn {
    std::uint32_t to = 0;
    Stretch stretch;
};

// Streets joined into a graph. Nodes lie on centre lines: the streets' points, where an end joins
// another street and where two streets cross. Lanes come in pairs, 2k along the street's stored
// direction and 2k + 1 back.
struct Network {
    std::vector<Vec3> nodes;
    std::vector<Lane> lanes;
    std::vector<Turn> turns;
    std::vector<Piece> pieces;
    std::vector<std::uint32_t> covers;  // Area indices.
};

// A path as placed objects follow it: its own points in the stored order, and the points persons,
// vehicles and objects make for in each direction, [0] in the stored order, [1] reversed. They keep
// to the right of each segment at its lane offset and turn where two segments' lanes cross, as
// persons did on mission 01's paths in the third probe run.
struct PathLine {
    std::uint32_t id = 0;  // The map's.
    std::string name;
    content::PathMode mode = content::PathMode::forward;
    float speed = 0;  // As stored, around 2 for persons and 7 for vehicles.
    bool delete_at_end = false;
    std::vector<Vec3> points;
    std::array<std::vector<Vec3>, 2> lane;
};

struct Navigation {
    std::vector<content::TerrainRule> rules;
    std::vector<Area> areas;          // In the map's order of virtual objects with an outline.
    std::vector<std::int32_t> terrains;  // The rule each area starts with, or -1 for a name the rules lack.
    Network land, water;
    std::vector<PathLine> paths;
    Heights heights;
    // The ground persons walk and vehicles drive off the streets (walk.hpp). The session builds
    // them; build_navigation leaves them empty.
    std::shared_ptr<const WalkMesh> persons, vehicles;
};

// Joins the streets of one kind, land or water, into a network. An end joins the nearest segment
// of another street within 50 units in x and y, and two streets join where they cross; in both
// cases only where their heights there differ by at most 100 units, so an overpass passes over.
Network build_network(const std::vector<content::E4mStreet>& streets, bool water, const std::vector<Area>& areas);
Navigation build_navigation(const content::E4mMap& map, std::vector<content::TerrainRule> rules);

// The terrain rule named so, compared without case, or -1. Data's mission 13 sets "freely
// accessible" and LA's stations "Freely Accessible", where the file has "Freely accessible".
std::int32_t find_terrain(const std::vector<content::TerrainRule>& rules, std::string_view name);

// The factor by which an area's terrain scales a class's speed: 0 where it may not go. A terrain
// that gives the class no value, or a name the rules lack, scales nothing (chosen without
// evidence, probe 19).
float area_factor(const Navigation& navigation, const std::vector<std::int32_t>& terrains, content::MoverClass mover, std::uint32_t area);
// The factor at a point: the least of the areas covering it, so that a blocked area wins where
// areas overlap, as the editor manual says; 1 where no area lies (chosen without evidence, probe 19).
float factor_at(const Navigation& navigation, const std::vector<std::int32_t>& terrains, content::MoverClass mover, Vec3 point);

// The segment of a line of points nearest a point in x and y, the first of equals: the squared
// distance and the index of its last point, or of the first of all for a point before the start of
// an open line. A closed line joins its last point to the first.
struct NearestSegment {
    double distance2 = 0;
    std::uint32_t end = 0;
};
NearestSegment nearest_segment(const std::vector<Vec3>& points, bool closed, Vec3 point);

// Splits the straight line from a to b where it crosses an area's outline and appends a piece
// for each part with the areas covering its middle; consecutive parts under the same areas make
// one piece.
void split(const std::vector<Area>& areas, Vec3 a, Vec3 b, std::vector<Piece>& pieces, std::vector<std::uint32_t>& covers);

// The way a vehicle drives from one point to another over a network.
struct StreetRoute {
    std::vector<Vec3> via;  // The points it drives through after the start, the last the target. Empty if none.
    double length = 0;      // Along via from the start.
    double onto = 0;        // From the start to where it joins the street.
    std::string failure;    // Why there is no route.
};

// Whether a mover can go from a point to another off the streets, as the vehicles' walkable mesh
// says; route_streets asks it of the legs to and from the streets.
using GroundTest = std::function<bool(Vec3 from, Vec3 to)>;

// The quickest way from one point to another for a class of mover: straight onto the nearest
// street it can reach so, along lanes and through junctions, then straight off the street nearest
// the target to it. Travel time is length over the terrain's factor; a way through an area closed
// to the class is not taken, except out of one the mover stands in. Equal times take the way
// found first, so the same query always gives the same route. Given a ground test, the street to
// join or leave is the nearest whose leg passes it as well, of the ground_tries nearest that a
// straight line reaches; if none of them passes, the nearest a straight line reaches, as without
// one (chosen without evidence, probe 26).
inline constexpr int ground_tries = 16;
StreetRoute route_streets(const Navigation& navigation, const Network& network, const std::vector<std::int32_t>& terrains, content::MoverClass mover, Vec3 from, Vec3 to,
                          const GroundTest* ground = nullptr);
}
