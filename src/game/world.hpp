#pragma once
#include "content/e4m.hpp"
#include "content/effect.hpp"
#include "content/fire.hpp"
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
#include <limits>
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
    // The target lies behind a vehicle, near enough for it to back up to it (back_up).
    bool behind = false;
    // The movers that stood when it was asked, which the way goes round, room from their sides
    // (person_room) where there is as much: the outline of each seen from above, and its z. For a
    // vehicle also the places others are on their way to, as long as there is a way round those. One
    // that yields does not count if there is no way round it: it steps aside, or a person goes
    // through it.
    struct Standing {
        std::vector<std::array<double, 2>> outline;
        float z = 0;
        bool comes = false, yields = false;
    };
    std::vector<Standing> standing;
    double room = 0;
    // The mover's own outline about its origin, facing x; whether it turns to the way it goes, as
    // all but a circle does; and the way it faces.
    std::vector<std::array<double, 2>> shape;
    bool turns = false;
    std::array<double, 2> facing{1, 0};
    // How far it brushes into the others where no way keeps clear of them (person_squeeze).
    double squeeze = 0;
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
    bool backing = false;    // Back to the first point, the vehicle facing away from it, at half speed.
    // The terrain each area was set to when the route was found; none for the straight line.
    std::shared_ptr<const std::vector<std::int32_t>> terrains;
    double onto = 0;  // From the start to the street it joins, straight.
    // No way keeps clear of those that stand: a person brushes past them (RouteQuery::squeeze), a
    // vehicle turns into them from beside them, and those of them that yield do not count.
    bool tight = false;
};

Route straight_route(const RouteQuery& query);
// Over the network the query names, with the legs to and from it over the mesh it names; over the
// mesh alone without a network or on a network with no streets, or where the way by the streets
// is longer than street_detour ways over the mesh (chosen), and where the target lies within
// street_reach of the start or the street to join beyond it; the straight line without either. In
// the third probe run cars near mission 01's streets drove 2,027 to 2,500 units over the ground,
// straight or round the houses, and 2,803 and 4,521 along the lane, and one that stood 7,000 units
// from any street stayed off them for 18,000 units; the number between is chosen. Then round the
// movers that stand in the way, or straight back.
inline constexpr double street_detour = 1.5, street_reach = 2650;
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
// beside an object, where a hydrant's TARGET_FREE_CONNECTOR and TARGET_FIREHOSE_HOOKUP put the
// mover; or where a person stands to spray a burning object (TARGET_EXTINGUISH_PERSON,
// TARGET_EXTINGUISH and TARGET_ENGINE_EXTINGUISH) and the flame it sprays at (TARGET_FLAME_EFFECT,
// TARGET_ENGINE). TARGET_FREE_CONNECTOR on a vehicle puts the mover beside one of its hose
// connectors. The last four are how near a person or object a mover goes to treat it
// (TARGET_TREATMENT), touch it (TARGET_TOUCHPERSON, TARGET_FOLLOW), lift it (TARGET_LOADUP) and
// pull it (TARGET_OBJECTSURFACE).
enum class DoorKind : std::uint8_t { any, passenger, rear, equipment, beside, extinguish, flame, connector, treat, touch, load_up, surface };

// What a person holds: the eight items an object's flags say it holds, bits 16 to 23 in this
// order, as the unit files' equipment lists match them (T08 item 3 (c)); and the pistol and rifle
// the map gives persons (person_tool); and the dummy rifle, Data's prototype
// Objects/Equipment/dummyrifle beside rifle, which mission d01 gives its gunners by SetEquipment.
enum class Tool : std::uint8_t { none, extinguisher, shears, chainsaw, hose, jump_pad, road_block, flash_grenade, axe, pistol, rifle, dummy_rifle };
// The bit of an object's flags that says it holds a tool; none for a tool no object gives.
constexpr std::uint32_t holds(Tool tool) {
    return tool >= Tool::extinguisher && tool <= Tool::axe ? std::uint32_t{0x10000} << (static_cast<int>(tool) - 1) : 0;
}
// Each tool's name in traces, in the order of Tool.
inline constexpr const char* tool_names[]{"nothing", "fire extinguisher", "shears", "chain saw", "fire hose", "jump pad", "road block", "flash grenade", "axe", "pistol", "rifle", "dummy rifle"};
// The tool a person record's equipment bits give, the traits dialog's Equipment: 0x40 the pistol,
// which mission 20 reads from its marauders at load with GetEquipment, and 0x80 the rifle, which
// the map gives snipers, terrorists, soldiers and the tutorial's sharpshooter (chosen, probe 32).
// No other bit is established, and a person holding one holds nothing here.
constexpr Tool person_tool(std::uint32_t bits) { return bits == 0x40 ? Tool::pistol : bits == 0x80 ? Tool::rifle : Tool::none; }

// A door of a vehicle's prototype in the vehicle's model: its Door element's ActionType, where the
// middle of its leaf is, and the way out of it, which one without a rotation has none of.
struct Door {
    std::int32_t action = 0;
    Vec3 position{};
    std::optional<Facing> out;
};

struct Action {
    // execute, delete_owner, turn, unequip and load end as they start: execute runs its command's
    // PushActions and ends when that returns; delete_owner deletes the object; turn turns it to
    // face an object; unequip puts the tool away and load puts the person held into a vehicle.
    // enter seats its owner in a vehicle, leave puts it out of one, lift picks up a person, equip
    // takes a tool from a vehicle or object and pull takes hold of an object: each takes the time
    // lengths gives and does its work at the point of it given there, or ends at once if it
    // is refused. heal treats a person until its owner is ordered away, or one its owner began by
    // itself (flag) until the person has its full life; arrest takes lengths::arrest, then the officer leads
    // the person; use runs the time its command gives, then the tool takes effect. extinguish and cool spray
    // the person's water on an object's fire objects at each tick's fire step (spray states when
    // they end).
    //
    // show_hide, put_in_base, pick_up, drop and unload end as they start too: show_hide shows or
    // hides its owner by flag; put_in_base sends its owner off the map at the next boundary, as a
    // vehicle that reached its exit leaves; pick_up holds a person as lift does, or for a vehicle
    // seats it as a transport; drop and unload put down the person carried.
    // check_connector ends as it starts too: when its vehicle has no free hose connector, the
    // owner's actions after it are removed.
    // stop_pull lets go of the object a pull took hold of, and ends as it starts.
    // use_path follows a path from the point of it the object makes for, as a placed follower
    // does, up to its open end, which the mission then hears of (path_events); on a loop or
    // ping-pong path it runs until it is removed. The mission is told that it starts and ends in
    // the tick it starts, as on the original, where moves to the path's points follow it. nop never
    // ends: it holds its owner, and so its path, until another action replaces or removes it.
    // interrupt_anim plays an animation once and ends after its length (remaining_ms); switch_anim
    // ends as it starts, as on the original.
    // turn faces its object or point as it starts, or at the end of its remaining_ms.
    // shoot fires at its object until it cannot (gangster.hpp states the rules); aim, end_aim and
    // draw end as they start: aim and end_aim start and end a rifleman's aiming, and draw draws a
    // pistol, or with flag unset puts it away.
    // move_to_point goes in a straight line to where its object, a frame, stood when it was pushed,
    // from the tick it starts. Its speed goes from the one its owner has (OwnSpeed) to its own
    // (path_speed), in map units a tick: evenly over the way, or given a time (remaining_ms)
    // evenly over that, at the end of which it stops wherever it is. As in the third probe run.
    // appear raises its owner from under the ground at path_speed map units a second, from the tick
    // it starts until it stands on the ground, as there.
    // press works an object for remaining_ms, which the mission may change as it hears of the start;
    // enter_house and leave_house go straight to target, on the other side of the house's door, and
    // the owner is in the house or out of it from then on; scout looks into a house for
    // remaining_ms, its ceiling off from the start: the tutorial sees it off before it hears that
    // the scout is done, and waits for ever if it does not; throw_tool throws what the owner holds at target.
    enum class Type : std::uint8_t { move, wait, execute, delete_owner, enter, leave, turn, equip, unequip, heal, lift, load, arrest, use, extinguish, cool, show_hide, put_in_base, pick_up, drop, unload, check_connector, pull, stop_pull, use_path, nop, interrupt_anim, shoot, aim, end_aim, draw, move_to_point, switch_anim, fight, throw_stone, appear, press, enter_house, leave_house, scout, throw_tool };
    static constexpr Type last_type = Type::throw_tool;
    std::uint32_t id = 0;  // In push order, from 1.
    Type type = Type::wait;
    Vec3 target{};                 // A move's destination, or the point a move_to_point makes for.
    // A move's third argument or an execute's fifth, whose meanings are unknown; or that a heal's
    // owner began it by itself.
    bool flag = false;
    std::int64_t remaining_ms = 0;  // What a wait has left to run. The time given a move_to_point.
    // What an execute runs: the command, its target and childID. Also the object an enter, leave,
    // turn or a move to a door names. An interrupt_anim's or switch_anim's
    // animation.
    std::string command;
    Entity object{};
    std::string object_label;  // For the trace, should the target be deleted first.
    std::int32_t child = 0;
    // A move to a vehicle's door: which door. Its target is found when it starts.
    std::optional<DoorKind> door;
    // What an equip takes.
    Tool tool = Tool::none;
    // The water an extinguish or cool action puts on its object a second: PushActionExtinguish's
    // energy, or for a cool the energy the person's tool extinguishes with.
    float energy = 0;
    // A turn toward target, a point, rather than toward object (PushActionTurnTo with a Vector).
    bool to_point = false;
    // A move in a straight line whatever the map has, as a called vehicle drives in from its entry.
    bool straight = false;
    // A return to base: a move to the vehicle's exit point, found when it starts, after which the
    // vehicle leaves the map.
    bool home = false;
    // The speed a move_to_point started with, in map units a tick. A started move's speed at its
    // best, in map units a second, and how many ticks it has moved:
    // a vehicle gathers speed over them (accelerate_ms), again from rest once it was held.
    float speed = 0;
    std::uint32_t pace = 0;
    // An enter, leave, lift, equip or pull that has done its work and runs to its end.
    bool applied = false;
    // Pushed with ACTION_REPLACEFIRST in place of a running action: its start is not traced, as
    // the original calls no OnPreAction for it.
    bool quiet = false;
    bool started = false;
    std::int64_t started_ms = 0;
    Vec3 from{};  // Where a move started.
    // A started move's route, first as asked for, then as applied. A move without one stays.
    std::optional<RouteRequest> requested;
    std::shared_ptr<const Route> route;
    std::uint32_t next = 0;  // On a route over streets, the point of its via it drives toward.
    // A use_path's path (Navigation::paths), the speed it was given in the path's units, 0 for the
    // path's own, and once started where along it the object is. A move_to_point's speed. The speed
    // of a move that goes round something on a path (go_round), in the path's units.
    std::uint32_t path = 0;
    float path_speed = 0;
    std::uint32_t path_next = 0;
    bool path_reverse = false;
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
    bool placed = false;  // By the map, not by a script.
};
struct Position {
    Vec3 value{};
};
struct Commands {
    std::vector<std::string> names;
    // Those a script disabled (EnableCommand), lower case.
    std::vector<std::string> disabled;
};
struct Actions {
    std::deque<Action> queue;  // The first is the current action once it has started.
};
// Deleted by a callback that has not returned. Its handle fails at once, and it has left the
// world's lists and passes, but its slot stays taken until the callback or load is done, so that
// undoing a load that fails brings it back under the same identifier and no object made meanwhile
// can take the slot.
struct Removed {};
// An object's body in the world's collision world: Jolt's identifier for it and its shape. Freed
// with the entity's slot, so a deleted object that comes back keeps its body.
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
    std::int64_t since_ms = 0, asked_ms = 0;  // Since when, and when the mission was last asked.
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
    // Where hoses join it, its prototype's children named connector0 to connector3 on the GTF, and
    // the person whose hose is joined to each, empty until one is (connect_hose).
    std::shared_ptr<const std::vector<Door>> connectors;
    std::vector<std::optional<Entity>> hoses;
    // The traits dialog's energy and its maximum, as the map stores them: 5,000 and 5,000 on all
    // but three placed vehicles, which a created vehicle takes, as on the original. Heat does not
    // lower it; a vehicle that heat destroys has 0 (chosen without evidence, probe 35).
    float energy = 5000, max_energy = 5000;
    bool destroyed = false;
    // Smoking, as a script set it (Vehicle::SetSmoking), with the smoke level duration it gave. The
    // smoke rises through ten levels of smoke_level_s each, and then it explodes: in the third
    // probe run a car at 1 s a level exploded after 200 ticks and one at 100 s not within two
    // minutes. A duration of 0, as nothing has set one, never ends (chosen without evidence).
    bool smoking = false;
    float smoke_level_s = 0, smoke_level = 0;
    // Persons it carries as its squad, outside its seats, in the order added (Vehicle::AddSquad),
    // as the tutorial loads the transport aid with its crew. They are inside it as occupants are;
    // taking one in needs no door, distance or free seat (chosen without evidence, probe 50).
    std::vector<Entity> squad;
    // The VT_ value a script gave it (Vehicle::SetVehicleRole), which GetVehicleType answers in
    // place of its prototype's TaskType. Nothing else reads it.
    std::optional<std::int32_t> role;
    // Its speed at its best in map units a second, 0 for World::vehicle_speed. On the original one
    // called reached its unit file's speed in km/h as metres a second and units a tick, the RTW
    // 33.3 for 120; one a script created went by its weight, 1,482,000 over the masses of its
    // prototype's geoms, and no faster than 750.
    float top_speed = 0;
};
// A person inside a vehicle, as a passenger or a transport, or carried as its squad: not on the
// map, standing where the vehicle stands, in no trigger, met by no mover, following no path.
struct Inside {
    Entity vehicle{};
    bool transport = false;
    bool squad = false;
};
// A person or vehicle the player may select. The session gives it to squad members and squad
// vehicles at spawn; SetSelectable changes it.
struct Selectable {};
// An object a script has hidden (Hide, PushActionShowHide). Nothing else follows from it: triggers
// report a hidden person and vehicle, as on the original.
struct Hidden {};
// An object a script has highlighted (SetHighlighted), which the original draws outlined. Kept so
// that a change is traced once, not on every call.
struct Highlighted {};
// The animation the map or a script gave a person (set_animation), which it plays while it stands.
struct Animated {
    std::string name;
};
// An object a script took off the ground (SetPlacementNone): UpdatePlacement leaves it where it
// is. Nothing else here puts objects on the ground (chosen without evidence, probe 53).
struct Unplaced {};
// An object whose physics a script has switched on (rigid.hpp states the rules): whether a script
// has frozen it since, and the rotation, a quaternion (x, y, z, w), and rest its body had after
// the last step.
struct Falling {
    bool frozen = false;
    std::array<float, 4> rotation{0, 0, 0, 1};
    bool resting = false;
};
// What scripts set for an entity's body (rigid.hpp states the rules), which Jolt takes at the next
// step: the friction it has instead of its prototype's, whether it throws back what falls on it
// (SetCollisionResponseByForces, 0 for not), and what it meets.
struct BodySettings {
    std::optional<float> friction;
    float response = 0;
    CollisionMode mode = CollisionMode::all;
};

// What injured a person, as its scream tells: a shot, an armed person's or a script's
// INJUREREASON_SHOT; a freeplay casualty collapsing; or anything else.
enum class Injury : std::uint8_t { other, shot, collapse };
// A person's traits, as the map's traits dialog or its prototype gives them, and what it holds.
struct Traits {
    // The scripts' ROLE_ value: the map's per-object role, else the prototype's Role; -1 if
    // neither gives one.
    std::int32_t role = -1;
    Tool tool = Tool::none;
    // Whether it runs where others walk (run_speed).
    bool runs = false;
    // Injury, as the map's traits give it: an injured person loses drain life a second, treated or
    // not, and one treated gains gain a second up to World::max_life (treat). Below no life it
    // loses half as much, and dies at death_life; carried, it dies below no life. It stays
    // injured. All as on the original. Created persons are uninjured.
    bool injured = false, dead = false, classified = false;
    // What injured it, kept for its scream (Session's listen) and not in the capture.
    Injury injury = Injury::other;
    // Treated to full life by a doctor who began by itself, whom no other looks for again.
    bool stabilised = false;
    // When it last had an action, for a doctor who begins by itself, and how far it looks, unless
    // idle_doctor_reach (SetAutoHealDistance).
    std::int64_t busy_ms = 0;
    std::optional<float> heal_reach;
    // Arrested by an officer, who leads it until it is put into a vehicle, where it stays arrested.
    bool arrested = false;
    float life = 1000, health = 1000, drain = 0, gain = 0;
    // The resistance a script gave it to each injury reason (SetResistance), by the scripts'
    // INJUREREASON_ value; resistance_set marks the reasons given one. Only the shots' is read.
    std::array<float, 8> resistance{};
    std::uint8_t resistance_set = 0;
    // The ID of the house the person entered (enter_house) or a script put it in
    // (Person::SetEnteredHouseID), -1 for none.
    std::int32_t house = -1;
    // How many PushIgnoreEnergy calls PopIgnoreEnergy has not undone. Nothing reads it: shots and
    // the scripts' Hurt and Injure harm the person all the same (chosen without evidence, probe
    // 53), and heat harms no one (fire_step).
    std::uint32_t ignore_energy = 0;
};
// The scripts' INJUREREASON_ names, by their values on the original (inventory section 8).
// Nothing ties them to the map's injury reason (T08 item 4).
inline constexpr const char* injure_reasons[]{"INJUREREASON_UNKNOWN", "INJUREREASON_FIRE", "INJUREREASON_SHOT", "INJUREREASON_ENERGY",
                                              "INJUREREASON_DROWN", "INJUREREASON_CONTAM_ATOM", "INJUREREASON_CONTAM_CHEM", "INJUREREASON_CONTAM_BIO"};
inline constexpr std::int32_t injure_fire = 1;
inline constexpr std::int32_t injure_shot = 2;
// How a person shoots and reacts to armed persons (gangster.hpp states the rules): the traits
// dialog's gangster box, as the map's gangster block holds it, or its defaults for any other
// person, changed by scripts. Ranges are in the scripts' unit of 50 map units (range_unit).
// Persons without one have the defaults.
struct Armed {
    float reaction_range = 15, shoot_range = 18, spread = 45, shoot_power = 200, sight_angle = 120, civils_flee_range = 30;
    std::int32_t shoot_frequency_ms = 1000;
    // The BEHAVIOUR_ value a script set or the map's gangster box gives, an index into
    // behaviour_names; -1 for none (behaviour_of).
    std::int32_t behaviour = -1;
    bool never_resort = false, shoot_at_psychologist = false;
    // Who it attacks first (SetPrimaryTarget), when that is a person.
    std::optional<Entity> primary;
    bool aiming = false;
    // Resorting until then, -1 for not (resort states the rules).
    std::int64_t resort_until_ms = -1;
};
// An object's flags as the map's traits or its prototype's Flags give them (Flags in
// content::E4mObject). Only objects with some flag set have it.
// The bit of the map's object flags that is OF_BLOCKED (T08 item 3 (c)).
inline constexpr std::uint32_t blocked_flag = 0x80000000u;
struct Flags {
    std::uint32_t bits = 0;
    // Made not to obey the player (GameObject::SetCommandable). Nothing reads it (probe 46).
    bool uncommandable = false;
};

// A person carrying another, as a paramedic team does on its stretcher, or leading one it has
// arrested (hold states the rules).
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
// An object the map has lying on a person, the debris object's BlockedTarget (T08 item 3 (c)): m01's
// Plank on Injured. Pulling it away frees the person (pull).
struct Blocking {
    Entity person{};
};
// A person dragging an object it took hold of with a pull action, and the object dragged.
struct Pulling {
    Entity object{};
    float length = 0;  // How far apart they were when it took hold.
};
struct Pulled {
    Entity by{};
};
// The path a person flees along once it is set fleeing (SetEscapePath, set_fleeing).
struct EscapePath {
    std::uint32_t path = 0;  // Into Navigation::paths.
    bool fleeing = false;
};

// A point that burns: a prototype's fire child placed with its object, or a fire object the map
// places alone (World::loose_fires). fire_step states the rules; T08 item 4 in plan/TASKS.md gives
// the evidence for each.
struct FireObject {
    std::int32_t id = 0;         // The fire child's ID, or the map record's.
    std::int32_t material = -1;  // Into World::materials; -1 for none, which never burns.
    // From the object's position, turned as the map placed it; a loose fire's own position.
    Vec3 offset{};
    float inner = 0, outer = 0;  // The radius of its hottest core and the one its heat reaches.
    float energy = 0;            // Heat received and kept, toward the material's combustion.
    float temperature = 0;       // While it burns: rising to the material's maximum.
    double fuel = 1;             // What is left to burn, from 1 to 0 (FireObject::GetEnergy).
    bool burning = false;
    bool out = false;  // Burnt out or exploded: it does not burn again until Restart.
    // Switched on, as FireObject::SetActive leaves it: one switched off neither gathers heat nor
    // burns, and one that burned when it was switched off burns again once on (set_fire_active).
    bool active = true;
    bool resumes = false;
    bool inhouse = false;  // The fire child's Inhouse Fire: a fire inside a house.
};
// An object's fire objects, in its prototype's order, and whether it burned at the last fire step,
// which the mission's OnStartBurning and OnStopBurning hear of, and whether it was fully burnt
// then, which OnObjectFullburned hears of. facing is where the object faced when its fire objects
// were placed, its model x axis seen from above: a vehicle that turns since turns them with it
// (fire_place).
struct Fire {
    std::vector<FireObject> objects;
    bool reported = false;
    bool fullburned = false;
    Facing facing{1, 0};
};
// A fire object as a script names it: one of an object's, by its index in Fire::objects, or one
// of the map's own, by its index in World::loose_fires.
struct FireRef {
    Entity entity{};
    std::uint32_t index = 0;
    bool loose = false;
    bool operator==(const FireRef&) const = default;
};
// What a vehicle feels of heat at its origin, by its prototype's Material: it gathers energy
// toward its combustion.
struct Heat {
    std::int32_t material = -1;
    float energy = 0;
};
// A hose joining a person to a hydrant: both hold it, with the same number, which GetFirehoseID
// gives both (Data's RemoveFirehose compares them).
struct Hose {
    std::uint32_t id = 0;
    Entity other{};
};

// A person or vehicle following the path the map gives it, while its action queue is empty.
struct PathFollow {
    std::uint32_t path = 0;  // Into Navigation::paths.
    bool reverse = false;    // Making for the path's points in reverse order.
    std::uint32_t next = 0;  // The point it makes for.
    float speed = 0;         // In the path's units as SetSpeed gave it; 0 for the path's own.
    // The waiting point it last stopped at or passed, by index, while it is still within it.
    std::int32_t within = -1;
    // Where it last looked for a way round something, and how often it has there (go_round).
    Vec3 tried{};
    std::uint32_t tries = 0;
};

// A train's waggons (Vehicle::AddTrainWaggon, trains.cpp), in the order coupled, each drawn after
// the car ahead of it at the distance it stood from it when coupled; and the waggon's side of it.
struct Waggon {
    Entity entity{};
    float gap = 0;
    // It faced away from the car ahead when coupled, as m05's rear power car does.
    bool reversed = false;
};
struct Train {
    std::vector<Waggon> waggons;
};
struct Coupled {
    Entity train{};
};

// A particle effect a script started or stopped (GameObject::StartParticleEffect and
// StopParticleEffect): since when it runs, less the time it stood stopped, and when it was
// stopped, -1 while it runs. An effect object without it runs since the map loaded (effect_end
// states when one has ended).
struct Emission {
    std::int64_t started_ms = 0;
    std::int64_t stopped_ms = -1;
};

// The doors of an open house a script opened (OpenHouse::OpenDoor), by the door child's ID in its
// prototype, and whether its ceiling is off, after a scout looked in or by a script
// (OpenHouse::ShowCeiling). Doors start closed (chosen without evidence, probe 50).
struct OpenDoors {
    std::vector<std::int32_t> open;
    bool ceiling = false;
};

// The number a script keeps on an object (GameObject::SetUserData), which GetUserData answers.
// Only objects given one have it.
struct UserData {
    std::int32_t value = 0;
};

// The speed an object starts a move to a frame with, in map units a tick: what a script gave it
// (SetSpeed), and the speed its last one ended with (both chosen: missions 8 and 14 set 1 and then
// push moves of 2, 4, 8, 10 and 14). Without one a vehicle starts with 15 and anything else with
// 10, as a created car and a created barrel on the original.
struct OwnSpeed {
    float value = 0;
};

// The lights a script or the player switched on (GameObject::EnableBlueLights and
// EnableSpecialLights, and the ToggleBL key): a prototype's lights of type blue and special show
// while they are on. Only objects with one on have it; the map's own light switches are not read.
struct Lights {
    bool blue = false, special = false;
};

// A trigger the map draws: an outline on the ground that reports the persons and vehicles
// inside it to the mission, each tick (check_triggers states the test).
struct Trigger {
    std::string name;
    std::vector<std::array<float, 2>> outline;  // x and y of each point, in the map's order.
    std::vector<Entity> inside;                 // In spawn order.
    // Which movers it reports, the map's kinds (reports states the rule), and the name By name
    // selects.
    std::uint32_t kinds = 0;
    std::string target;
    // The heights between which it applies: as a virtual object, from 100 units below its
    // outline's lowest point to its highest point plus its height (chosen, probe 17). Of the 852
    // persons and vehicles Data's maps place inside a trigger's outline in x and y, 524 stand up
    // to 100 units below its lowest point, none farther, and 10 above the top, on roofs.
    float bottom = -std::numeric_limits<float>::infinity(), top = std::numeric_limits<float>::infinity();
    // Switched on, as Game::DeactivateTrigger and ActivateTrigger leave it: one switched off keeps
    // who is inside but reports no one to the mission.
    bool active = true;
};
// The kind bits of a trigger, the dialog's boxes in order.
inline constexpr std::uint32_t trigger_objects = 1, trigger_vehicles = 2, trigger_persons = 4, trigger_by_name = 8, trigger_person_squads = 16, trigger_vehicle_squads = 32;
// The radius of the circle a trigger tests a person by (in_trigger). The original reported a
// firefighter walking into m01's move_plank with his origin 31.4 units outside its edge and not
// at 38.0, and walking out still at 32.6 and not at 38.8 (inventory section 8, first probe run).
// The middle of that bracket is chosen, for every person.
inline constexpr float trigger_person_radius = 35;

// What the mission's OnPreAction, OnPostAction and OnAbortAction hear of an action, kept until the
// session delivers it (session.cpp states when): its start, its end, or its removal once started.
// The action is as it was then, with the map ID of the object it names, which may be deleted by the
// time the mission hears of it. A world records them only while tell_actions is set.
struct ActionEvent {
    enum class What : std::uint8_t { started, finished, aborted };
    Entity owner{};
    What what = What::started;
    Action action;
    std::uint32_t object_id = 0;  // 0 if the action names no object or it was gone.
};

// A mission's objective, as Mission::AddObjective names it with the texts the HUD shows for it.
struct Objective {
    std::string name, text, done_text;
    bool accomplished = false;
    bool added = true;  // Not yet, for one a script has only set accomplished or not.
};

// A view of the map, as the map's camera records give it (content::E4mCamera): where the eye is,
// the heading it looks along in degrees, 0 along x and 90 along y, how far below the horizon it
// looks in degrees, and its roll.
struct View {
    Vec3 eye{};
    float yaw = 0, pitch = 0, roll = 0;
    bool operator==(const View&) const = default;
};

// The camera that scripts read and move (Camera::) and the player's view moves
// (Session::set_camera), with the black bars and the player's freedom to move it.
struct SceneCamera {
    View view;  // Where it is while no transition runs.
    // A transition a script started, from `from` at start_ms to `to` at end_ms, eased at an end
    // given as smooth; none runs while end_ms is -1. Its end calls the mission's
    // OnCameraTransitionFinished.
    View from, to;
    std::int64_t start_ms = 0, end_ms = -1;
    bool start_smooth = false, stop_smooth = true;
    // Where the camera was when the cutscene running started, for EndCutScene to go back to.
    View before_cutscene;
    // The black bars at the top and bottom of the view: hidden, shown, or closed into a black
    // screen that holds for black_s once closed. Each change runs over bars_s from bars_ms.
    enum class Bars : std::uint8_t { hidden, shown, closed };
    Bars bars = Bars::hidden;
    std::int64_t bars_ms = 0;
    float bars_s = 0, black_s = 0;
    // What the player may do to the view (Camera::Enable... and Disable...), and whether the jump
    // to the entry point is allowed while it may not move.
    bool moves = true, zooms = true, rotates = true, entry_point = false;
    bool operator==(const SceneCamera&) const = default;
};

// Where the camera is at a time: along its transition, or at its view.
View camera_at(const SceneCamera& camera, double ms);

// A place on the map where a person on a path stops as it comes within size of it, or sets out from
// there, by its probability, unless another person is staying there. It turns to face way and stays for the
// duration and at most the variance longer, then goes on. All as in the third probe run, where
// animals did not stop, nor civilians at a point of type 5, the maps' gangster points; that
// gangsters stop at those alone is chosen without evidence, and nobody stops at a point of any
// other type.
struct WaitingPoint {
    std::string name;
    Vec3 at{};
    Vec3 way{};
    float size = 0;
    std::uint32_t type = 0;  // As the map stores it (content::E4mWaitingPoint).
    bool active = true;
    float probability = 0;
    float duration_s = 0, variance_s = 0;
    std::int64_t taken_until_ms = 0;
};

// What scripts and the run set that belongs to the level rather than to an object.
struct Level {
    std::vector<Objective> objectives;  // In the order added.
    // Whether a cutscene runs (Mission::StartCutScene and EndCutScene).
    bool cutscene = false;
    SceneCamera camera;
    // The rain's intensity and whether it shows (Weather). No map is read for its weather, so it
    // starts at what mission 01's map gave on the original, and nothing draws it.
    float rain = 0.199f;
    bool rain_visible = true;
    // Game::EnableUpdateMissionOnPause. A paused session runs nothing here, so nothing reads it yet.
    bool update_on_pause = false;
    // Fog, storm, snow and lightning flashes, as rain, in that order: an intensity and whether it
    // shows.
    std::array<float, 4> weather{};
    std::array<bool, 4> weather_hidden{};
    // The time of day, in seconds after midnight, at the simulated time day_set_ms, and the game
    // seconds that pass in one simulated second. The map gives the time of day it starts at, where
    // the clock stands until a script sets its speed, as on the original; freeplay's runs from the
    // start (freeplay_time_speed).
    double day_s = 0;
    std::int64_t day_set_ms = 0;
    float time_speed = 0;
    // What scripts set counters to and added to them (Mission::SetCounter and IncCounter), by
    // lower-case name.
    std::map<std::string, std::int32_t> counters;
    // The simulated time a countdown a script started ends at (Mission::StartCountDown), -1 with
    // none running. Its end calls the mission's OnCountDownEnded.
    std::int64_t countdown_end_ms = -1;
    // The state of the scripts' Math::rand, and of the draws for persons on paths, which are apart
    // so that what scripts draw does not depend on who walks where.
    std::uint32_t rand_state = 1;
    std::uint32_t path_rand_state = 1;
    std::vector<WaitingPoint> waiting_points;
    // Paths whose Delete at end a script changed (Path::SetOnFinishDeleteObject), by index.
    std::map<std::uint32_t, bool> path_deletes;
    // Persons injured and dead since the map loaded, by the scripts' ROLE_ value, 0 for a person
    // with none: what the mission conditions' deaths and injuries counters count (count_harm).
    std::array<std::uint32_t, 6> injuries{}, deaths{};
    // The minimap's picture a script gave, without the .dds (ScriptInterface::SetRadarTexture);
    // empty for the one beside the map.
    std::string minimap;
};

struct Timer {
    std::string name;
    std::int64_t due_ms = 0;
    std::int64_t period_ms = 0;  // The delay it was started with.
    bool repeat = false;
    std::uint64_t order = 0;  // Start order: one started while timers fire waits a step (fire_timer).
    std::int64_t held_ms = -1;  // What was left of it when a cutscene stopped it, -1 while it runs.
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
    bool hidden = false;
    std::optional<Faces> faces;
    std::optional<Traits> traits;
    std::optional<Armed> armed;
    std::optional<Flags> flags;
    std::optional<Holding> holding;
    std::optional<Held> held;
    std::optional<Fire> fire;
    std::optional<Heat> heat;
    std::optional<Hose> hose;
    bool highlighted = false;
    bool unplaced = false;
    std::optional<Blocking> blocking;
    std::optional<Pulling> pulling;
    std::optional<Pulled> pulled;
    std::optional<EscapePath> escape;
    std::optional<PathFollow> path;
    std::optional<Falling> falling;
    std::optional<BodySettings> body_settings;
    std::optional<Train> train;
    std::optional<Coupled> coupled;
    std::optional<Emission> emission;
    std::optional<OpenDoors> doors;
    std::optional<UserData> user_data;
    std::optional<OwnSpeed> own_speed;
    std::optional<Lights> lights;
    std::optional<Animated> animated;
};

// What a script callback or a file's load changed, so that a load that fails can be undone; a
// callback that fails keeps what it did, as on the original. Spawn, action and timer numbers and
// object IDs are not reused after an undo, so that each names one thing.
struct Journal {
    std::map<Entity, Saved> entities;
    std::vector<Timer> timers;
    std::vector<Entity> created, deleted;  // In the order made and deleted.
    // The areas' terrains before the callback first changed one.
    std::optional<std::shared_ptr<const std::vector<std::int32_t>>> terrains;
    // The selection and the money before the callback first changed them.
    std::optional<std::vector<Entity>> selection;
    std::optional<std::int64_t> money;
    // The map's own fire objects before the callback first changed one.
    std::optional<std::vector<std::pair<std::string, FireObject>>> loose_fires;
    // Whether objects could be selected before the callback first changed it.
    std::optional<bool> objects_selectable;
    // Whether each trigger was switched on before the callback first switched one.
    std::optional<std::vector<bool>> triggers_active;
    // The level before the callback first changed it, and how many action events there were.
    std::optional<Level> level;
    std::size_t action_events = 0;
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

// What fire steps cost, for measuring only: steps that ran, steps skipped as idle, and the most
// fire objects burning at once.
struct FireCosts {
    std::uint64_t steps = 0, idle = 0;
    std::chrono::nanoseconds total{}, worst{};
    std::size_t most_burning = 0;
};

// How movers and actions run on the original, measured there (inventory section 8, third probe run)
// but for those said to be chosen.
//
// Map units a second: a person who runs (Traits::runs) with nothing in hand, and one with the
// shears.
inline constexpr float run_speed = 200, shears_speed = 74.6f;
// How long a vehicle takes from rest to its best speed, gaining as much each tick; it does not slow
// down before its target.
inline constexpr std::int64_t accelerate_ms = 1000;
// How far behind a vehicle a target may lie for it to back up to it, at half speed. The original
// backed up 1,000 units; how much farther it would is not known (chosen).
inline constexpr float back_up = 1000;
// How often a mover on a path that is held asks the mission again: 48 to 65 ticks on the original.
inline constexpr std::int64_t ask_ms = 2000;
// How long a mover under orders waits behind one that does not move before it plans its way again
// round it: 16 ticks, as one of two persons who met head-on.
inline constexpr std::int64_t replan_ms = 800;
// How long it goes on so behind one that stands before its move ends where it is (chosen).
inline constexpr std::int64_t give_up_ms = 3 * replan_ms;
// How far from the side of a standing mover's shape an order's way passes it, for a person and a
// vehicle: a person passed 45 units from another's middle, and a car 146 from a person's middle and
// 165 from a parked car's.
inline constexpr float person_room = 25, vehicle_room = 120;
// How far into another's shape a person brushes where it finds no other way past, so that a vehicle
// parked close to a wall locks no one in: its shoulders reach farther than it is deep (chosen).
inline constexpr float person_squeeze = 8;
// How far from a person or object a person stands to treat it, lift it, arrest or follow it, and
// pull it; and from any other object, as a hydrant, a person's radius and the contact gap (chosen).
inline constexpr float treat_distance = 51, lift_distance = 107, arrest_distance = 80, pull_distance = 105, object_clearance = 40;
// How far behind an officer the person it leads follows.
inline constexpr float lead_distance = 35;
// The life at which an injured person on the ground dies; what a treated person gains a second
// where the map gives it no gain of its own; and how much of its gain it gets below no life. A
// patient at -25 with a drain of 2 and a gain of 10 gained 2 a second on the original.
inline constexpr float death_life = -30, treat_gain = 10, treat_gain_below = 0.3f;
// How long a doctor has nothing to do before it goes to treat someone by itself, and how far away
// that person may be. The original's began after 10 to 13 s, one with a patient 1,000 units off; the
// wait within that range and how far they look are chosen.
inline constexpr std::int64_t idle_doctor_ms = 12000;
inline constexpr float idle_doctor_reach = 1500;
// How far above or below the ground a person or vehicle may be put, or sent, and still stand on it
// (chosen).
inline constexpr float ground_snap = 50;
// How many seconds of the day pass in one of freeplay, as the original's clock showed.
inline constexpr float freeplay_time_speed = 24;
// How long actions take from start to end, and when in them their work is done, in milliseconds:
// entering and leaving a vehicle, lifting a person, taking a tool, pulling, arresting. A treated
// patient gains life once treat has passed.
namespace lengths {
inline constexpr std::int64_t enter = 950, entered = 550;
inline constexpr std::int64_t lift = 2150, lifted = 1150;
inline constexpr std::int64_t equip = 1450;
inline constexpr std::int64_t pull = 1050, pulled = 50;
inline constexpr std::int64_t arrest = 150;
inline constexpr std::int64_t treat = 3500;
}

// The world of one loaded map. One World serves every load of a session: unloading empties it
// and keeps the registry, whose versions then make every identifier of the unloaded world
// invalid, also once the next world reuses its slots.
struct World {
    Registry registry;
    // Bumped by each load and unload. Work started under one generation is stale under another.
    std::uint64_t generation = 0;
    std::vector<Entity> spawned;  // Live entities in spawn order, which is that of their IDs.
    // Live entities by lower-case name, each list in spawn order. Map names repeat.
    std::map<std::string, std::vector<Entity>> names;
    std::uint64_t next_spawn = 0;
    // The ID the next object a script creates gets. The session starts it after the map's largest.
    std::uint32_t next_id = 1;
    std::vector<Trigger> triggers;  // In the map's order.
    // Movers that came to halt behind another this tick, mover then the other, in the movement
    // pass's order: the session asks the mission's OnCheckMoveCollision of each after the pass.
    std::vector<std::pair<Entity, Entity>> contacts;
    // Shots that hit in this tick's movement pass, in the order fired: the session tells the
    // mission's OnHit of each after the contacts.
    struct Hit {
        Entity shooter{}, target{};
        Vec3 point{};
    };
    std::vector<Hit> hits;
    // Persons injured or killed (true) since the session last told the mission's OnPersonInjured and
    // OnPersonKilled, in order.
    std::vector<std::pair<Entity, bool>> harmed;
    // What the player has selected, in the order selected (select states the rules).
    std::vector<Entity> selection;
    // Whether anything can be selected: Game::SetObjectsSelectable, which the tutorial turns off
    // while it shows a hint, sets it.
    bool objects_selectable = true;
    // The budget left to call units with; the session sets it from the specs.
    std::int64_t money = 0;
    // Where called vehicles enter the map and returning ones leave it, as the map stores them.
    std::vector<content::E4mEntryExit> gates;
    // The map's start view, where the camera starts, and its camera locations.
    View start_view;
    std::vector<content::E4mCamera> camera_locations;
    // The facing each map object was placed with, by the map's ID: what an object that has not
    // turned faces (Faces holds it once it turns).
    std::map<std::uint32_t, Facing> placed_facings;
    // Vehicles that reached their exit on a return to base this tick, in the order they reached
    // it; the session lets them leave the map.
    std::vector<Entity> leaving;
    // How long a called unit takes from the call to its entry point on a campaign mission, where
    // the manual has it travel from the base on the travel map: about 80 ticks for an ambulance on
    // the original's mission 01. In freeplay the base lies in the city and it is 0.
    std::int64_t campaign_travel_ms = 4000;
    std::int64_t now_ms = 0;
    // The tick, the original's: its mission clock and its missions' updates counted 50 ms each.
    std::int64_t step_ms = 50;
    // Map units per second: a person walks 5 units a tick, as on the original (run_speed and
    // shears_speed are for others), and a vehicle whose prototype gives no mass to reckon its best
    // speed from (Cabin::top_speed) reaches the second (chosen).
    float person_speed = 100;
    float vehicle_speed = 400;
    // Map units per second for each unit of a path's stored speed, so that a person's usual 2
    // gives person_speed, as on the original.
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
    // How long a mover on a path waits behind one that stands, with no orders and no path, before
    // it goes through it. Chosen without evidence (probe 27).
    std::int64_t stand_ms = 5000;
    // How far out from a door's child, in map units, a person stands to get in or out, as on the
    // original.
    float door_clearance = 60;
    // How near, in map units in x and y, a person must stand to a door it may use for its enter
    // action to seat it, and to anything else it lays hands on. The original's reach is not known;
    // this admits the farthest it was seen to act from and the free places round a target that
    // others crowd (free_target) (chosen).
    float enter_reach = 200;
    // A person's full life and health: the traits dialog's default, every uninjured placed person's
    // value and what the original's GetMaxLife and GetMaxHealth read.
    float max_life = 1000;
    // Whether triggers test a mover's shape rather than its origin (in_trigger), as the original
    // does. Kept across loads.
    bool trigger_shapes = true;
    // The materials of the roots' Specs/materials.xml, and their indices by lower-case name.
    std::vector<content::Material> materials;
    std::map<std::string, std::int32_t> material_names;
    // The map's own fire objects, in its order, with their names; they burn after every object's.
    std::vector<std::pair<std::string, FireObject>> loose_fires;
    // Whether the next fire step can change nothing: nothing burned or held heat at the last
    // step, and no script, load or spray has touched fire since. Such a step is skipped.
    bool fire_idle = true;
    std::uint32_t next_hose = 1;
    // How far, in map units in x and y, an extinguisher's and a hose's water reaches, and a
    // vehicle's cannon's. No file gives a reach. On the original an extinguisher worked from 263
    // away and a TLF from 900; the rest is chosen (probe 35).
    float extinguisher_reach = 400, hose_reach = 600, cannon_reach = 1000;
    // The life an injured person loses a second where the map gives it no drain of its own: the
    // traits dialog's default, and what the original's GetInjuredLifeDrain reads of a created one.
    float injury_drain = 2;
    RouteCounts routes;
    TickCosts ticks;
    FireCosts fires;
    std::vector<Timer> timers;
    std::uint32_t next_action = 1;
    std::uint64_t next_timer = 1;
    Level level;
    // Whether actions starting, ending and removed once started are recorded for the mission, and
    // those not yet delivered, in the order they happened. The session sets it for a mission that
    // defines an action callback; clear unsets it.
    bool tell_actions = false;
    std::vector<ActionEvent> action_events;
    // The terrains vehicles under orders go by: every area unset, kept beside terrains so that
    // route jobs can share it (query_for).
    std::shared_ptr<const std::vector<std::int32_t>> no_terrains;
    // Objects that reached their path's open end in this tick's movement pass, and how each
    // followed it, in the pass's order: the session asks the mission what each does there
    // (finish_paths).
    std::vector<std::pair<Entity, PathFollow>> path_events;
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
    // Runs the command of an execute action as it starts; the session sets it.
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
// inserting in front of one suspends it until it is first again. Replacing a started one ends it
// as finished, not aborted, and the new action starts in its place untraced. An execute action
// running its command stays through ACTION_NEWLIST. The last two are the original's.
void push(World& world, Entity entity, Insert mode, Action action);
// Applies the routes asked for at the last tick boundary, entities in spawn order, waiting for
// each job that has not finished. A route asked for before the topology changed is discarded with
// a trace line and asked for again, and that job is waited for here. A route over streets or the
// ground is traced; a move for which no route was found is traced and ends where the mover stands.
// Returns how many route jobs failed; each is traced, and its move stays where it is.
std::size_t apply_routes(World& world);
// Moves and waits progress to the world's time, and those done finish and are removed; an
// object with no action follows its path, unless it is inside a vehicle. Entities in spawn order,
// each mover's body following it before the next entity's turn, an object that has a facing
// turning to the way it went, or away from it for one that backs up, and a vehicle's occupants
// standing where it stands; an object reaching the open end of a path that deletes is deleted.
//
// Then the first action of each entity that has one waiting starts, in spawn order, at most one
// for an entity in a tick and none for one whose action ended in this one, as on the original: an
// action pushed in a tick starts in the next, and a move moves from the tick after that. A move
// asks for its route; a move to a vehicle's door first finds its target with door_point, nearest
// the mover, a target another mover stands on is moved to a free place beside it (free_target),
// and a move of an occupant, or to a door of a vehicle deleted since, fails at once. An execute
// runs its command as it starts. An enter seats its person as a passenger unless seat_refusal
// refuses, the vehicle is moving, or the person stands farther than enter_reach from every door
// point of the vehicle, each traced, checked until the person is seated; refused, it ends as
// aborted. A leave puts out an occupant (unseat) and does nothing but trace for anyone else. A
// turn faces its object (Faces).
//
// Contact, on a map with a collision world, for a mover on a route over streets or ground or on a
// path, or on the way in of a called vehicle (any other straight move, as a helicopter's, goes
// through): its shape, turned to the way it goes unless it is a cylinder, sweeps that way. One it
// overlaps already is not in its way out, but holds a mover under orders that would go or turn
// farther into it.
//
// It sweeps as far as its step this tick plus contact_gap, but no farther than its way's next
// corner or end. The first
// person or vehicle it would touch, by distance and then spawn order, holds it contact_gap short
// of touching, measured along the sweep, and it waits there (Waiting), traced as "halt".
//
// A mover under orders does not ask the mission, as on the original. Its route already goes round
// the movers that stood when it was asked for (RouteQuery::standing). Once it has waited replan_ms
// behind another that does not move, it asks for its route again, traced as "replan"; of two that
// wait for each other the one made first gives the other as long again to do so. On a tight route
// (Route::tight) it has the player's persons who have nothing to do step aside, traced, and a
// person goes through one who does not after two replan_ms, traced as "pass". After give_up_ms
// behind one that stands its move ends where it is, traced as "give up", unless it leaves the map.
// Two that still wait for each other after stand_ms go through each other, as below (all chosen).
//
// A mover on a path asks the mission's OnCheckMoveCollision, again every ask_ms while it is held.
// It goes through the one in its way, traced as "pass", once that one has held it for stand_ms and
// until its shape is clear of that one: when following who waits for whom leads back to
// it, so that no movers wait on each other forever, if it is the first of that ring in spawn
// order; and when that one stands, with no orders and no path, so that a parked car or a person
// standing in a lane holds traffic for a while and not for good. When nothing holds it and
// it goes through nothing, it goes on, traced as "go on". A mover that does not try to move in a
// tick stops waiting without a line. The movers that took their step this tick stand
// where they went, the others where they stood. The shapes, the sweep, the gap, the ring and the
// wait behind a standing mover are chosen without evidence (probe 27).
void advance(World& world);

// Vehicles, seats and doors. A person gets in as a passenger or a transport, each taking a seat of
// its kind. Getting in or out is traced; occupants keep the order they got in.
//
// Where a person stands to use a door of a kind: beside a door of the vehicle's prototype whose
// ActionType the kind names (2 the passenger door, 3 the rear door, 1 the equipment door, any for
// any), turned with the vehicle, door_clearance out from the middle of its leaf; for a door that
// does not say which way out is, from the vehicle's side, or from its end for one on the model's
// centre line. The one nearest near if given, else the first in the prototype's order.
// The original stands a person there. TARGET_ANY is on it the middle of the side of the vehicle's
// box nearest near; without a box or near, any door. Without a door of the kind, any door;
// without any door, door_clearance beyond the vehicles' walking radius left of the vehicle's
// origin (chosen). Beside a person or another object that is no vehicle: the kind's distance from
// it toward near (treat_distance and the others), or along x without near; for a hydrant's
// TARGET_FREE_CONNECTOR object_clearance (chosen without evidence, probe 35). To spray an object
// or at its flame, whatever its kind: fire_point.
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
// Puts an occupant out beside its vehicle's passenger door, or a transport or a squad member its
// rear door, with door_point's first door of the kind; at the next free point if somebody stands
// there.
void unseat(World& world, Entity person, std::string_view how);
// Takes a person into a vehicle as its squad, at once, traced. Throws std::invalid_argument for one
// that is no person or is inside a vehicle already, or a vehicle that is none.
void add_squad(World& world, Entity vehicle, Entity person);
// Gives a person a tool, none to put it away, traced with how.
void set_tool(World& world, Entity person, Tool tool, std::string_view how);
// Carrying and leading. A person holds at most one other, who has its actions removed, follows no
// path and fails any move of its own; holding is traced. One carried stands where its holder
// stands, though the scripts read it off the map (session.cpp's position_of); one led follows
// lead_distance behind the officer, as on the original. Release puts the held person down where it
// stands, traced with why. A holder deleted releases its person; a held person deleted frees its holder; a
// holder getting into a vehicle by enter takes its person along as a transport (all chosen
// without evidence, probe 34).
void hold(World& world, Entity holder, Entity person, bool arrested, std::string_view how);
void release(World& world, Entity holder, std::string_view why);
// Pulling. A person takes hold of an object with a pull action as it starts: from within
// enter_reach of the object's origin, when the object is no person or vehicle, nobody pulls it
// and the person is outside any vehicle and holds nothing. From then on the object trails behind
// the person as on a rope as long as it was apart then, until the person lets go (stop_pull, or
// the person is deleted, gets into a vehicle or takes hold of a person). An object that lay on a
// person (Blocking) is off it once taken hold of: the person loses OF_BLOCKED unless another
// object still lies on it. The original's plank did the same; when one of two persons pulls, the
// other's pull does nothing.
void let_go(World& world, Entity person, std::string_view why);
// Whether an object lies on a person: it blocks it, and it is alive.
bool lies_on(const World& world, Entity object);
// Highlights an object or takes the highlight off, traced when it changes.
void set_highlighted(World& world, Entity entity, bool highlighted);
// Gives a person an animation (SetAnimation, PushActionSwitchAnim), or with "" or "none" its usual
// ones. It plays until the person moves or is injured (chosen without evidence). Not traced, and
// nothing in the simulation follows from it.
void set_animation(World& world, Entity person, std::string_view name);
// Switches an object's blue or special lights on or off, traced when they change, by whom.
void switch_lights(World& world, Entity entity, bool blue, bool on, std::string_view by);
bool lights_on(const World& world, Entity entity, bool blue);
// Fleeing. set_escape_path gives a person the path it flees along; set_fleeing(true) removes its
// actions and sets it following that path from the point of it nearest where it stands, as a
// placed person follows its path, at the path's speed; set_fleeing(false) lets it run on to the
// path's end, as on the original. A person with no escape path that is set fleeing is traced and
// stays (chosen without evidence, probe 41).
void set_escape_path(World& world, Entity person, std::uint32_t path);
void set_fleeing(World& world, Entity person, bool fleeing);
// Whether an object following a path is deleted at its open end: the map's Delete at end, unless a
// script set it (set_path_deletes, traced).
bool path_deletes(const World& world, std::uint32_t path);
void set_path_deletes(World& world, std::uint32_t path, bool deletes);
// Counts a person's injury or death by its role for the mission conditions' counters (Level).
// Inside a callback the level is kept as it was first (touch_level).
void count_harm(World& world, Entity person, bool death);
// The scripts' Math::rand: C's rand as Microsoft's runtime computes it, on the level's state.
// Inside a callback the level is kept as it was first (touch_level).
std::int32_t next_rand(World& world);
// A number from 0 up to but not including most, of a sequence scripts' draws do not move.
std::int64_t draw_below(World& world, std::int64_t most);
// Has a person the map places wait up to 4 s before it does anything else, as each uninjured one
// did in the third probe run: 1 to 80 ticks, evenly spread. Called once, as the map loads.
void hold_back(World& world, Entity person);
// Inside a callback, keeps the level as it was before the callback first changed it, and counts a
// change; outside one, does nothing.
void touch_level(World& world);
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
// of the selection; one that is deleted or gets into a vehicle leaves it. One made unselectable
// stays: tutorial.script makes the scout so once it is selected, waits for its order, and
// deselects it after that.
// Each change is traced; select_refusal says why an object cannot be selected, or nothing.
// Selecting a selected object leaves it where it is (all chosen without evidence, probe 31).
std::string select_refusal(const World& world, Entity entity);
void select(World& world, Entity entity, std::string_view how);
void deselect(World& world, Entity entity, std::string_view why);
void set_selectable(World& world, Entity entity, bool selectable);
// Whether anything can be selected, traced. Turned off, every selection is refused until it is
// turned on again, and the objects selected stay selected (chosen without evidence, probe 38).
void set_objects_selectable(World& world, bool selectable);
// Hides or shows an object, traced.
void set_hidden(World& world, Entity entity, bool hidden, std::string_view how);
// Turns an object to a facing at once, its body with it: it has a facing from then on, as a turn
// gives one.
void set_facing(World& world, Entity entity, Facing facing, std::string_view how);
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
// Takes an action out of an entity's queue, started or not, without the mission hearing of it.
void skip_action(World& world, Entity entity, std::uint64_t id);
// Gives an object a command it does not hold, or takes one away, names compared without case;
// either is traced, also when it changes nothing.
void assign_command(World& world, Entity entity, std::string_view command);
void remove_command(World& world, Entity entity, std::string_view command);

// Sets the terrain of an area (an index into the navigation's areas) or the class of an object,
// with a trace line. Either bumps the topology, so routes asked for before are asked for again.
void set_terrain(World& world, std::uint32_t area, std::int32_t terrain);
void set_mover(World& world, Entity entity, content::MoverClass mover);
// Trains, in trains.cpp. couple adds an object to the end of a train, behind the last car, which
// is the train itself until it has waggons: the waggon keeps the distance in x and y it stands from
// that car, and each tick the train moves, every waggon in order stands that far from the car ahead
// on the line from it to where the waggon stood, at its own height, turned toward it, or away if
// it faced away when coupled, its body with it. Drawing a waggon after the car ahead, rather than
// along the rails the train ran, is chosen without evidence (probe 50); m05's and m07's waggons
// stand coupled nose to tail on straight track. Throws std::invalid_argument for the train itself,
// a person, a train with waggons or a waggon coupled already. uncouple takes a waggon off its
// train, traced with why; the one behind it keeps its place, its distance now to the car ahead.
// haul draws a train's waggons after it.
void couple(World& world, Entity train, Entity waggon);
void uncouple(World& world, Entity train, Entity waggon, std::string_view why);
void haul(World& world, Entity train);

// When a particle effect that runs ends by itself: when the last particle a layer emits has lived
// its longest life. A burst layer emits its max_particles at its birth rate from the effect's
// start plus its delay. The longest life is the lifetime plus its variation, where the original
// draws one between the two ends. INT64_MAX with a continuous layer. In the third probe run a
// firework of 12.5 s and at most 1 more or less, stopped after 8 s and started again, ended 4 s
// later: a stop holds the effect where it is.
std::int64_t effect_end(const content::Effect& effect, std::int64_t started_ms);
// A cutscene's start holds the timers running then with what is left of each, and its end lets
// them run on, as in the third probe run. Timers started during it run.
void hold_timers(World& world);
void release_timers(World& world);

// Opens or closes a door of an open house, by its child ID, traced when it changes. Nothing else
// reads it yet: the walkable ground leaves open houses' doors out, so a closed door stops no one.
void set_door(World& world, Entity house, std::int32_t door, bool open);
bool door_open(const World& world, Entity house, std::int32_t door);
// Takes the ceiling off an open house or puts it back, traced when it changes.
void show_ceiling(World& world, Entity house, bool shown);
// How deep the shapes of two persons or vehicles with bodies stand in each other, seen from above:
// the least distance that would part them, 0 if they do not overlap.
double overlap(const World& world, Entity a, Entity b);
// The first person or vehicle, in spawn order, that contact counts and that would stand nearer than
// the contact gap to a body of a shape (Collision::shape) at a point, turned to a facing.
std::optional<Entity> crowded(const World& world, std::uint32_t shape, Vec3 at, Facing facing);
// Whether an open house shows what is inside: its ceiling is off, or squad members are in it.
bool ceiling_open(const World& world, Entity house);

// How an object placed at position starts along a path: making for the end of the segment of its
// line nearest it, or for the first point from before an open path's start, as the persons of the
// third probe run did; in the direction given, else the stored one, a backward path's reverse, or for a
// ping-pong vehicle whichever direction's lane passes nearer.
PathFollow join_path(const Navigation& navigation, std::uint32_t path, bool vehicle, Vec3 position, std::optional<bool> reversed = std::nullopt);

// Whether a point lies inside a trigger's outline (inside() in navigation.hpp). z is not looked at.
bool inside(const Trigger& trigger, Vec3 point);
// Whether objects of a kind enter triggers: persons and vehicles, the kinds that move.
bool enters_triggers(Kind kind);
// Whether a trigger reports a mover by its kinds: with none, every person and vehicle, as mission
// 6's OnTrigger handles squads entering alarm_terrorists, which holds no kind; otherwise a vehicle
// for Vehicles, or for Vehicle squads one of a squad vehicle type (a TaskType other than 0, 25,
// 26 and 27), and a person for Persons, or for Person squads one whose role is ROLE_SQUAD; with By
// name, only one named as its target, compared without case. On the original m01's target_church,
// of Vehicles alone, never reported a squad firefighter who walked into it, and move_plank, of
// Persons, reported persons (inventory section 8, first probe run). Objects do not move, so
// Objects reports nothing here (chosen, probe 17).
bool reports(const World& world, const Trigger& trigger, Entity entity);
// Switches the triggers of a name, compared without case, off or on, traced; returns how many.
std::size_t set_trigger_active(World& world, std::string_view name, bool active);
// What a mission's OnCheckMoveCollision answers for a mover halted behind another: halt and go on
// waiting, the default; go through it, as the ring and stand rules let a mover; or halt and end
// the move, a path follower then leaving its path (chosen without evidence, probe 27).
enum class ContactAnswer : std::uint8_t { halt_continue, ignore_continue, halt_done };
void answer_contact(World& world, Entity mover, Entity other, ContactAnswer answer);

// Sends a person on a path that is held by a mover on to the point it makes for by a route of its
// own, at the path's speed; then it follows the path again. One that finds none stands 3 s after
// its second try and then tries again. As in the third probe run, where a vehicle waits instead.
void go_round(World& world, Entity person);
// Whether an object counts as inside a trigger. Its origin's z must lie between the trigger's bottom
// and top. With World::trigger_shapes, the default, on a map with a collision world, its shape
// seen from above is tested: it is inside when that overlaps the outline. A person is a circle of
// trigger_person_radius. A vehicle is the hull of the corners of each of its physics boxes turned
// to its facing, or without boxes its body's circle. The original reported an RTW driving into
// m01's target_church with its origin 82.8 units short of the edge and not at 119.9, and
// reversing out, still facing in, at 94.8 and not at 113.4; the RTW's box reaches 102.7 units
// ahead of its origin (inventory section 8, first probe run). One vehicle and one person were
// measured, each across one edge; that the original tests these shapes is chosen.
// Without trigger_shapes, or on a map without a collision world, the origin is tested, as
// inside() does. Neither rule looks at z.
bool in_trigger(const World& world, const Trigger& trigger, Entity entity);
// Sets which rule in_trigger follows and finds again who is inside each trigger, as a load does:
// nobody is traced entering or leaving.
void set_trigger_shapes(World& world, bool shapes);
// For each trigger in map order, then each person and vehicle in spawn order, passes one that
// stands inside to report, which may run a callback: on every check, as the original calls
// OnTrigger on every tick an object is inside and nothing when it leaves (inventory section 8,
// first probe run). A trigger switched off passes no one. The trace gets a line when an object
// has come inside since the last check and one when it has gone out. A person inside a vehicle
// is inside no trigger, so one that gets in leaves at the next check and one that gets out may
// enter (chosen without evidence, probe 30). The pass covers the entities alive when it begins:
// one deleted during it is skipped, one spawned during it waits for the next check.
void check_triggers(World& world, const std::function<void(const std::string& trigger, Entity entity)>& report);

// Fire, in fire.cpp.
//
// An object burns while any of its fire objects burns. A fire object without a material never
// burns, nor one burnt out. ignite sets one burning at temperature 0, traced with how; burn
// ignites every one of an object that can (the scripts' Burn) and returns whether any did;
// stop_burning puts out every burning one at once, keeping what is left to burn (StopBurning), and
// the mission hears of no stop, as on the original.
std::int32_t material_index(const World& world, std::string_view name);
Fire make_fire(const World& world, const std::vector<content::FireChild>& children, const std::array<float, 9>& rotation);
void ignite(World& world, Entity entity, std::size_t index, std::string_view how);
bool burn(World& world, Entity entity, std::string_view how);
void stop_burning(World& world, Entity entity, std::string_view how);
bool burns(const World& world, Entity entity);
// How burnt an object is, as GetBurningStatus tells: full_burned when every fire object that has a
// material is out, half_burned when one has less than half left to burn, else unburned, also
// while it begins to burn. The original gave all three so to objects with one fire object.
inline constexpr std::int32_t unburned = 1, half_burned = 2, full_burned = 4;
std::int32_t burnt_state(const World& world, Entity entity);
// Fire objects that can still burn: with a material, switched on and not out
// (GetNumActiveFireChilds).
std::size_t active_fires(const World& world, Entity entity);
// Whether an object burns inside a house, or outside: a fire object of it burns whose fire child
// is an Inhouse Fire, or one that is not (IsBurningInside and IsBurningOutside).
bool burns_inside(const World& world, Entity entity, bool inside);

// A fire object a script names. fire_alive says whether it is still there: an object's while the
// object lives, the map's own always. fire_place is where it stands now: the object's position
// and its offset, the offset turned with a vehicle that has turned since its fire objects were
// placed, its z kept.
bool fire_alive(const World& world, const FireRef& ref);
const FireObject& fire_at(const World& world, const FireRef& ref);
Vec3 fire_place(const World& world, const FireRef& ref);
// What scripts do to one fire object, each traced. light
// sets it burning at temperature 0, as Burn does, and returns false, traced, for one that cannot
// burn or burns already. set_fire_active switches it off or on: off, it stops burning at once,
// without the mission hearing of a stop, keeps what is left to burn, loses the heat it gathered,
// gathers none and does not count as active; on, it burns again if it burned when it was switched
// off, as on the original (missions 7 and 12 switch off fire objects that must not burn yet).
// set_fire_temperature sets a burning one's temperature, at most its material's maximum, and
// leaves one that does not burn as it is, traced. restart_fire makes one as it was before it
// burnt: not burning, not out, without heat and with everything left to burn (mission 12 restarts
// a fully burnt fire object before it burns it again). set_fire_fuel sets what is left to burn, of
// which 1 is the whole of its material's burn time, and more is taken, as on the original.
// set_fire_material gives it another material.
bool light(World& world, const FireRef& ref, std::string_view how);
void set_fire_active(World& world, const FireRef& ref, bool active);
void set_fire_temperature(World& world, const FireRef& ref, float temperature);
void set_fire_fuel(World& world, const FireRef& ref, double fuel);
void set_fire_material(World& world, const FireRef& ref, std::int32_t material);
void restart_fire(World& world, const FireRef& ref);
// Inside a callback, keeps the map's own fire objects as they were before the callback first
// changed one; outside one, does nothing.
void touch_loose_fires(World& world);

// Vehicles' energy. destroy_vehicle sets a vehicle's energy to 0 and destroys it, traced with
// why; one destroyed already is left, traced. set_energy sets what damage leaves, and at 0 the
// vehicle is destroyed, and stays so (chosen without evidence, probe 35). A script's SetEnergy
// only sets the number, as on the original.
void destroy_vehicle(World& world, Entity vehicle, std::string_view why);
void set_energy(World& world, Entity vehicle, float energy, std::string_view why);
// An explosion the mission's OnExplode let happen: a vehicle is destroyed; any other object's fire
// objects whose material explodes and that can burn explode and are out. The blast is not
// simulated.
void explode(World& world, Entity entity, std::string_view how);
// Injury at run time. injure makes a person injured if it is not: health 0 and, unless the map
// gave it a drain, World::injury_drain a second; a dead or injured person is left,
// traced. hurt takes health away, and at none injures. kill makes a person dead and injured with
// no life or health. Each is traced with why (chosen without evidence, probe 33). The injury
// keeps what caused it.
void injure(World& world, Entity person, std::string_view why, Injury injury = Injury::other);
void hurt(World& world, Entity person, float health, std::string_view why, Injury injury = Injury::other);
void kill(World& world, Entity person, std::string_view why);
// Where a person stands to spray an object, or the flame it sprays at: the burning fire object
// of the target nearest near, else its nearest fire object; standing toward near, half way between
// that fire object's inner and outer radius, so that a fire at its maximum is half as hot there,
// but no farther than three quarters of the hose's reach. A target without fire objects: its
// origin (chosen without evidence, probe 35).
Vec3 fire_point(const World& world, Entity target, bool flame, Vec3 near);
// The water a vehicle's cannon puts out a second by its type, as Data's Extinguish gives it: 25
// for the TLF and LPF, 30 for the fire boat, 70 for any other.
float cannon_water(std::int32_t type);
// Whether a vehicle's cannon reaches a target: a fire object of it with a material, or without
// any its origin, lies within World::cannon_reach in x and y (Vehicle::CheckExtinguishDistance).
bool within_cannon(const World& world, Entity vehicle, Entity target);
// A hydrant is an object whose prototype's path names one: nothing in the 4,511 placed hydrants
// or their prototypes marks them otherwise (chosen without evidence, probe 35).
bool hydrant(const World& world, Entity entity);
// Where a person stands at a vehicle's hose connector: door_clearance out from its side, as for
// a door. TARGET_FREE_CONNECTOR is beside the free connector nearest the mover, or without a free
// one the nearest, or without any connector a door (chosen without evidence, probe 35).
Vec3 connector_point(const World& world, Entity vehicle, std::size_t index);
// A vehicle's connector a person's hose is joined to, and whether one is free.
std::optional<std::size_t> used_connector(const World& world, Entity vehicle, Entity person);
bool connector_free(const World& world, Entity vehicle);
// Joins a person holding a hose to a hydrant, or to the free connector of a vehicle nearest the
// person, or takes it off, each traced. A vehicle's connectors have no Hose of their own: the
// person's names the vehicle, and the vehicle's Cabin who is joined at each.
void connect_hose(World& world, Entity person, Entity hydrant, std::string_view how);
void disconnect_hose(World& world, Entity entity, std::string_view why);
// Why a person or a vehicle's cannon cannot spray an object now, or nothing (spray states the
// rules); and whether its spraying is done this tick.
std::string spray_refusal(const World& world, Entity person, const Action& action);
bool spray_done(World& world, Entity person, const Action& action);
// Vehicles that hold Extinguish and have nothing to do spray the nearest burning object their
// cannon reaches by themselves, as a TLF did on the original beside a pile that caught fire. A
// firefighter with an extinguisher 500 units from one did nothing.
void idle_cannons(World& world);

// What a fire step reports for the mission: an object that starts or stops burning, or a vehicle
// whose material explodes.
struct FireEvent {
    enum class What : std::uint8_t { starts, stops, explodes, fullburned };
    Entity entity{};
    What what = What::starts;
};
// One fire step, at the fixed tick (session.cpp states where it sits in the boundary). The rules
// for heat, gathering, cooling and the time things burn were fitted to what the original did with
// wood piles of made-up materials and to how fire spread on mission 10's map, where they light 18 of
// the 19 objects it lit, within 7% of its times, and no others (inventory section 8, third probe
// run); what water does is chosen without evidence (probe 35):
//
// - Heat. A burning fire object radiates its temperature. The gap it crosses is the distance to the
//   receiver's place, height included, less the receiver's own inner radius: it falls with the
//   square of 1 - gap / the source's outer radius. A vehicle has no inner radius. A fire object or
//   vehicle feels each burning fire object but itself whose heat where it stands reaches its
//   material's resistance, and receives their sum a second. The sources are taken as they stood
//   before the step, so the order of updates changes no heat.
// - Not burning. A fire object gathers the heat it receives as energy and loses its material's
//   cooling a second, heated or not, down to 0; one sprayed with water receives nothing and
//   loses its cooling and the water a second. At its material's combustion it ignites, or with an
//   explode material it explodes, traced, the blast not simulated, and is out. It ignites at its
//   combustion over its burn time in degrees, as a pile lit by heat burnt 62 s where one lit by a
//   script would have burnt 65.
// - Burning. Its temperature rises by its material's maximum over its charge time a second, to the
//   maximum, unless water reaches it, which lowers it by the water a second; at 0 it is put out
//   and keeps no energy. A material without a charge time is at its maximum at once and stays
//   there under water, as a pile at 500 did on the original under an extinguisher and a TLF. It
//   burns down in its material's burn time at the maximum temperature, and slower in proportion
//   below it, and is then out.
// - Persons. Heat does nothing to them. On the original a civilian stood 47 s at 100 units from a
//   pile at 1,000 degrees, inside its inner radius, and persons lay beside mission 10's burning
//   houses, unhurt. What the person materials' heat resistance is for is not established.
// - Vehicles. One gathers and loses energy as a fire object does; at its material's combustion it
//   is destroyed, its energy 0, traced, an explosion not simulated.
// - Order. Entities in spawn order, each one's fire objects in its prototype's order, then the
//   map's loose fires; traces and events follow it. An object that starts or stops burning is
//   reported, then one that has become fully burnt (burnt_state), once until it is restarted.
// - Switched off. A fire object switched off (set_fire_active) is passed over: it gives no heat,
//   gathers none and does not burn.
std::vector<FireEvent> fire_step(World& world);

// Starting a timer under a name that is running replaces it.
void start_timer(World& world, std::string_view name, float seconds, bool repeat);
void stop_timer(World& world, std::string_view name);
// The next timer due by now among those started before the timer numbered started_before,
// earliest first, then in the order of their names, as the original fires timers due together:
// compared byte by byte, as case and locale were not observed. A repeating timer is due again one
// period later; a single one is removed. Timers started while others fire wait for the next step,
// so a callback that restarts its own timer cannot hold time still.
std::optional<Timer> fire_timer(World& world, std::uint64_t started_before);

// Inside a callback, keeps an entity's components as they were before the callback first changed
// it, and counts a change; outside one, does nothing.
void touch(World& world, Entity entity);
void changed(World& world);

// An entity's components that a callback's undo and a save keep, and putting them back: those
// saved are set, the others removed.
Saved keep(const Registry& registry, Entity entity);
void put_back(Registry& registry, Entity entity, Saved saved);

// A callback's changes: begin records, commit keeps them and frees the slots of the entities it
// deleted, rollback restores the world as it was at begin and returns how many changes it undid:
// entities it deleted come back under their identifiers, entities it created are deleted, and
// queues and timers are as they were.
void begin(World& world);
void commit(World& world);
std::size_t rollback(World& world);
}
