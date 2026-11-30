#pragma once
#include "jobs/scheduler.hpp"
#include <entt/entity/registry.hpp>
#include <array>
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
// every change a script can observe. A move follows a route a job computes, a straight line at a
// fixed speed; routing and physics are T08's.
namespace game {
using Vec3 = std::array<float, 3>;

// What a route is computed from, copied when it is asked for, so that the job reads nothing the
// simulation goes on to change. T08 adds its road and obstacle data here.
struct RouteQuery {
    Vec3 from{}, to{};
};

// The path a move follows. The stand-in for T08's routing is the straight line, with the offset
// and length a move needs.
struct Route {
    Vec3 from{}, to{};
    std::array<double, 3> offset{};
    double length = 0;
};

Route straight_route(const RouteQuery& query);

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

struct Action {
    // execute and delete_owner end as they start: execute issues its command, which runs with the
    // commands of that tick boundary, and delete_owner deletes the object.
    enum class Type : std::uint8_t { move, wait, execute, delete_owner };
    std::uint32_t id = 0;  // In push order, from 1.
    Type type = Type::wait;
    Vec3 target{};                 // A move's destination.
    bool flag = false;             // A move's third argument or an execute's fifth, whose meanings are unknown.
    std::int64_t remaining_ms = 0;  // What a wait has left to run.
    // What an execute runs: the command, its target and childID.
    std::string command;
    Entity object{};
    std::string object_label;  // For the trace, should the target be deleted first.
    std::int32_t child = 0;
    bool started = false;
    std::int64_t started_ms = 0;
    Vec3 from{};  // Where a move started.
    // A started move's route, first as asked for, then as applied. A move without one stays.
    std::optional<RouteRequest> requested;
    std::shared_ptr<const Route> route;
};

// Components. Every entity has Identity and Position, Commands if it holds any, and Actions while
// its queue is not empty. Removed marks an entity a callback has deleted while the callback runs.
struct Identity {
    std::uint64_t spawn = 0;  // Spawn sequence in its world, from 0: the order scripts observe.
    Kind kind = Kind::object;
    std::uint32_t map_id = 0;  // The ID the map gives it, or the world for an object a script creates.
    std::string name;
    std::string prototype;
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
};

// What a script callback changed, so that a callback that fails can be undone. Spawn, action and
// timer numbers and object IDs are not reused after an undo, so that each names one thing.
struct Journal {
    std::map<Entity, Saved> entities;
    std::vector<Timer> timers;
    std::vector<Entity> created, deleted;  // In the order made and deleted.
    std::size_t changes = 0;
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
    std::int64_t now_ms = 0;
    // The tick. The baseline gives the original's frame intervals, not its step; 50 ms is chosen
    // (probe 8).
    std::int64_t step_ms = 50;
    // Map units per second. Chosen without evidence; T08 replaces them with the original's movement.
    float person_speed = 100;
    float vehicle_speed = 400;
    std::vector<Timer> timers;
    std::uint32_t next_action = 1;
    std::uint64_t next_timer = 1;
    std::optional<Journal> journal;
    std::vector<std::string> trace;
    // Runs route jobs; the session sets it.
    jobs::Scheduler* jobs = nullptr;
    // Bumped whenever what routes are computed from changes. A route asked for under another
    // revision is discarded. T08's road and obstacle data will be built from the objects, so
    // spawning or deleting one bumps it; T08 adds what else it reads, such as a blocked street.
    std::uint64_t topology = 0;
    // Computes a route from its query on a worker. Tests replace it to hold jobs back.
    std::function<Route(const RouteQuery&)> router = straight_route;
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
// Deletes an entity with its actions, each traced as removed, and discards its route if one is
// asked for. Its handle fails from then on. Inside a callback its slot stays taken until the
// callback is kept (Removed).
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
// its route. An execute or delete_owner ends as it starts, and the next action starts after it.
// The pass covers the entities alive when it begins; one deleted during it is skipped.
void settle(World& world);
// Applies the routes asked for at the last tick boundary, entities in spawn order, waiting for
// each job that has not finished. A route asked for before the topology changed is discarded with
// a trace line and asked for again, and that job is waited for here. Returns how many route jobs
// failed; each is traced, and its move stays where it is.
std::size_t apply_routes(World& world);
// Moves and waits progress to the world's time, and those done finish and are removed, entities
// in spawn order.
void advance(World& world);

// Whether a point lies inside a trigger's outline, seen from above: a ray from the point towards
// +x crosses the outline an odd number of times. An edge counts when one end lies above the
// point's y and the other does not, and the point lies strictly left of it, so of a point on the
// outline, one on a left or lower edge is inside and one on a right or upper edge is not. The
// last point joins the first. z is not looked at.
bool inside(const Trigger& trigger, Vec3 point);
// Whether objects of a kind enter triggers: persons and vehicles, the kinds that move.
bool enters_triggers(Kind kind);
// For each trigger in map order, then each person and vehicle in spawn order, compares where the
// object stands with where it stood at the last check. One that has come inside is traced and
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
