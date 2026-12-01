#pragma once
#include "content/e4m.hpp"
#include "content/terrain_rules.hpp"
#include "game/collision.hpp"
#include "game/navigation.hpp"
#include "jobs/scheduler.hpp"
#include <entt/entity/registry.hpp>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The smallest world in which command and mission scripts run headless: entities with positions
// and action queues in an EnTT registry, simulated time in fixed steps, timers, and a trace of
// every change a script can observe. A move follows a route a job computes: over the streets for
// a vehicle on a map that has them, over the walkable ground for a person and for a vehicle off
// the streets on a map with navigation, otherwise a straight line at a fixed speed. Placed
// objects follow their paths. A mover advances along its route's points at its speed. On a map
// with navigation, objects with a physics shape, persons and vehicles have bodies in a collision
// world, which follow them. Vehicle dynamics and rigid bodies are not modelled.
namespace game {
// What a route is computed from, copied when it is asked for, so that the job reads nothing the
// simulation goes on to change.
struct RouteQuery {
    Vec3 from{}, to{};
    // For a person or vehicle on a map with navigation: the navigation, the terrain each area was
    // set to when the route was asked for and the mover's class; the network a vehicle drives on;
    // and the mesh it walks, a person's or, off the streets, a ground vehicle's. Without a network
    // or a mesh the route is the straight line.
    std::shared_ptr<const Navigation> navigation;
    std::shared_ptr<const std::vector<std::int32_t>> terrains;
    const Network* network = nullptr;
    const WalkMesh* walk = nullptr;
    content::MoverClass mover = content::MoverClass::anything;
};

// The path a move follows: the straight line, with the offset and length a move needs, or the
// points it goes through over the streets or the walkable ground.
struct Route {
    Vec3 from{}, to{};
    std::array<double, 3> offset{};
    double length = 0;
    std::vector<Vec3> via;  // The points after from, the last the end. Empty for the straight line.
    std::string failure;    // Why no route was found. The move then ends where the mover stands.
    std::chrono::nanoseconds took{};  // How long the job took, for measuring only.
    bool by_street = false;  // Over the streets, rather than over the ground alone.
    // The terrain each area was set to when the route was found; none for the straight line.
    std::shared_ptr<const std::vector<std::int32_t>> terrains;
};

Route straight_route(const RouteQuery& query);
// Over the network the query names, with the legs to and from it over the mesh it names; over the
// mesh alone without a network or on a network with no streets; the straight line without either
// (chosen without evidence, probe 18).
Route find_route(const RouteQuery& query);

// A route asked of a job for a move that has started. It is applied at the next tick boundary,
// which waits for it (session.cpp states the order).
struct RouteRequest {
    std::uint64_t generation = 0;  // The world's generation and topology when it was asked for.
    std::uint64_t topology = 0;
    jobs::Job job;
    std::shared_ptr<Route> route;  // What the job writes.
};

// What GetType reports for an object, from the map's object type.
enum class Kind : std::uint8_t { floor, object, house, open_house, vehicle, person };

// Where a pushed action goes: the scripts' ACTION_NEWLIST, ACTION_APPEND, ACTION_INSERT,
// ACTION_INSERTAFTERFIRST and ACTION_REPLACEFIRST.
enum class Insert : std::uint8_t { newlist, append, insert, insert_after_first, replace_first };

// A 32-bit slot and a 32-bit version. The identifier is the script handle: deleting an entity
// makes it invalid at once, and it stays so for 2^32 - 1 reuses of its slot.
enum class Entity : std::uint64_t {};
using Registry = entt::basic_registry<Entity>;

// Which of a vehicle's doors a person makes for: the scripts' TargetPoint values TARGET_ANY,
// TARGET_PASSENGERDOOR, TARGET_REARDOOR and TARGET_EQUIPMENTDOOR (door_point says which door); or
// beside a person, where TARGET_TREATMENT, TARGET_TOUCHPERSON and TARGET_FOLLOW put the mover.
enum class DoorKind : std::uint8_t { any, passenger, rear, equipment, beside };

// What a person holds that a vehicle or object gives: the eight items an object's flags say it
// holds, bits 16 to 23 in this order, as the unit files' equipment lists match them (T08 item 3
// (c)).
enum class Tool : std::uint8_t { none, extinguisher, shears, chainsaw, hose, jump_pad, road_block, flash_grenade, axe };
// The bit of an object's flags that says it holds a tool.
constexpr std::uint32_t holds(Tool tool) { return std::uint32_t{0x10000} << (static_cast<int>(tool) - 1); }
// Each tool's name in traces, in the order of Tool.
inline constexpr const char* tool_names[]{"nothing", "fire extinguisher", "shears", "chain saw", "fire hose", "jump pad", "road block", "flash grenade", "axe"};

// A door of a vehicle's prototype: its Door element's ActionType and the door child's position in
// the vehicle's model.
struct Door {
    std::int32_t action = 0;
    Vec3 position{};
};

struct Action {
    // execute, delete_owner, enter, leave, turn, equip, unequip, lift and load end as they start:
    // execute issues its command, which runs with the commands of that tick boundary; delete_owner
    // deletes the object; enter seats it in a vehicle, leave puts it out of one, turn turns it to
    // face an object; equip takes a tool from a vehicle or object, unequip puts the tool away;
    // lift picks up a person and load puts the person held into a vehicle. heal treats a person
    // until its life is whole; arrest takes World::arrest_ms, then the officer leads the person;
    // use runs the time its command gives, then the tool takes effect.
    enum class Type : std::uint8_t { move, wait, execute, delete_owner, enter, leave, turn, equip, unequip, heal, lift, load, arrest, use };
    std::uint32_t id = 0;  // In push order, from 1.
    Type type = Type::wait;
    Vec3 target{};                 // A move's destination.
    bool flag = false;             // A move's third argument or an execute's fifth, whose meanings are unknown.
    std::int64_t remaining_ms = 0;  // What a wait has left to run.
    // What an execute runs: the command, its target and childID. Also the object an enter, leave,
    // turn or a move to a door names.
    std::string command;
    Entity object{};
    std::string object_label;  // For the trace, should the target be deleted first.
    std::int32_t child = 0;
    // A move to a vehicle's door: which door. Its target is found when it starts.
    std::optional<DoorKind> door;
    // What an equip takes.
    Tool tool = Tool::none;
    // A move in a straight line whatever the map has, as a called vehicle drives in from its entry.
    bool straight = false;
    // A return to base: a move to the vehicle's exit point, found when it starts, after which the
    // vehicle leaves the map.
    bool home = false;
    bool started = false;
    std::int64_t started_ms = 0;
    Vec3 from{};  // Where a move started.
    // A started move's route, first as asked for, then as applied. A move without one stays.
    std::optional<RouteRequest> requested;
    std::shared_ptr<const Route> route;
    std::uint32_t next = 0;  // On a route over streets, the point of its via it drives toward.
};

// Components. Every entity has Identity and Position, Commands if it holds any, and Actions while
// its queue is not empty. Removed marks an entity a callback has deleted while the callback runs.
struct Identity {
    std::uint64_t spawn = 0;  // Spawn sequence in its world, from 0: the order scripts observe.
    Kind kind = Kind::object;
    std::uint32_t map_id = 0;  // The ID the map gives it, or the world for an object a script creates.
    std::string name;
    std::string prototype;
    // The class of mover terrains rate it as: its prototype's TerrainClass, which SetTerrain
    // changes. Looked up for persons and vehicles on maps with streets, areas or paths only, where
    // it decides something.
    std::optional<content::MoverClass> mover;
};
struct Position {
    Vec3 value{};
};
struct Commands {
    std::vector<std::string> names;
};
struct Actions {
    std::deque<Action> queue;  // The first is the current action once it has started.
};
// Deleted by a callback that has not returned. Its handle fails at once, and it has left the
// world's lists and passes, but its slot stays taken until the callback is kept, so that an undo
// brings it back under the same identifier and no object made meanwhile can take the slot.
struct Removed {};
// An object's body in the world's collision world: Jolt's identifier for it and its shape. Freed
// with the entity's slot, so a deleted object an undo brings back keeps its body.
struct Body {
    std::uint32_t id = 0;
    std::uint32_t shape = 0;
};
// Where a vehicle faces, on a map with a collision world: its placed model x axis seen from above,
// then the way it last tried to move.
struct Faces {
    Facing value{1, 0};
};
// A mover held behind another in its way since a time, or going through others, or both (advance
// states the rule).
struct Waiting {
    std::optional<Entity> behind;  // None when nothing holds it.
    std::int64_t since_ms = 0;
    std::vector<Entity> through;  // In the order it began to go through them.
};
// A vehicle's seats and who sits in them, each list in the order they got in. The session sets
// the seats from Specs/vehicles.xml for a vehicle it lists and otherwise from the prototype's
// NumPassengers and NumTransports; scripts change them (set).
struct Cabin {
    std::int32_t passenger_seats = 0, transport_seats = 0;
    bool set = false;  // Changed by a script, and so written in the capture.
    // The kind of entry and exit point it uses and its type, its prototype's TaskType.
    content::VehicleKind gate = content::VehicleKind::ground;
    std::int32_t type = 0;
    std::shared_ptr<const std::vector<Door>> doors;
    std::vector<Entity> passengers, transports;
};
// A person inside a vehicle, as a passenger or a transport: not on the map, standing where the
// vehicle stands, in no trigger, met by no mover, following no path.
struct Inside {
    Entity vehicle{};
    bool transport = false;
};
// A person or vehicle the player may select. The session gives it to squad members and squad
// vehicles at spawn; SetSelectable changes it.
struct Selectable {};

// A person's traits, as the map's traits dialog or its prototype gives them, and what it holds.
struct Traits {
    // The scripts' ROLE_ value: the map's per-object role, else the prototype's Role; -1 if
    // neither gives one.
    std::int32_t role = -1;
    Tool tool = Tool::none;
    // Injury, as the map's traits give it: an injured person loses drain life a second until it is
    // treated, which stops the loss for good, classifies it and gives it back gain a second up to
    // World::max_life. At no life it is dead, and stays injured. Created persons are uninjured.
    bool injured = false, dead = false, classified = false;
    // Arrested by an officer, who leads it until it is put into a vehicle, where it stays arrested.
    bool arrested = false;
    float life = 1000, health = 1000, drain = 0, gain = 0;
};
// An object's flags as the map's traits or its prototype's Flags give them (Flags in
// content::E4mObject). Only objects with some flag set have it.
// The bit of the map's object flags that is OF_BLOCKED (T08 item 3 (c)).
inline constexpr std::uint32_t blocked_flag = 0x80000000u;
struct Flags {
    std::uint32_t bits = 0;
};

// A person carrying another, as a paramedic team does on its stretcher, or leading one it has
// arrested; the other stands where it stands (hold states the rules).
struct Holding {
    Entity person{};
    bool arrested = false;
};
// The person carried or led, and by whom.
struct Held {
    Entity by{};
    bool arrested = false;
};
// A vehicle the map encloses a person in (OF_PERSON_ENCLOSED and the traits dialog's Enclosed
// Person). The person stays where the map places it until it is freed.
struct Enclosing {
    Entity person{};
};
// The bit of the map's object flags that is OF_PERSON_ENCLOSED (T08 item 3 (c)).
inline constexpr std::uint32_t enclosed_flag = 0x1;

// A person or vehicle following the path the map gives it, while its action queue is empty.
struct PathFollow {
    std::uint32_t path = 0;  // Into Navigation::paths.
    bool reverse = false;    // Making for the path's points in reverse order.
    std::uint32_t next = 0;  // The point it makes for.
};

// A trigger the map draws: an outline on the ground that reports the persons and vehicles
// entering it to the mission (check_triggers states the test).
struct Trigger {
    std::string name;
    std::vector<std::array<float, 2>> outline;  // x and y of each point, in the map's order.
    std::vector<Entity> inside;                 // In spawn order.
};

struct Timer {
    std::string name;
    std::int64_t due_ms = 0;
    std::int64_t period_ms = 0;  // The delay it was started with.
    bool repeat = false;
    std::uint64_t order = 0;  // Start order, which decides between timers due at the same time.
};

// An entity's components before a callback first changed it.
struct Saved {
    Identity identity;
    Position position;
    std::optional<Commands> commands;
    std::optional<Actions> actions;
    std::optional<Cabin> cabin;
    std::optional<Inside> inside;
    bool selectable = false;
    std::optional<Traits> traits;
    std::optional<Flags> flags;
    std::optional<Holding> holding;
    std::optional<Held> held;
};

// What a script callback changed, so that a callback that fails can be undone. Spawn, action and
// timer numbers and object IDs are not reused after an undo, so that each names one thing.
struct Journal {
    std::map<Entity, Saved> entities;
    std::vector<Timer> timers;
    std::vector<Entity> created, deleted;  // In the order made and deleted.
    // The areas' terrains before the callback first changed one.
    std::optional<std::shared_ptr<const std::vector<std::int32_t>>> terrains;
    // The selection and the money before the callback first changed them.
    std::optional<std::vector<Entity>> selection;
    std::optional<std::int64_t> money;
    std::size_t changes = 0;
};

// Route jobs asked for and applied, and what the applied ones cost, for measuring only: none of
// it reaches the trace or the capture.
struct RouteCounts {
    std::uint64_t asked = 0, discarded = 0, straight = 0, by_street = 0, over_ground = 0, failed = 0;
    std::chrono::nanoseconds street_total{}, street_worst{}, ground_total{}, ground_worst{};
};

// What ticks cost on a map with a collision world, the time spent in Jolt apart from the rest,
// for measuring only.
struct TickCosts {
    std::uint64_t ticks = 0;
    std::chrono::nanoseconds physics_total{}, physics_worst{}, rest_total{}, rest_worst{};
};

// The world of one loaded map. One World serves every load of a session: unloading empties it
// and keeps the registry, whose versions then make every identifier of the unloaded world
// invalid, also once the next world reuses its slots.
struct World {
    Registry registry;
    // Bumped by each load and unload. Work started under one generation is stale under another.
    std::uint64_t generation = 0;
    std::vector<Entity> spawned;  // Live entities in spawn order.
    // Live entities by lower-case name, each list in spawn order. Map names repeat.
    std::map<std::string, std::vector<Entity>> names;
    std::uint64_t next_spawn = 0;
    // The ID the next object a script creates gets. The session starts it after the map's largest.
    std::uint32_t next_id = 1;
    std::vector<Trigger> triggers;  // In the map's order.
    // What the player has selected, in the order selected (select states the rules).
    std::vector<Entity> selection;
    // The budget left to call units with; the session sets it from the specs.
    std::int64_t money = 0;
    // Where called vehicles enter the map and returning ones leave it, as the map stores them.
    std::vector<content::E4mEntryExit> gates;
    // Vehicles that reached their exit on a return to base this tick, in the order they reached
    // it; the session lets them leave the map.
    std::vector<Entity> leaving;
    // How long a called unit takes from the call to its entry point on a campaign mission, where
    // the manual has it travel from the base on the travel map. Chosen without evidence: the
    // baseline's mission 01 ambulance took 14.5 s from its pick to its stop at a road point, all
    // of the trip (probe 31). In freeplay the base lies in the city and it is 0.
    std::int64_t campaign_travel_ms = 5000;
    std::int64_t now_ms = 0;
    // The tick. The baseline gives the original's frame intervals, not its step; 50 ms is chosen
    // (probe 8).
    std::int64_t step_ms = 50;
    // Map units per second. Chosen without evidence; T08 replaces them with the original's movement.
    float person_speed = 100;
    float vehicle_speed = 400;
    // Map units per second for each unit of a path's stored speed, so that a person's usual 2
    // gives person_speed. The manual gives 1.7 to 2.0 for persons and 6 to 9 for cars without a
    // unit (chosen without evidence, probe 21).
    float path_speed_unit = 50;
    // What routes and path followers read. Null on a map without streets, areas or paths.
    std::shared_ptr<const Navigation> navigation;
    // The terrain rule each area is set to now, or -1. Replaced whole on a change, so that a route
    // job keeps the vector it was asked with.
    std::shared_ptr<const std::vector<std::int32_t>> terrains;
    // The bodies of objects with a physics shape and of persons and vehicles, on a map with
    // navigation, where movers go by routes and paths. Null otherwise.
    std::unique_ptr<Collision> collision;
    // How far, in map units along its way, a mover stops short of touching another mover in its
    // way: about 31 cm. Chosen without evidence (probe 27).
    double contact_gap = 20;
    // How long a mover waits behind one that stands, with no orders and no path, before it goes
    // through it. Chosen without evidence (probe 27).
    std::int64_t stand_ms = 5000;
    // How far out from a door, in map units, a person stands to get in or out: a person's radius
    // and the contact gap. Chosen without evidence (probe 30).
    float door_clearance = 40;
    // How near, in map units in x and y, a person must stand to a door it may use for its enter
    // action to seat it. Chosen without evidence (probe 30).
    float enter_reach = 100;
    // A person's full life and health: the traits dialog's default and every uninjured placed
    // person's value; the maps store no maximum (chosen, probe 33).
    float max_life = 1000;
    // How long an arrest takes before the officer leads the person away. Chosen without evidence
    // (probe 34).
    std::int64_t arrest_ms = 3000;
    // Whether triggers test a mover's shape rather than its origin (in_trigger). Kept across loads.
    bool trigger_shapes = false;
    RouteCounts routes;
    TickCosts ticks;
    std::vector<Timer> timers;
    std::uint32_t next_action = 1;
    std::uint64_t next_timer = 1;
    std::optional<Journal> journal;
    std::vector<std::string> trace;
    // Runs route jobs; the session sets it.
    jobs::Scheduler* jobs = nullptr;
    // Bumped whenever what routes are computed from changes. A route asked for under another
    // revision is discarded. Spawning or deleting an object bumps it, though the meshes keep the
    // obstacles the map placed (chosen without evidence, probe 24); so do a script setting an
    // area's terrain or an object's class.
    std::uint64_t topology = 0;
    // Computes a route from its query on a worker. Tests replace it to hold jobs back.
    std::function<Route(const RouteQuery&)> router = find_route;
    // Issues the command of an execute action as it starts; the session sets it.
    std::function<void(Entity owner, const Action& execute)> execute;
};

std::string lower(std::string_view text);

// Deletes every entity, timer and action, returns time and numbering to zero, and frees the
// components' storage. Bumps the generation. Routes not yet applied are discarded, each with a
// trace line, and their jobs cancelled without waiting for them. The trace is otherwise left as
// it is.
void clear(World& world);

Entity spawn(World& world, Identity identity, Vec3 position, std::vector<std::string> commands);
// Gives an entity a body of a shape in the world's collision world: kinematic for a person or
// vehicle, static otherwise, turned by rotation's rows; a vehicle faces its rotation's x axis.
void embody(World& world, Entity entity, std::uint32_t shape, const std::array<float, 9>& rotation);
// Deletes an entity with its actions, each traced as removed, and discards its route if one is
// asked for. Its handle fails from then on. Inside a callback its slot stays taken until the
// callback is kept (Removed). An occupant leaves its seat; a vehicle's occupants are deleted with
// it, passengers then transports, each in the order they got in, so a vehicle leaving the map at
// a path's end takes them along (chosen without evidence, probe 30).
void remove_object(World& world, Entity entity);
// Whether an entity is in the world: valid, and not deleted by the callback running.
bool alive(const World& world, Entity entity);

// "#1711 'worker01'", or "floor".
std::string label(const World& world, Entity entity);
std::string text(Vec3 position);
// Appends a trace line stamped with the simulated time.
void note(World& world, std::string_view line);

// Queues an action as mode says. Removing a started action aborts it where the object stands;
// inserting in front of one suspends it until it is first again.
void push(World& world, Entity entity, Insert mode, Action action);
// Starts the first action of each entity that has one waiting, in spawn order. A move asks for
// its route; a move to a vehicle's door first finds its target with door_point, nearest the
// mover, and a move of an occupant, or to a door of a vehicle deleted since, fails at once. An
// execute, delete_owner, enter, leave or turn ends as it starts, and the next action starts after
// it. An enter seats its person as a passenger unless seat_refusal refuses, the vehicle is moving,
// or the person stands farther than enter_reach from every door point of the vehicle, each traced.
// A leave puts out an occupant (unseat) and does nothing but trace for anyone else. A turn faces
// its object (Faces). The pass covers the entities alive when it begins; one deleted during it is
// skipped.
void settle(World& world);
// Applies the routes asked for at the last tick boundary, entities in spawn order, waiting for
// each job that has not finished. A route asked for before the topology changed is discarded with
// a trace line and asked for again, and that job is waited for here. A route over streets or the
// ground is traced; a move for which no route was found is traced and ends where the mover stands, and the
// next action starts. Returns how many route jobs failed; each is traced, and its move stays
// where it is.
std::size_t apply_routes(World& world);
// Moves and waits progress to the world's time, and those done finish and are removed; an
// object with no action follows its path, unless it is inside a vehicle. Entities in spawn order,
// each mover's body following it before the next entity's turn, an object that has a facing
// turning to the way it went, and a vehicle's occupants standing where it stands; an object
// reaching the open end of a path that deletes is deleted.
//
// Contact, on a map with a collision world, for a mover on a route over streets or ground or on a
// path (a straight move, as a helicopter's, goes through): its shape, a vehicle's turned to the way
// it goes, sweeps that way, as far as its step this tick plus contact_gap unless the step ends its
// move. The first person or vehicle it would touch, by distance and then spawn order, holds it
// contact_gap short of touching, measured along the sweep, and it waits there (Waiting), traced
// as "halt"; a mover it overlaps already is not in its way, nor is the vehicle whose door it
// makes for, which the walkable meshes leave out of its route. It goes through the one in its way,
// traced as "pass", until its step no longer leads into that one: when that one waits and
// following who waits for whom leads back to it, so that no
// movers wait on each other forever, if it is the first of that ring in spawn order; and when that
// one stands, with no orders and no path, and has held it for stand_ms, so that a parked car or a
// person standing in a lane holds traffic for a while and not for good. When nothing holds it and
// it goes through nothing, it goes on, traced as "go on". A mover that does not try to move in a
// tick stops waiting without a line. The movers that took their step this tick stand
// where they went, the others where they stood. Halting and going on follow the answer the
// installed missions' OnCheckMoveCollision gives unless a mission needs another,
// MCC_HALT_CONTINUE; the shapes, the sweep, the gap, the ring and the wait behind a standing mover
// are chosen without evidence (probe 27).
void advance(World& world);

// Vehicles, seats and doors. A person gets in as a passenger or a transport, each taking a seat of
// its kind. Getting in or out is traced; occupants keep the order they got in.
//
// Where a person stands to use a door of a kind: beside a door of the vehicle's prototype whose
// ActionType the kind names (2 the passenger door, 3 the rear door, 1 the equipment door, any for
// any), turned with the vehicle, door_clearance out from its side, or from its end for a door on
// the model's centre line; the one nearest near if given, else the first in the prototype's order.
// Without a door of the kind, any door; without any door, door_clearance beyond the vehicles'
// walking radius left of the vehicle's origin (all chosen without evidence, probe 30). Beside a
// person, whatever the kind: door_clearance from it toward near, or along x without near, as the
// scripts' TARGET_TREATMENT, TARGET_TOUCHPERSON and TARGET_FOLLOW name (chosen without evidence,
// probe 33).
Vec3 door_point(const World& world, Entity vehicle, DoorKind kind, std::optional<Vec3> near = {});
// Whether someone treats a person now: a heal of it has started.
bool treated(const World& world, Entity person);
// Whether a vehicle is on its way: a move of its has started, or it follows a path while idle.
bool moving(const World& world, Entity vehicle);
// Why a person cannot get into a vehicle now as a passenger or a transport, or nothing: it is not
// a person, is inside a vehicle already, the vehicle is no vehicle, or has no free seat of the kind.
std::string seat_refusal(const World& world, Entity person, Entity vehicle, bool transport);
// Seats a person, who must pass seat_refusal: it leaves every trigger at the next check, its body
// meets no mover, it stands where the vehicle stands, and how is traced.
void seat(World& world, Entity person, Entity vehicle, bool transport, std::string_view how);
// Puts an occupant out beside its vehicle's passenger door, or a transport its rear door, with
// door_point's first door of the kind.
void unseat(World& world, Entity person, std::string_view how);
// Gives a person a tool, none to put it away, traced with how.
void set_tool(World& world, Entity person, Tool tool, std::string_view how);
// Carrying and leading. A person holds at most one other, who stands where the holder stands
// from the tick the holder moves, has its actions removed, follows no path and fails any move of
// its own; holding is traced. Release puts the held person down where the holder stands, traced
// with why. A holder deleted releases its person; a held person deleted frees its holder; a
// holder getting into a vehicle by enter takes its person along as a transport (all chosen
// without evidence, probe 34).
void hold(World& world, Entity holder, Entity person, bool arrested, std::string_view how);
void release(World& world, Entity holder, std::string_view why);
// Whether a vehicle still encloses a person: its flags hold OF_PERSON_ENCLOSED and the person it
// encloses is alive.
bool encloses(const World& world, Entity vehicle);
// The vehicle that encloses a person, if one does. An enclosed person can be neither treated nor
// lifted until the shears free it (chosen without evidence, probe 32).
std::optional<Entity> enclosing(const World& world, Entity person);
// Sets a vehicle's passenger or transport seats, traced. Throws std::invalid_argument for fewer
// seats than persons seated or below 0.
void set_seats(World& world, Entity vehicle, bool transport, std::int32_t seats);
// The selection. Only a selectable person or vehicle outside any vehicle is selected, at the end
// of the selection; one that is deleted, gets into a vehicle or is made unselectable leaves it.
// Each change is traced; select_refusal says why an object cannot be selected, or nothing.
// Selecting a selected object leaves it where it is (all chosen without evidence, probe 31).
std::string select_refusal(const World& world, Entity entity);
void select(World& world, Entity entity, std::string_view how);
void deselect(World& world, Entity entity, std::string_view why);
void set_selectable(World& world, Entity entity, bool selectable);
// The entry or exit point for a vehicle of a kind and type, its prototype's TaskType: one
// numbered with the type, else one numbered 500, as every point is but the typed entries of the
// freeplay, multiplayer and campaign maps and a few exits of LA Mod's. Of several, an entry is
// the first in the map's order and an exit the nearest to near (chosen without evidence, probe
// 31). Null if the map has none.
const content::E4mEntryExit* gate(const World& world, bool exit, content::VehicleKind kind, std::int32_t type, Vec3 near = {});
// Sets the money, traced with the money before and why.
void set_money(World& world, std::int64_t money, std::string_view why);
// Puts an object at a point at once, its body and a vehicle's occupants with it, traced.
void place(World& world, Entity entity, Vec3 at);
// Removes an object's actions, each traced as removed, as the player cancelling its orders would.
void clear_actions(World& world, Entity entity);
// Gives an object a command it does not hold, or takes one away, names compared without case;
// either is traced, also when it changes nothing.
void assign_command(World& world, Entity entity, std::string_view command);
void remove_command(World& world, Entity entity, std::string_view command);

// Sets the terrain of an area (an index into the navigation's areas) or the class of an object,
// with a trace line. Either bumps the topology, so routes asked for before are asked for again.
void set_terrain(World& world, std::uint32_t area, std::int32_t terrain);
void set_mover(World& world, Entity entity, content::MoverClass mover);
// How an object placed at position starts along a path: making for the end of the segment of its
// line nearest it, in the stored direction, a backward path's reverse, or for a ping-pong vehicle
// whichever direction's lane passes nearer.
PathFollow join_path(const Navigation& navigation, std::uint32_t path, bool vehicle, Vec3 position);

// Whether a point lies inside a trigger's outline (inside() in navigation.hpp). z is not looked at.
bool inside(const Trigger& trigger, Vec3 point);
// Whether objects of a kind enter triggers: persons and vehicles, the kinds that move.
bool enters_triggers(Kind kind);
// Whether an object counts as inside a trigger. By default its origin is tested, as inside() does.
// With World::trigger_shapes, on a map with a collision world, its body's shape seen from above
// is: it is inside when that overlaps the outline, a cylinder by its circle and boxes by the hull
// of their corners turned to the vehicle's facing. Neither rule looks at z. Which the original
// uses is not known (probe 17); the origin is kept, and the shape is there to measure the
// difference.
bool in_trigger(const World& world, const Trigger& trigger, Entity entity);
// Sets which rule in_trigger follows and finds again who is inside each trigger, as a load does:
// nobody is reported entering or leaving.
void set_trigger_shapes(World& world, bool shapes);
// For each trigger in map order, then each person and vehicle in spawn order, compares where the
// object stands with where it stood at the last check; a person inside a vehicle is inside no
// trigger, so one that gets in leaves at the next check and one that gets out may enter (chosen
// without evidence, probe 30). One that has come inside is traced and
// passed to entered, which may run a callback; one that has gone out is traced. The pass covers
// the entities alive when it begins: one deleted during it is skipped, one spawned during it
// waits for the next check.
void check_triggers(World& world, const std::function<void(const std::string& trigger, Entity entity)>& entered);

// Starting a timer under a name that is running replaces it.
void start_timer(World& world, std::string_view name, float seconds, bool repeat);
void stop_timer(World& world, std::string_view name);
// The next timer due by now among those started before the timer numbered started_before,
// earliest first, then in start order. A repeating timer is due again one period later; a single
// one is removed. Timers started while others fire wait for the next step, so a callback that
// restarts its own timer cannot hold time still.
std::optional<Timer> fire_timer(World& world, std::uint64_t started_before);

// A callback's changes: begin records, commit keeps them and frees the slots of the entities it
// deleted, rollback restores the world as it was at begin and returns how many changes it undid:
// entities it deleted come back under their identifiers, entities it created are deleted, and
// queues and timers are as they were.
void begin(World& world);
void commit(World& world);
std::size_t rollback(World& world);
}
