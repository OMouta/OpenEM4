#include "game/session.hpp"
#include "content/e4p.hpp"
#include "content/files.hpp"
#include "content/prototype.hpp"
#include "content/router.hpp"
#include "content/strings.hpp"
#include "content/terrain_rules.hpp"
#include "content/units.hpp"
#include "content/video.hpp"
#include "content/vmo.hpp"
#include "content/xml.hpp"
#include "game/freeplay.hpp"
#include "game/gangster.hpp"
#include "game/rigid.hpp"
#include "game/save.hpp"
#include "game/walk.hpp"
#include <algorithm>
#include <bit>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <numbers>
#include <numeric>
#include <ranges>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace game {
template <>
struct EnumLast<Outcome> {
    static constexpr Outcome value = Outcome::failed;
};

void io(Archive& a, Command& command) {
    auto& [name, load, valid_targets, icon, cursor, group, group_leader, priority, restrictions, restrictions2, possible_callers, possible_equipment, possible_exists, hose, giver,
           stays_current, double_clickable] = command;
    fields(a, name, load, valid_targets, icon, cursor, group, group_leader, priority, restrictions, restrictions2, possible_callers, possible_equipment, possible_exists, hose, giver,
           stays_current, double_clickable);
}

namespace {
using script::Handle;
using script::HostCall;
using script::HostError;
using script::TypeId;
using script::Value;

// Engine constants. The values are this host's own: the scripts use these names only as named
// constants, never as numbers (inventory section 4 and Appendix B), so any distinct values
// serve.
void enumeration(script::Host& host, std::initializer_list<std::string_view> names, std::int32_t first) {
    for (const std::string_view name : names) host.add_constant(name, first++);
}

// The constants' values below are those the original logged (inventory section 8, first probe run),
// but where a comment says otherwise.
//
// The kinds of actor, in the order of Kind, then those no Kind has. A trigger is 2048, which no
// ACTOR_ constant the scripts use holds.
constexpr std::pair<std::string_view, std::int32_t> actor_types[]{
    {"ACTOR_FLOOR", 1}, {"ACTOR_OBJECT", 2}, {"ACTOR_HOUSE", 4}, {"ACTOR_OPEN_HOUSE", 8192}, {"ACTOR_VEHICLE", 8}, {"ACTOR_PERSON", 16}, {"ACTOR_VIRTUAL", 64}, {"ACTOR_PATH", 256}, {"ACTOR_SPAWNPOINT", 16384},
};
constexpr std::int32_t actor_virtual = 64, actor_path = 256, actor_trigger = 2048;
std::int32_t actor_flag(Kind kind) { return actor_types[static_cast<std::size_t>(kind)].second; }

// GetObjectType's values, in the order of Kind.
constexpr std::pair<std::string_view, std::int32_t> object_types[]{{"", 0}, {"TYPE_OBJECT", 1}, {"TYPE_HOUSE", 3}, {"TYPE_OPEN_HOUSE", 5}, {"TYPE_VEHICLE", 4}, {"TYPE_PERSON", 2}};
constexpr std::int32_t type_person = 2;

// SetCollisionMode's values, this host's own in inventory Appendix B's order, as scripts use only
// the names, and the modes of those implemented.
constexpr std::pair<std::string_view, std::optional<CollisionMode>> collision_modes[]{
    {"PHYSIC_COLLISION_ALL", CollisionMode::all},   {"PHYSIC_COLLISION_NOEXTERNALBODIES", CollisionMode::all}, {"PHYSIC_COLLISION_NOINTERNALBODIES", std::nullopt},
    {"PHYSIC_COLLISION_NONE", CollisionMode::none}, {"PHYSIC_COLLISION_NORESPONSE", CollisionMode::no_response}, {"PHYSIC_COLLISION_NOTRACELINE", CollisionMode::all},
    {"PHYSIC_COLLISION_NOWORLD", CollisionMode::no_world},
};

enum MoveMode : std::int32_t { MOVE_ABORT, MOVE_HOUSE_TO_HOUSE, MOVE_HOUSE_TO_POSITION, MOVE_INTO_HOUSE, MOVE_TO_POSITION };

// Callbacks the engine evidently calls on a mission by name (inventory section 3). The world
// calls the constructor, Start, OnTimer, OnTrigger, OnSquadVehicleArrived, OnSquadArrived,
// OnMissionLeft, OnStartBurning, OnStopBurning, OnExplode, OnObjectFullburned,
// OnCheckMoveCollision, OnCollision, OnPreAction, OnPostAction, OnAbortAction, OnPathFinished,
// OnPersonInjured, OnPersonKilled, OnCountDownEnded, OnCameraTransitionFinished, OnJumpToEntryPoint, Update, GetMissionState,
// GetFailReason, GetFailComment, GetRating, GetSuccessComment, OnCheckCommand, OnPreCommand,
// OnPostCommand, OnHit and OnCheckSendToTarget; a trace lists the others a mission defines.
constexpr std::string_view mission_callbacks[]{
    "SerializeTo", "SerializeFrom", "OnPhysicsEvent", "OnHalt", "OnRedirectVehicle",
    "OnActionTag", "OnLoadSavegame", "OnUnitSelected", "OnVehicleBrowserOpened",
    "OnVehicleBrowserClicked", "OnHeliHasReachedFollowTarget", "OnDummyRifleShoot",
    "OnClickedElement", "OnKey0", "OnKey8",
};

Kind kind_of(std::uint32_t map_type) {
    switch (map_type) {
    case 4: return Kind::house;
    case 8: return Kind::vehicle;
    case 16: return Kind::person;
    case 8192: return Kind::open_house;
    default: return Kind::object;
    }
}

void collect_commands(const content::E4pElement& element, std::string_view parent, std::vector<std::string>& names) {
    if (element.name == "command" && parent == "commands") {
        if (const auto* name = element.attribute("name"); name && std::holds_alternative<std::string>(*name)) names.push_back(std::get<std::string>(*name));
    }
    for (const content::E4pElement& child : element.children) collect_commands(child, element.name, names);
}

std::optional<std::int32_t> integer_attribute(const content::E4pElement& element, std::string_view name) {
    const content::E4pValue* value = element.attribute(name);
    if (!value || !std::holds_alternative<std::int32_t>(*value)) return std::nullopt;
    return std::get<std::int32_t>(*value);
}

float real_attribute(const content::E4pElement& element, std::string_view name) {
    const content::E4pValue* value = element.attribute(name);
    if (!value) return 0;
    if (const auto* x = std::get_if<float>(value)) return *x;
    if (const auto* x = std::get_if<std::int32_t>(value)) return static_cast<float>(*x);
    return 0;
}

// A prototype child's Rotation, nine numbers in rows, if it has one.
std::optional<std::array<float, 9>> rotation_of(const content::E4pElement& child) {
    const content::E4pValue* value = child.attribute("Rotation");
    const auto* text = value ? std::get_if<std::string>(value) : nullptr;
    if (!text) return std::nullopt;
    std::array<float, 9> rotation{};
    const char* at = text->data();
    for (float& number : rotation) {
        // std::from_chars for float is missing from Apple's libc++. strtof skips the spaces.
        char* next = nullptr;
        number = std::strtof(at, &next);
        if (next == at || !std::isfinite(number)) return std::nullopt;
        at = next;
    }
    return rotation;
}

// A vehicle prototype's hose connectors: each child named connector and a number, as the GTF's
// connector0 to connector3, in the file's order.
std::vector<Door> connectors_of(const content::E4pElement& element) {
    std::vector<Door> found;
    for (const content::E4pElement& child : element.children) {
        if (child.name == "Child") {
            const auto* name = child.attribute("Name");
            const auto* text = name ? std::get_if<std::string>(name) : nullptr;
            if (text && lower(*text).starts_with("connector")) found.push_back(Door{-1, {real_attribute(child, "PosX"), real_attribute(child, "PosY"), real_attribute(child, "PosZ")}, {}});
        }
        for (Door& door : connectors_of(child)) found.push_back(door);
    }
    return found;
}

// The scripts' TargetPoint names. Those from 100 were not logged and take values no other has.
constexpr std::pair<std::string_view, std::int32_t> target_points[]{
    {"TARGET_ANY", 0},           {"TARGET_EQUIPMENTDOOR", 1},   {"TARGET_PASSENGERDOOR", 3},          {"TARGET_REARDOOR", 4},          {"TARGET_ENGINE", 6},
    {"TARGET_EXTINGUISH", 7},    {"TARGET_LOADUP", 14},         {"TARGET_TREATMENT", 17},             {"TARGET_UNLOAD", 18},           {"TARGET_FOLLOW", 22},
    {"TARGET_TOUCHPERSON", 30},  {"TARGET_USE", 31},            {"TARGET_AXE", 100},                  {"TARGET_CHAINSAW", 101},        {"TARGET_DLK_BASKET_BASE", 102},
    {"TARGET_ENGINE_EXTINGUISH", 103}, {"TARGET_ENTRANCEDOOR", 104}, {"TARGET_ENTRY_WINDOW_PARKING", 105}, {"TARGET_EXTINGUISH_PERSON", 106}, {"TARGET_FIREHOSE_HOOKUP", 107},
    {"TARGET_FLAME_EFFECT", 108}, {"TARGET_FREE_CONNECTOR", 109}, {"TARGET_INSTALL_FGRB", 110},       {"TARGET_MEGAPHONE_DISTANCE", 111}, {"TARGET_OBJECTSURFACE", 112},
    {"TARGET_RANDOM", 113},      {"TARGET_SHEARSDOOR", 114},    {"TARGET_SHOOT", 115},                {"TARGET_UNLOAD_TFMB", 116},
};
constexpr std::int32_t target_value(std::string_view name) {
    for (const auto& [known, value] : target_points) {
        if (known == name) return value;
    }
    return -1;
}
std::string point_name(std::int32_t point) {
    for (const auto& [name, value] : target_points) {
        if (value == point) return std::string(name);
    }
    return "target point " + std::to_string(point);
}

// Where a pushed action goes.
struct Insertion {
    std::string_view name;
    Insert insert;
    std::int32_t value;
};
constexpr Insertion insertions[]{
    {"ACTION_APPEND", Insert::append, 0},
    {"ACTION_INSERT", Insert::insert, 1},
    {"ACTION_INSERTAFTERFIRST", Insert::insert_after_first, 2},
    {"ACTION_NEWLIST", Insert::newlist, 4},
    {"ACTION_REPLACEFIRST", Insert::replace_first, 5},
};

// The door of a vehicle a target point names (door_point says which door each is), or none.
std::optional<DoorKind> door_of(std::int32_t point) {
    if (point == target_value("TARGET_ANY")) return DoorKind::any;
    if (point == target_value("TARGET_PASSENGERDOOR")) return DoorKind::passenger;
    if (point == target_value("TARGET_REARDOOR")) return DoorKind::rear;
    if (point == target_value("TARGET_EQUIPMENTDOOR")) return DoorKind::equipment;
    // Where the shears cut a wreck open, taken as its passenger door (chosen without evidence,
    // probe 32).
    if (point == target_value("TARGET_SHEARSDOOR")) return DoorKind::passenger;
    return std::nullopt;
}

// Whether a target point is one beside a person: where a doctor treats, a stretcher team lifts
// and an officer arrests (door_point places it).
std::optional<DoorKind> beside_person(std::int32_t point) {
    if (point == target_value("TARGET_TREATMENT")) return DoorKind::treat;
    if (point == target_value("TARGET_TOUCHPERSON") || point == target_value("TARGET_FOLLOW")) return DoorKind::touch;
    if (point == target_value("TARGET_LOADUP")) return DoorKind::load_up;
    return std::nullopt;
}

// The point a target point names on a target of a kind: where a person sprays a burning object or
// the flame it sprays at, a vehicle's door, beside a person, or beside a hydrant where a hose is
// joined to it (door_point places each).
std::optional<DoorKind> point_on(Kind kind, std::int32_t point) {
    if (kind == Kind::object || kind == Kind::house || kind == Kind::open_house || kind == Kind::vehicle) {
        if (point == target_value("TARGET_EXTINGUISH_PERSON") || point == target_value("TARGET_EXTINGUISH") || point == target_value("TARGET_ENGINE_EXTINGUISH")) return DoorKind::extinguish;
        if (point == target_value("TARGET_FLAME_EFFECT") || point == target_value("TARGET_ENGINE")) return DoorKind::flame;
    }
    if (kind == Kind::vehicle && point == target_value("TARGET_FREE_CONNECTOR")) return DoorKind::connector;
    if (kind == Kind::vehicle) return door_of(point);
    if (kind == Kind::person) return beside_person(point);
    if (kind == Kind::object && (point == target_value("TARGET_FREE_CONNECTOR") || point == target_value("TARGET_FIREHOSE_HOOKUP"))) return DoorKind::beside;
    // Where Data's Pull walks a person to take hold of an object.
    if (kind == Kind::object && point == target_value("TARGET_OBJECTSURFACE")) return DoorKind::surface;
    // Where one stands to work a switch, beside it (chosen without evidence).
    if (kind == Kind::object && point == target_value("TARGET_USE")) return DoorKind::beside;
    return std::nullopt;
}

// A vehicle type is its prototype's TaskType, the editor's TaskForce Vehicle Type. In Data each
// value is held by one kind of vehicle whose file names the constant (T08 item 3). No prototype
// holds VT_GANGSTER_GETAWAY: mission 6 gives it to its vans with SetVehicleRole, and it is taken
// as 28, the value no prototype holds (chosen without evidence, probe 49). VT_ALL_SQUAD_VEHICLES
// selects rather than names a type and is not registered.
constexpr std::pair<std::string_view, std::int32_t> vehicle_types[]{
    {"VT_NOSQUAD", 0},           {"VT_THW_FGRR_BKF", 1},          {"VT_THW_FGRB_BLF", 2},       {"VT_THW_FGRI_EKW", 3},        {"VT_FIREFIGHTERS_ASF", 4},
    {"VT_FIREFIGHTERS_DEKONP", 5}, {"VT_FIREFIGHTERS_DLK", 6},    {"VT_FIREFIGHTERS_RW", 7},    {"VT_FIREFIGHTERS_TLF", 8},    {"VT_FIREFIGHTERS_LF", 9},
    {"VT_FIREFIGHTERS_FLB", 10}, {"VT_FIREFIGHTERS_LPF", 11},     {"VT_FIREFIGHTERS_FMB", 12},  {"VT_FIREFIGHTERS_TFMB", 13},  {"VT_POLICE_SW", 14},
    {"VT_POLICE_MTW", 15},       {"VT_POLICE_PHC", 16},           {"VT_POLICE_STW", 17},        {"VT_POLICE_WAW", 18},         {"VT_POLICE_GETAWAY", 19},
    {"VT_AMBULANCE_ITW", 20},    {"VT_AMBULANCE_NEF", 21},        {"VT_AMBULANCE_RHC", 22},     {"VT_AMBULANCE_RHF", 23},      {"VT_AMBULANCE_RTW", 24},
    {"VT_TAXI", 25},             {"VT_BUS", 26},                  {"VT_DRIVERCAR", 27},         {"VT_GANGSTER_GETAWAY", 28},   {"VT_THW_FGRR_RL", 100},       {"VT_THW_FGRR_TRL", 101},
    {"VT_THW_FGRT_BH", 102},     {"VT_FIREFIGHTERS_GTF", 200},    {"VT_POLICE_GTW", 300},       {"VT_AMBULANCE_TRANSEVAC", 400},
};

// The kinds of squad member Data names three times over: its 13 personnel unit files, the crew of
// Specs/vehicles.xml and the PT_ values its EnterCar switches on, here as unit ID and PT_ name. No
// prototype field separates them. A person is of the kind whose unit file lists its prototype,
// by Data's unit IDs; any other person, the mods' own members among them, is PT_NOSQUAD (chosen
// without evidence, probe 30; T08 item 3 (c) gives what speaks for and against it). Each kind's
// place here is its value. The original gives 1 to the single paramedic and the rescue dog, a
// value no PT_ name the scripts use has; neither has a unit file, and both are PT_NOSQUAD here.
constexpr std::pair<std::string_view, std::string_view> person_types[]{
    {"", "PT_NOSQUAD"},
    {"", ""},
    {"ENGINEER", "PT_ENGINEER"},
    {"FIREFIGHTER", "PT_FIREFIGHTER_NORMAL"},
    {"FIREFIGHTERMASK", "PT_FIREFIGHTER_MASK"},
    {"FIREFIGHTERABC", "PT_FIREFIGHTER_ABC"},
    {"DIVER", "PT_DIVER"},
    {"SHOOTER", "PT_SHOOTER"},
    {"SHARP SHOOTER", "PT_SHARPSHOOTER"},
    {"PROFILER", "PT_PSYCHOLOGIST"},
    {"SCOUT", "PT_SCOUT"},
    {"POLICEMAN", "PT_POLICEMEN"},
    {"DOCTOR", "PT_DOCTOR"},
    {"PARAMEDICS", "PT_PARAMEDIC"},
    {"DOG LEADER", "PT_LEADERRESCUEDOG"},
};

// The scripts' OF_ names and their bits, which are those of the map's object flags: the ones T08
// items 3 (c) and 4 found from the maps alone, OF_BLOCKED, OF_PERSON_ENCLOSED, OF_CUTABLE,
// OF_COOLABLE and the eight OF_HAS_ bits, all have the value the original logged.
constexpr std::pair<std::string_view, std::uint32_t> object_flags[]{
    {"OF_ACCESSIBLE", 0x40},
    {"OF_BLOCKED", blocked_flag},
    {"OF_CARRYABLE_BY_BULLDOZER", 0x8000},
    {"OF_COOLABLE", 0x80},
    {"OF_CUTABLE", 0x200},
    {"OF_FLOTSAM", 0x1000},
    {"OF_HAS_CHAINSAW", holds(Tool::chainsaw)},
    {"OF_HAS_FIREAXE", holds(Tool::axe)},
    {"OF_HAS_FIRE_EXTINGUISHER", holds(Tool::extinguisher)},
    {"OF_HAS_FLASHGRENADE", holds(Tool::flash_grenade)},
    {"OF_HAS_HOSE", holds(Tool::hose)},
    {"OF_HAS_JUMPPAD", holds(Tool::jump_pad)},
    {"OF_HAS_ROADBLOCK", holds(Tool::road_block)},
    {"OF_HAS_SHEARS", holds(Tool::shears)},
    {"OF_HIDDEN", 0x2000},
    {"OF_PERSON_ENCLOSED", 0x1},
    {"OF_PULLABLE", 0x20},
    {"OF_RECOVERABLE", 0x800},
    {"OF_SHOOTABLE", 0x100},
    {"OF_TRANSPORTABLE", 0x10},
    {"OF_USABLE", 0x4},
    {"OF_USABLE_WITH_MEGAPHONE", 0x400},
};

// What a command's set-up asks of its target and of the map, with the values Em4.exe holds beside
// the names. The RESTRICT_ values that ask a flag of the target, each with its OF_ bit.
constexpr std::pair<std::string_view, std::pair<std::int32_t, std::uint32_t>> flag_restrictions[]{
    {"RESTRICT_LOCKED", {0x1, 0x2}},
    {"RESTRICT_USABLE", {0x2, 0x4}},
    {"RESTRICT_BULLDOZABLE", {0x4, 0x8}},
    {"RESTRICT_TRANSPORTABLE", {0x8, 0x10}},
    {"RESTRICT_ACCESSIBLE", {0x10, 0x40}},
    {"RESTRICT_COOLABLE", {0x20, 0x80}},
    {"RESTRICT_SHOOTABLE", {0x40, 0x100}},
    {"RESTRICT_CUTABLE", {0x80, 0x200}},
    {"RESTRICT_MEGAPHONE", {0x100, 0x400}},
    {"RESTRICT_RECOVERABLE", {0x200, 0x800}},
    {"RESTRICT_FLOTSAM", {0x400, 0x1000}},
    {"RESTRICT_CARRYABLE_BD", {0x1000, 0x8000}},
    {"RESTRICT_HASFIREEXT", {0x2000, holds(Tool::extinguisher)}},
    {"RESTRICT_HASSHEARS", {0x4000, holds(Tool::shears)}},
    {"RESTRICT_HASCHAINSAW", {0x8000, holds(Tool::chainsaw)}},
    {"RESTRICT_HASJUMPPAD", {0x10000, holds(Tool::jump_pad)}},
    {"RESTRICT_HASROADBLOCK", {0x20000, holds(Tool::road_block)}},
    {"RESTRICT_HASFLASHGRENADE", {0x40000, holds(Tool::flash_grenade)}},
    {"RESTRICT_HASFIREAXE", {0x80000, holds(Tool::axe)}},
    {"RESTRICT_HASFIREHOSE", {0x100000, holds(Tool::hose)}},
    {"RESTRICT_PULLABLE", {0x200000, 0x20}},
};
// Those that ask its state.
enum Restrict : std::int32_t {
    restrict_notdestroyed = 0x800,
    restrict_burning = 0x400000,
    restrict_notburning = 0x800000,
    restrict_linked = 0x1000000,
    restrict_notlinked = 0x2000000,
    restrict_injured = 0x4000000,
    restrict_notinjured = 0x8000000,
    restrict_arrested = 0x10000000,
    restrict_notarrested = 0x20000000,
    restrict_idle = 0x40000000,
};
constexpr std::pair<std::string_view, std::int32_t> state_restrictions[]{
    {"RESTRICT_NONE", 0},
    {"RESTRICT_NOTDESTROYED", restrict_notdestroyed},
    {"RESTRICT_BURNING", restrict_burning},
    {"RESTRICT_NOTBURNING", restrict_notburning},
    {"RESTRICT_LINKED", restrict_linked},
    {"RESTRICT_NOTLINKED", restrict_notlinked},
    {"RESTRICT_INJURED", restrict_injured},
    {"RESTRICT_NOTINJURED", restrict_notinjured},
    {"RESTRICT_ARRESTED", restrict_arrested},
    {"RESTRICT_NOTARRESTED", restrict_notarrested},
    {"RESTRICT_IDLE", restrict_idle},
    {"RESTRICT_SELFEXECUTE", std::numeric_limits<std::int32_t>::min()},
    {"RESTRICT2_NONE", 0},
    {"RESTRICT2_ISHYDRANT", 1},
    {"RESTRICT2_ISHYDRANTORSELF", 2},
    {"RESTRICT2_CANBEPICKEDUP", 4},
};
enum Exists : std::int32_t {
    exists_cutable = 0x1,
    exists_locked_house = 0x2,
    exists_jump_house = 0x4,
    exists_enclosed = 0x8,
    exists_connection = 0x10,
    exists_coolable = 0x20,
    exists_healthy = 0x40,
    exists_free_dlk = 0x80,
    exists_open_house = 0x100,
    exists_burning = 0x400,
    exists_pullable = 0x800,
    exists_repairable = 0x1000,
    exists_askable = 0x2000,
    exists_injured = 0x4000,
    exists_wounded_squad = 0x8000,
    exists_megaphone = 0x10000,
    exists_drowning = 0x20000,
};
constexpr std::pair<std::string_view, std::int32_t> existences[]{
    {"CPE_ALWAYS", -1},
    {"CPE_CUTABLE_OBJECTS", exists_cutable},
    {"CPE_LOCKED_HOUSE", exists_locked_house},
    {"CPE_HOUSE_FOR_JUMPPAD", exists_jump_house},
    {"CPE_CAR_W_ENCLOSED_PERSON", exists_enclosed},
    {"CPE_FREE_HOSE_CONNECTION", exists_connection},
    {"CPE_COOLABLE_OBJECTS", exists_coolable},
    {"CPE_NONIJURED_PERSON", exists_healthy},
    {"CPE_FREE_DLK", exists_free_dlk},
    {"CPE_ACCESSIBLE_HOUSE", exists_open_house},
    {"CPE_EXTINGUISHABLE_OBJECTS", exists_burning},
    {"CPE_OBJECTS_PULLABLE", exists_pullable},
    {"CPE_REPAIRABLE_CAR", exists_repairable},
    {"CPE_ASKABLE_PERSON", exists_askable},
    {"CPE_INJURED_PERSON", exists_injured},
    {"CPE_WOUNDED_SQUAD", exists_wounded_squad},
    {"CPE_USABLE_WM_OBJECTS", exists_megaphone},
    {"CPE_DROWNING_PERSONS", exists_drowning},
};
constexpr std::int32_t equipment_group = 100;
constexpr std::pair<std::string_view, std::int32_t> command_groups[]{
    {"CGROUP_DEFAULT", 0},     {"CGROUP_ARREST", 1},       {"CGROUP_FIREHOSE", 2},    {"CGROUP_CARRY_PERSON", 3}, {"CGROUP_PULLING", 4},        {"CGROUP_DLK_BASKET", 5},
    {"CGROUP_LIGHT", 6},       {"CGROUP_CANNON_WAW", 7},   {"CGROUP_DRAW_WEAPON", 8}, {"CGROUP_INSTALL", 9},      {"CGROUP_SEARCHLIGHT", 10},   {"CGROUP_SHIPDROP", 11},
    {"CGROUP_UNLOADVEHICLE", 12}, {"CGROUP_BUCKET", 13},   {"CGROUP_DOG", 14},        {"CGROUP_PICKUP", 15},      {"CGROUP_CRANE", 16},         {"CGROUP_GETEQUIPMENT", equipment_group},
};
enum HoseRule : std::int32_t { hose_needed = 1, hose_fails = 2 };

// The flag an OF_ value names. Throws HostError for a value no OF_ constant has.
const std::pair<std::string_view, std::uint32_t>& flag_of(std::int32_t value) {
    for (const auto& known : object_flags) {
        if (known.second == static_cast<std::uint32_t>(value)) return known;
    }
    throw HostError("flag " + std::to_string(value) + " is not an OF_* constant");
}

// The scripts' EQUIP_ names but EQUIP_NONE, each with its value and the tool it is where a vehicle
// or object can give it, else Tool::none: what persons hold otherwise, such as a TV camera, is
// not read from the maps and nothing here gives it. Those from 0x800 were not logged and take the
// free bits.
struct Equipment {
    std::string_view name;
    std::int32_t value;
    Tool tool;
};
constexpr Equipment equipment[]{
    {"EQUIP_FIRE_EXTINGUISHER", 0x1, Tool::extinguisher}, {"EQUIP_SHEARS", 0x2, Tool::shears},          {"EQUIP_CHAINSAW", 0x4, Tool::chainsaw},
    {"EQUIP_JUMPPAD", 0x8, Tool::jump_pad},               {"EQUIP_ROADBLOCK", 0x10, Tool::road_block},  {"EQUIP_FLASHGRENADE", 0x20, Tool::flash_grenade},
    {"EQUIP_PISTOL", 0x40, Tool::pistol},                 {"EQUIP_RIFLE", 0x80, Tool::rifle},           {"EQUIP_FIREHOSE", 0x100, Tool::hose},
    {"EQUIP_FIREAXE", 0x200, Tool::axe},                  {"EQUIP_EMERGENCY_CASE", 0x400, Tool::none},  {"EQUIP_BOTTLE", 0x800, Tool::none},
    {"EQUIP_DEALERCASE", 0x1000, Tool::none},             {"EQUIP_DUMMYRIFLE", 0x2000, Tool::dummy_rifle}, {"EQUIP_REDIRECTSIGN", 0x4000, Tool::none},
    {"EQUIP_STARTERFLAG", 0x8000, Tool::none},            {"EQUIP_THW_CASE", 0x10000, Tool::none},      {"EQUIP_TVCAMERA", 0x20000, Tool::none},
};

// The EQUIP_ value of a tool, 0 for none.
std::int32_t equip_value(Tool tool) {
    for (const Equipment& known : equipment) {
        if (tool != Tool::none && known.tool == tool) return known.value;
    }
    return 0;
}

// The tool an EQUIP_ value names. Throws HostError for a value no EQUIP_ constant has, or one this
// world has no tool for.
Tool tool_of(std::int32_t value) {
    if (value == 0) return Tool::none;
    for (const Equipment& known : equipment) {
        if (value != known.value) continue;
        if (known.tool == Tool::none) throw HostError(std::string(known.name) + " is nothing this world has: no vehicle or object gives it and no map's person holds it");
        return known.tool;
    }
    throw HostError("equipment " + std::to_string(value) + " is not an EQUIP_* constant");
}

// The engine's action names, which IsCurrentAction takes, for the actions this world has, in the
// order of Action::Type. Execute and delete owner end as they start; no script names them.
// Put in base and ending an aim have no name in the installed scripts or the recordings.
constexpr std::string_view action_names[]{"EActionMove", "EActionWait", "", "", "EActionEnterCar", "EActionLeaveCar", "EActionTurnTo", "EActionGetEquipment", "EActionRemoveEquipment", "EActionTreatPerson", "EActionLiftPerson", "EActionPutInCar", "EActionArrestPerson", "EActionUseEquipment", "EActionExtinguish", "EActionCool",
                                          "EActionShowHide", "", "EActionPickUp", "EActionDrop", "EActionUnloadPerson", "", "EActionPull", "EActionStopPulling", "EActionUsePath", "EActionNOP", "EActionInterruptAnim", "EActionShoot", "EActionPrepareAim", "", "EActionEquipWeapon", "EActionMoveToPoint", "EActionSwitchAnim", "EActionFightPerson", "EActionThrowStone", "EActionAppear", "EActionUse", "EActionEnterHouse", "EActionLeaveHouse", "EActionScout", "EActionThrow"};
static_assert(std::size(action_names) == static_cast<std::size_t>(Action::last_type) + 1);

// The names a mission's OnPreAction, OnPostAction and OnAbortAction receive, in the order of
// Action::Type: those IsCurrentAction takes, but EActionFindPath for a move and
// EActionExecuteCommand for an execute action, as the original passed them (inventory section 8,
// first probe run). A deleted owner hears nothing, and the original's names for putting in base,
// checking a connector and ending an aim are not known. Mission 11's OnPostAction names
// EActionMoveToPoint and reads its speed.
constexpr std::string_view callback_names[]{"EActionFindPath", "EActionWait", "EActionExecuteCommand", "", "EActionEnterCar", "EActionLeaveCar", "EActionTurnTo", "EActionGetEquipment", "EActionRemoveEquipment", "EActionTreatPerson", "EActionLiftPerson", "EActionPutInCar", "EActionArrestPerson", "EActionUseEquipment", "EActionExtinguish", "EActionCool",
                                            "EActionShowHide", "", "EActionPickUp", "EActionDrop", "EActionUnloadPerson", "", "EActionPull", "EActionStopPulling", "EActionUsePath", "EActionNOP", "EActionInterruptAnim", "EActionShoot", "EActionPrepareAim", "", "EActionEquipWeapon", "EActionMoveToPoint", "EActionSwitchAnim", "EActionFightPerson", "EActionThrowStone", "EActionAppear", "EActionUse", "EActionEnterHouse", "EActionLeaveHouse", "EActionScout", "EActionThrow"};
static_assert(std::size(callback_names) == std::size(action_names));

// Lists of persons a script holds, as GetPassengers returns them, are kept per world and shared
// when equal; a world that makes more distinct ones than this fails the call loudly.
constexpr std::size_t person_lists_per_world = 4096;
// Fire objects scripts hold, kept per world and shared when they name the same one. Lamod06's
// forest holds about 2,000; a world whose scripts name more than this fails the call loudly.
constexpr std::size_t fire_refs_per_world = 65536;

std::string root_label(const std::filesystem::path& root) {
    const std::filesystem::path name = root.filename().empty() ? root.parent_path().filename() : root.filename();
    return name.generic_string();
}

std::string number(double value) {
    char text[64];
    std::snprintf(text, sizeof text, "%.3f", value);
    return text;
}

// A float or double as its bits in hexadecimal, so that a capture holds the exact value.
std::string bits(float value) {
    char text[16];
    std::snprintf(text, sizeof text, "%08x", static_cast<unsigned>(std::bit_cast<std::uint32_t>(value)));
    return text;
}
std::string bits(double value) {
    char text[24];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<std::uint64_t>(value)));
    return text;
}
std::string bits(Vec3 point) { return bits(point[0]) + " " + bits(point[1]) + " " + bits(point[2]); }
std::string bits(const View& view) { return "at " + bits(view.eye) + " yaw " + bits(view.yaw) + " pitch " + bits(view.pitch) + " roll " + bits(view.roll); }

// The view from a height that looks at a point with the angles given, or that stands above it
// where it cannot look down at it.
View looking_at(Vec3 point, float height, float yaw, float pitch, float roll) {
    View view{.eye = {point[0], point[1], height}, .yaw = yaw, .pitch = pitch, .roll = roll};
    const float yaw_radians = yaw * std::numbers::pi_v<float> / 180, pitch_radians = pitch * std::numbers::pi_v<float> / 180;
    if (const float rise = height - point[2]; rise > 0 && std::sin(pitch_radians) > 0) {
        const float back = rise / std::tan(pitch_radians);
        view.eye[0] -= back * std::cos(yaw_radians);
        view.eye[1] -= back * std::sin(yaw_radians);
    }
    return view;
}

// A fire object's state as the capture writes it, once anything differs from a cold one.
void write_fire(std::string& out, const std::string& lead, const FireObject& fire) {
    if (fire.energy == 0 && fire.temperature == 0 && fire.fuel == 1 && !fire.burning && !fire.out && fire.active) return;
    out += lead + " energy " + bits(fire.energy) + " temperature " + bits(fire.temperature) + " fuel " + bits(static_cast<float>(fire.fuel)) + (fire.burning ? " burning" : fire.out ? " out" : "") +
           (fire.active ? "" : fire.resumes ? " off, to burn again" : " off") + "\n";
}
std::string hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "%08x", static_cast<unsigned>(value));
    return text;
}

// The most real time one frame catches up: 5 ticks at speed 1. Real time beyond it is dropped,
// so after a stall simulated time falls behind real time, and no tick is skipped or lengthened.
// The original's behaviour after a stall is not measured (T03); the bound is chosen.
constexpr std::chrono::nanoseconds catch_up = std::chrono::milliseconds(250);

// What scripts may set off at one tick boundary: commands issued, which run at that boundary and
// may issue more, and objects created. Without them a command that issues itself would hold the
// boundary forever. Chosen without evidence.
constexpr std::size_t commands_per_tick = 1024;
// Where an object a script created stands until it is placed, and where one taken off the map is.
constexpr Vec3 off_map{-65500, 65500, -65500};
constexpr std::size_t objects_per_tick = 1024;

// Thrown once a script has returned after an unload was asked for while it ran, to leave
// whatever the session was running; caught where that began (Session::State::guarded).
struct Unloading {};
}

// The windows of the HUD by the names to_text gives them.
constexpr std::pair<std::string_view, bool HudState::*> hud_windows[]{
    {"objectives", &HudState::objectives}, {"fire-department", &HudState::fire_department}, {"ambulance", &HudState::ambulance},
    {"equipment", &HudState::equipment},   {"aiming", &HudState::aiming},
};

std::string to_text(const HudState& hud) {
    std::string text;
    const auto add = [&](const std::string& part) { text += (text.empty() ? "" : ",") + part; };
    for (const auto& [name, open] : hud_windows) {
        if (hud.*open) add(std::string(name));
    }
    if (!hud.unit.empty()) add("unit=" + hud.unit);
    if (hud.crew != 0) add("crew=" + std::to_string(hud.crew));
    if (!hud.command.empty()) add("command=" + hud.command);
    return text.empty() ? "none" : text;
}

HudState read_hud(std::string_view text) {
    HudState hud;
    if (text == "none") return hud;
    for (const auto part : std::views::split(text, ',')) {
        const std::string_view word(part.begin(), part.end());
        const std::string_view value = word.substr(std::min(word.find('=') + 1, word.size()));
        if (const auto window = std::ranges::find(hud_windows, word, &std::pair<std::string_view, bool HudState::*>::first); window != std::end(hud_windows)) hud.*window->second = true;
        else if (word.starts_with("unit=")) hud.unit = value;
        else if (word.starts_with("command=")) hud.command = value;
        else if (!word.starts_with("crew=") || std::from_chars(value.data(), value.data() + value.size(), hud.crew).ec != std::errc()) {
            throw std::invalid_argument("the HUD shows no '" + std::string(word) + "'");
        }
    }
    return hud;
}

static void io(Archive& a, HudState& hud) {
    auto& [objectives, fire_department, ambulance, equipment, aiming, unit, crew, command] = hud;
    fields(a, objectives, fire_department, ambulance, equipment, aiming, unit, crew, command);
}

struct Session::State {
    jobs::Scheduler serial{0};  // For route jobs when the session is given no scheduler.
    std::vector<std::filesystem::path> roots;
    std::string map_name;  // As loaded, which a save names.
    content::GameStrings strings;  // The roots' English language files.
    World world;
    Entity floor{};  // What a click on the ground targets.
    Heights heights;

    script::Host host;
    std::unique_ptr<script::Runtime> runtime;
    std::vector<Load> loads;
    std::size_t loading = 0;  // The load whose constructors are running.
    std::vector<Command> commands;               // Every CommandScript part made, constructed or not.
    std::map<std::string, std::size_t> by_name;  // Lower-case name to the command that answers to it.
    std::vector<std::string> missions;           // Every MissionScript part made.
    std::optional<std::size_t> mission;          // The load holding the running mission.
    std::string mission_object;
    std::optional<Vec3> click;  // The floor point of the command being issued, or where its target stands.
    std::map<std::string, std::size_t> executed;
    std::vector<Presented> presented;
    std::int32_t sounds = 0;  // Sounds numbered by presentation calls that return int.
    std::vector<std::uint8_t> heard;  // By spawn number, the Harm a person was last seen in (listen).
    std::vector<std::uint8_t> sirens;  // By spawn number, whether a vehicle's siren was last heard on (listen).
    bool failed = false;
    // What a prototype file gives the objects made from it, read once.
    struct Prototype {
        std::vector<std::string> commands;
        std::vector<std::string> animations;  // The names its animations element lists.
        // A person's Role, a vehicle's TaskType, NumPassengers and NumTransports, and its doors.
        std::optional<std::int32_t> role, task_type;
        std::int32_t squad_type = 0;  // A person's department: 1 fire, 2 police, 3 ambulance, 4 TEC.
        std::int32_t passengers = 0, transports = 0;
        std::int32_t gender = 0, voice = 0;  // A person's Gender and Voice: the voice it answers and screams in.
        bool blue_lights = false;  // Whether a light of it is a blue one. Data's helicopters and two of its boats have none.
        std::uint32_t flags = 0;  // Its Flags, which an object made from it starts with.
        std::shared_ptr<const std::vector<Door>> doors, connectors;
        std::optional<content::MoverClass> mover;
        // The boxes that close the ground, whether its model's box does instead (blocks_whole), and
        // the terrain it makes of the ground it closes, its TerrainNameN.
        std::vector<content::RouterBox> boxes, physics;
        bool whole = false;
        std::string terrain;
        content::PhysicsMaterial physics_material;  // What its body falls with.
        // Its fire children, and the Material a person or vehicle feels heat by.
        std::vector<content::FireChild> fires;
        std::string material;
        // Why it gives no commands, no class, no router boxes, no physics boxes, or no fire.
        std::string error, class_error, box_error, physics_error, fire_error;
        bool told_commands = false, told_class = false, told_boxes = false, told_physics = false, told_fire = false;
        std::optional<std::uint32_t> shape;  // Its body's shape in the world's collision world.
        // Its ModelName, and whether that names a particle effect (isparticle 1); the effect once
        // read (effect_of), or why it could not be.
        std::string model;
        bool particle = false;
        std::optional<content::Effect> effect;
        std::string effect_error;
        // The IDs of the children under its Doors element, in the file's order: an open house's
        // doors.
        std::vector<std::int32_t> door_ids;
        // The first of them whose Door element has Entrance 1, or 0 if none has, and where it is
        // in the model.
        std::int32_t entrance_door = 0;
        Vec3 entrance{};
    };
    std::map<std::string, Prototype> prototypes;  // By logical path.
    // The .vmo files animations are read from, by logical path, null where none is found.
    std::map<std::string, std::shared_ptr<const content::VmoFile>> animation_files;
    // Seats of the vehicles Specs/vehicles.xml lists, by prototype in lower case: space, then
    // loadspace.
    std::map<std::string, std::pair<std::int32_t, std::int32_t>> spec_seats;
    // What Game::GetActors was asked for: a lower-case name, or the ACTOR_ bits of a type (types
    // nonzero). An ActorList's handle is an index here.
    struct ActorQuery {
        std::string name;
        std::int32_t types = 0;
        bool operator==(const ActorQuery&) const = default;
    };
    std::vector<ActorQuery> actor_lists;
    // Lists of persons as scripts were given them. A PersonList's handle is an index here.
    std::vector<std::vector<Handle>> person_lists;
    // Lists of objects as scripts were given them, as the selection. A GameObjectList's handle is
    // an index here.
    std::vector<std::vector<Handle>> object_lists;

    // A command issued and not yet run: a click on the floor or an object. A command a script
    // issues with Game::ExecuteCommand or an execute action is one too, run at once (scripted).
    struct Order {
        std::int64_t due_ms = 0;  // The tick boundary it runs at.
        std::uint64_t number = 0;  // In the order issued.
        std::string command;
        Entity caller{};
        std::string caller_label;  // For the trace, should the caller or target be deleted first.
        Entity target{};
        std::string target_label;
        std::optional<Vec3> point;  // Where the floor was clicked.
        std::int32_t child = 0;
        bool scripted = false;
        // A selection the player makes, by the objects' names, or an order given to each object
        // selected when it runs.
        bool selects = false, to_selection = false;
        std::vector<std::string> names;
        // A call made, by its number, or the arrival of its unit.
        std::uint32_t call = 0;
        bool arrives = false;
        // The player sending the caller home, cancelling its orders, or cancelling a call by its
        // number; or the harness setting the caller burning, as the scripts' Burn does.
        bool homes = false, clears = false, burns = false;
        std::uint32_t cancels = 0;
        // The player switching the caller's blue lights.
        bool toggles_lights = false;
        // A caller or target that no object was named when the order was given, as a called unit
        // that has not arrived: looked up when it runs.
        std::string caller_name, target_name;
        // The player's view, or the player's jump to the entry point.
        std::optional<View> view;
        bool enters = false;
        // What the HUD shows from then on, or the player's answer to the mission's question.
        std::optional<HudState> hud;
        std::optional<bool> answer;
    };
    std::vector<Order> pending;

    // The unit files of the roots, as the vehicle browser offers them (read_units), and what this
    // map is: a campaign mission of Specs/campaign.xml by its index, or freeplay.
    struct UnitFile {
        std::string logical;
        bool vehicle = false;
        content::Unit unit;
    };
    std::vector<UnitFile> units;
    // Each lower-case prototype a personnel unit file lists, with the ID of the first file to list
    // it in read order: what makes a person of a kind (person_types).
    std::map<std::string, std::string> kinds;
    bool freeplay = true;
    bool tutorial = false;
    std::uint32_t mission_index = 0;
    // What scripts are told the HUD shows; the question the mission asks the player, a game string,
    // empty once it is answered, and whether the last answer was yes; and when the supervisor's
    // comments so far have all been spoken.
    HudState hud;
    std::string notice;
    bool agreed = false;
    std::int64_t comments_end_ms = 0;
    // In freeplay, how many vehicles of each prototype the base holds, by lower-case prototype.
    std::map<std::string, std::int32_t> base;
    // Freeplay's events, once the harness has started them (Session::start_freeplay).
    std::optional<Freeplay> generator;
    // A unit called to a point: made at its tick boundary, when it is charged; travelling to its
    // entry point; arrived there with its vehicle; or refused or cancelled.
    struct Call {
        enum class Stage : std::uint8_t { ordered, refused, travelling, arrived, cancelled };
        std::uint32_t number = 0;  // From 1, in the order called.
        std::string unit;  // As called.
        bool meets = false;  // It stops at the meeting point, which is its target once made.
        std::optional<std::vector<std::string>> chosen;  // The crew's unit IDs, if not the default.
        std::string id;    // As its unit file names it, which names the vehicle.
        Vec3 target{};
        Stage stage = Stage::ordered;
        std::int64_t arrives_ms = -1;
        std::int64_t charged = 0;
        std::string prototype;
        content::E4mEntryExit entry{};
        std::int32_t space = 0, loadspace = 0, speed = 0;
        std::vector<std::pair<std::string, std::string>> crew;  // Each member's prototype and unit ID.
        Entity vehicle{};
    };
    std::vector<Call> calls;  // By due time, then in the order issued.
    std::uint64_t next_order = 0;
    // What scripts have set off at the boundary counted_ms, toward commands_per_tick and
    // objects_per_tick.
    std::int64_t counted_ms = -1;
    std::size_t issued = 0, created = 0;
    bool paused = false;
    int speed = 1;  // Ticks per tick of real time,
    double script_speed = 1;  // times this, which scripts set.
    std::chrono::nanoseconds owed{};  // Simulated time due that no tick has run yet.
    // Above 0 while the session runs something that can run scripts. An unload asked for then
    // waits for the script running to return.
    int running = 0;
    bool unload_asked = false;
    bool asking = false;  // While answer runs a script.
    std::function<void(std::string_view, const HostCall&)> on_call;

    TypeId actor = 0, game_object = 0, person = 0, vehicle = 0, command_script = 0, mission_script = 0, vector = 0, move_result = 0;
    // A virtual object, whose handle indexes the navigation's areas, and lists of actors and persons.
    TypeId virtual_object = 0, actor_list = 0, person_list = 0, object_list = 0;
    // A trigger and a path as an ActorList holds them: handles indexing the world's triggers and
    // the navigation's paths.
    TypeId trigger_actor = 0, path_actor = 0;
    // A fire object, whose handle indexes fire_refs, and a list of the map's fire objects by name,
    // whose handle indexes fire_lists.
    TypeId fire_object = 0, fire_object_list = 0;
    std::vector<FireRef> fire_refs;
    std::map<std::tuple<std::uint64_t, std::uint32_t, bool>, std::uint32_t> fire_ref_index;
    std::vector<std::string> fire_lists;  // Lower case.
    // A path as scripts hold it, whose handle indexes the navigation's paths, and lists of paths
    // and vehicles: a PathList's handle indexes path_lists, a VehicleList's object_lists.
    TypeId path_class = 0, path_list = 0, vehicle_list = 0, open_house = 0, open_house_list = 0;
    std::vector<std::string> path_lists;  // Lower case.
    // What the mission's OnPreAction, OnPostAction and OnAbortAction receive.
    TypeId action_callback = 0;
    // How the mission ended, by what its GetMissionState returned. Once it has ended no tick runs.
    Outcome outcome = Outcome::running;
    // Whether the mission's Update and GetMissionState are called: not once its Start failed.
    bool updates = false;
    // The map's scoring table and the money the mission began with, which a success is scored by
    // (score_mission), and its score in whole percent once it has succeeded.
    content::E4mScoring scoring;
    std::int64_t start_money = 0;
    std::optional<std::int32_t> score;
    // The score of each campaign mission that has succeeded, by index, kept across worlds.
    std::map<std::uint32_t, std::int32_t> progress;
    // What GetSuccessComment receives.
    TypeId mission_scoring = 0;

    void register_host();
    // The host calls the campaign missions after mission 01 make (T09).
    void register_mission_host();
    void load_world(std::vector<std::filesystem::path> search, const content::E4mMap& map, std::string_view map_name);
    void unload_world();
    void queue(Order order);
    void run(const Order& order);
    // The objects named so, compared without case, or "#<map ID>", in spawn order.
    std::vector<Entity> objects_named(std::string_view name) const;
    // Looks up the caller and target an order names that matched nothing when it was given.
    // Returns false, traced, if either does not match one object now.
    bool resolve(Order& order);
    Order order_to(std::string_view name, std::int64_t due);
    void run_commands();
    void tick();
    // For capture: what a handle names, and a script value.
    std::string target(const Handle& handle) const;
    void write(std::string& out, const Value& value) const;

    void add(const std::string& signature, std::function<Value(HostCall&)> function) {
        host.add(signature, [this, signature, function = std::move(function)](HostCall& call) {
            if (asking) return function(call);
            ++executed[signature];
            if (on_call) on_call(signature, call);
            return function(call);
        });
    }

    // Leaves what the session is running if an unload was asked for. Called only where no
    // script is running.
    void checkpoint() const {
        if (unload_asked) throw Unloading{};
    }

    // Runs work that can run scripts. An unload asked for meanwhile happens once the script
    // running has returned, and the work stops there: nothing after that callback runs.
    template <typename Work>
    void guarded(Work&& work) {
        ++running;
        try {
            work();
        } catch (const Unloading&) {
        } catch (...) {
            --running;
            throw;
        }
        --running;
        if (running == 0 && unload_asked) unload_world();
    }

    TypeId type_of(Kind kind) const {
        switch (kind) {
        case Kind::floor: return actor;
        case Kind::person: return person;
        case Kind::vehicle: return vehicle;
        case Kind::open_house: return open_house;
        default: return game_object;
        }
    }
    // Command and mission parts are numbered per world; their handles carry the world's
    // generation, so that one kept from an unloaded world matches nothing.
    std::uint32_t part_generation() const { return static_cast<std::uint32_t>(world.generation); }
    Kind kind(Entity entity) const { return world.registry.get<Identity>(entity).kind; }
    // The handle is the identifier, as its slot and its version.
    script::Object handle_of(Entity entity) const {
        const TypeId type = type_of(kind(entity));
        return {type, Handle{type, static_cast<std::uint32_t>(entt::to_entity(entity)), entt::to_version(entity)}};
    }
    static Entity entity_of(const Handle& handle) { return entt::entt_traits<Entity>::construct(handle.index, handle.generation); }
    // The world object a handle names. The runtime has checked that a non-null one is alive.
    Entity object_at(const Handle& handle, std::string_view what) const {
        if (handle.type == 0) throw HostError(std::string(what) + " is null");
        if (handle.type == command_script || handle.type == mission_script) throw HostError(std::string(what) + " is a script object, not a world object");
        if (handle.type == virtual_object || handle.type == trigger_actor || handle.type == path_actor || handle.type == actor_list || handle.type == person_list ||
            handle.type == object_list || handle.type == fire_object || handle.type == fire_object_list || handle.type == path_class || handle.type == path_list ||
            handle.type == vehicle_list || handle.type == open_house_list) {
            throw HostError(std::string(what) + " is not an object on the map");
        }
        return entity_of(handle);
    }
    // A world object a handle names that is not the floor.
    Entity placed_at(const Handle& handle, std::string_view what) const {
        const Entity entity = object_at(handle, what);
        if (kind(entity) == Kind::floor) throw HostError(std::string(what) + " is the floor");
        return entity;
    }
    // The vehicle a handle names, with its cabin.
    Entity vehicle_at(const Handle& handle, std::string_view what) const {
        const Entity entity = placed_at(handle, what);
        if (kind(entity) != Kind::vehicle || !world.registry.all_of<Cabin>(entity)) throw HostError(label(world, entity) + " is not a vehicle");
        return entity;
    }
    // A list of persons as a script value, shared with an equal list made before.
    Value list_of(const std::vector<Entity>& persons) {
        std::vector<Handle> handles;
        for (const Entity entity : persons) handles.push_back(handle_of(entity).handle);
        auto found = std::ranges::find(person_lists, handles);
        if (found == person_lists.end()) {
            if (person_lists.size() == person_lists_per_world) throw HostError("more than " + std::to_string(person_lists_per_world) + " different lists of persons in one world");
            found = person_lists.insert(person_lists.end(), std::move(handles));
        }
        const auto index = static_cast<std::uint32_t>(found - person_lists.begin());
        return script::Object{person_list, Handle{person_list, index, part_generation()}};
    }
    // A list of objects as a script value, shared with an equal list made before.
    Value object_list_of(const std::vector<Entity>& objects) {
        std::vector<Handle> handles;
        for (const Entity entity : objects) handles.push_back(handle_of(entity).handle);
        auto found = std::ranges::find(object_lists, handles);
        if (found == object_lists.end()) {
            if (object_lists.size() == person_lists_per_world) throw HostError("more than " + std::to_string(person_lists_per_world) + " different lists of objects in one world");
            found = object_lists.insert(object_lists.end(), std::move(handles));
        }
        const auto index = static_cast<std::uint32_t>(found - object_lists.begin());
        return script::Object{object_list, Handle{object_list, index, part_generation()}};
    }
    // Whether a person or vehicle made from a prototype is the player's to select: a person whose
    // Role is ROLE_SQUAD, and a vehicle whose TaskType is a squad vehicle's, every VT_ value but
    // VT_NOSQUAD, VT_TAXI, VT_BUS, VT_DRIVERCAR and VT_GANGSTER_GETAWAY. The manual has the player
    // select emergency vehicles and squad members; which others the original lets the player
    // select is not known (chosen, probe 31).
    bool squad(const std::string& logical, Kind kind) {
        const Prototype& read = prototype_of(logical);
        if (kind == Kind::person) return read.role == 2;
        if (kind != Kind::vehicle || !read.task_type) return false;
        return squad_type(*read.task_type);
    }
    static bool squad_type(std::int32_t type) {
        return type != 0 && type != 25 && type != 26 && type != 27 && type != 28 && std::ranges::any_of(vehicle_types, [&](const auto& named) { return named.second == type; });
    }
    // Whether a person or vehicle is of the squad now: a person whose role, as GetRole answers it,
    // is ROLE_SQUAD; a vehicle whose type, as GetVehicleType answers it, is a squad vehicle's.
    bool squad_now(Entity entity) {
        if (const Traits* traits = world.registry.try_get<Traits>(entity)) return traits->role == 2;
        if (kind(entity) != Kind::vehicle) return false;
        if (const Cabin* cabin = world.registry.try_get<Cabin>(entity); cabin && cabin->role) return squad_type(*cabin->role);
        return squad(world.registry.get<Identity>(entity).prototype, Kind::vehicle);
    }
    // The department of a person or vehicle in lower case: the folder under Units/Personnel or
    // Units/Vehicles of the first unit file of its kind to list its prototype, as person_type
    // finds its kind. Data's files lie in Ambulance, Fire Department, Police and TEC. Empty where
    // no file lists it.
    std::string department(Entity entity) const {
        const bool vehicle = kind(entity) == Kind::vehicle;
        const std::string prototype = lower(world.registry.get<Identity>(entity).prototype);
        for (const UnitFile& file : units) {
            if (file.vehicle != vehicle || !std::ranges::any_of(file.unit.listed, [&](const std::string& listed) { return lower(listed) == prototype; })) continue;
            const std::string path = lower(file.logical);
            const std::size_t units_at = path.find("units/");
            const std::size_t start = path.find('/', units_at + 6) + 1;
            return path.substr(start, path.find('/', start) - start);
        }
        return {};
    }
    // A member of the squad from the police's unit files (department).
    bool police_squad(Entity entity) { return squad_now(entity) && department(entity) == "police"; }
    // A fire object as a script value, sharing its handle with every earlier value naming it.
    Value fire_value(const FireRef& ref) {
        const auto key = std::tuple(static_cast<std::uint64_t>(ref.entity), ref.index, ref.loose);
        auto found = fire_ref_index.find(key);
        if (found == fire_ref_index.end()) {
            if (fire_refs.size() == fire_refs_per_world) throw HostError("more than " + std::to_string(fire_refs_per_world) + " fire objects named by scripts in one world");
            found = fire_ref_index.emplace(key, static_cast<std::uint32_t>(fire_refs.size())).first;
            fire_refs.push_back(ref);
        }
        return script::Object{fire_object, Handle{fire_object, found->second, part_generation()}};
    }
    // The fire object a FireObject names. The runtime has checked that a non-null one is alive.
    const FireRef& fire_ref_at(const Handle& handle, std::string_view what) const {
        if (handle.type == 0) throw HostError(std::string(what) + " is null");
        if (handle.type != fire_object) throw HostError(std::string(what) + " is not a fire object");
        return fire_refs.at(handle.index);
    }
    // The index of an object's fire object named so, compared without case: the first of its
    // prototype's fire children of that name (chosen without evidence, probe 35).
    std::optional<std::uint32_t> fire_child_named(Entity entity, std::string_view name) {
        const Fire* fire = world.registry.try_get<Fire>(entity);
        if (!fire) return std::nullopt;
        const std::vector<content::FireChild>& children = prototype_of(world.registry.get<Identity>(entity).prototype).fires;
        for (std::size_t i = 0; i < children.size() && i < fire->objects.size(); ++i) {
            if (lower(children[i].name) == lower(name)) return static_cast<std::uint32_t>(i);
        }
        return std::nullopt;
    }
    // The map's own fire objects of a name, compared without case, in the map's order.
    std::vector<std::uint32_t> loose_named(std::string_view name) const {
        std::vector<std::uint32_t> found;
        for (std::size_t i = 0; i < world.loose_fires.size(); ++i) {
            if (lower(world.loose_fires[i].first) == lower(name)) found.push_back(static_cast<std::uint32_t>(i));
        }
        return found;
    }
    // A list of the objects on the map whose names a test keeps, in spawn order; the floor is in
    // none.
    template <typename Keep>
    Value objects_where(Keep&& keep) {
        std::vector<Entity> found;
        for (const Entity entity : world.spawned) {
            if (entity != floor && keep(world.registry.get<Identity>(entity))) found.push_back(entity);
        }
        return object_list_of(found);
    }
    // A free position for an object near a point, within radius in x and y: the first of a square
    // grid of points round it, half the radius apart, nearest first and then from the largest y,
    // that lies on the walkable ground of its kind (the persons' mesh for a person, the vehicles'
    // for anything else), moved onto it within the object's walking radius, where no person or
    // vehicle outside a vehicle overlaps it, each taken as a circle of its walking radius. Without
    // a mesh every point is ground. In the third probe run a car found none within 10 of a parked
    // one, 100 along y within 100 of it and 500 along y within 1,000; the grid's other points are
    // chosen.
    std::optional<Vec3> free_position(Entity entity, Vec3 wanted, double radius) {
        const bool person_like = kind(entity) == Kind::person;
        const double own = person_like ? person_agent.radius : vehicle_agent.radius;
        const double step = radius / 2;
        const int n = radius > 0 ? 2 : 0;
        std::vector<std::tuple<double, int, int>> candidates;
        for (int j = -n; j <= n; ++j) {
            for (int i = -n; i <= n; ++i) {
                const double dx = i * step;
                const double dy = j * step;
                const double xx = dx * dx;
                const double yy = dy * dy;
                const double d2 = xx + yy;
                const double r2 = radius * radius;
                if (d2 <= r2) candidates.emplace_back(d2, -j, i);
            }
        }
        std::ranges::sort(candidates);
        const WalkMesh* mesh = !world.navigation ? nullptr : person_like ? world.navigation->persons.get() : world.navigation->vehicles.get();
        for (const auto& [d2, down, i] : candidates) {
            const double along_x = i * step;
            const double along_y = -down * step;
            const double x = wanted[0] + along_x;
            const double y = wanted[1] + along_y;
            Vec3 point{static_cast<float>(x), static_cast<float>(y), wanted[2]};
            if (mesh) {
                const std::optional<Vec3> on = nearest_walkable(heights, *mesh, point, static_cast<float>(std::min(step / 2, own)), 400);
                if (!on) continue;
                point = *on;
                const double ex = static_cast<double>(point[0]) - wanted[0];
                const double ey = static_cast<double>(point[1]) - wanted[1];
                const double exx = ex * ex;
                const double eyy = ey * ey;
                const double e2 = exx + eyy;
                if (e2 > radius * radius) continue;
            } else {
                point[2] = ground(point[0], point[1]);
            }
            const bool taken = std::ranges::any_of(world.spawned, [&](Entity other) {
                const Kind of = kind(other);
                if (other == entity || (of != Kind::person && of != Kind::vehicle) || world.registry.all_of<Inside>(other)) return false;
                const Vec3 at = world.registry.get<Position>(other).value;
                const double ox = static_cast<double>(at[0]) - point[0];
                const double oy = static_cast<double>(at[1]) - point[1];
                const double oxx = ox * ox;
                const double oyy = oy * oy;
                const double o2 = oxx + oyy;
                const double reach = own + (of == Kind::person ? person_agent.radius : vehicle_agent.radius);
                return o2 < reach * reach;
            });
            if (!taken) return point;
        }
        return std::nullopt;
    }
    // The persons a PersonList holds; a null list is empty.
    const std::vector<Handle>& persons_in(const HostCall& call) const {
        static const std::vector<Handle> none;
        const Handle handle = std::get<script::Object>(call.self).handle;
        return handle.type == 0 ? none : person_lists.at(handle.index);
    }
    // What an ActorList holds: every actor of its name, compared without case. On the original a
    // name gave a trigger, a virtual object, a path or a placed object (inventory section 8, first
    // probe run); persons and vehicles are actors by GetType and are listed too. The order of
    // kinds sharing a name was not observed and is chosen: virtual objects, the map's own fire
    // objects (missions 18 and d03 reach theirs so), triggers and paths, each in the map's order,
    // then objects in spawn order, the map's by their IDs, as the original lists objects.
    // A list of a type holds the virtual objects and paths, in the map's order, then the objects
    // whose kind's ACTOR_ bit it has.
    std::vector<Handle> listed(const HostCall& call) {
        const ActorQuery& query = actor_lists.at(std::get<script::Object>(call.self).handle.index);
        const std::string& name = query.name;
        std::vector<Handle> actors;
        if (query.types != 0) {
            for (std::uint32_t i = 0; world.navigation && (query.types & actor_virtual) && i < world.navigation->areas.size(); ++i) actors.push_back({virtual_object, i, part_generation()});
            for (std::uint32_t i = 0; world.navigation && (query.types & actor_path) && i < world.navigation->paths.size(); ++i) actors.push_back({path_actor, i, part_generation()});
            for (const Entity entity : world.spawned) {
                if (entity != floor && (query.types & actor_flag(kind(entity)))) actors.push_back(handle_of(entity).handle);
            }
            return actors;
        }
        for (std::uint32_t i = 0; world.navigation && i < world.navigation->areas.size(); ++i) {
            if (lower(world.navigation->areas[i].name) == name) actors.push_back({virtual_object, i, part_generation()});
        }
        for (const std::uint32_t fire : loose_named(name)) actors.push_back(std::get<script::Object>(fire_value({Entity{}, fire, true})).handle);
        for (std::uint32_t i = 0; i < world.triggers.size(); ++i) {
            if (lower(world.triggers[i].name) == name) actors.push_back({trigger_actor, i, part_generation()});
        }
        for (std::uint32_t i = 0; world.navigation && i < world.navigation->paths.size(); ++i) {
            if (lower(world.navigation->paths[i].name) == name) actors.push_back({path_actor, i, part_generation()});
        }
        if (const auto named = world.names.find(name); named != world.names.end()) {
            for (const Entity entity : named->second) {
                if (entity != floor) actors.push_back(handle_of(entity).handle);
            }
        }
        return actors;
    }
    // The map's paths of a lower-case name, compared without case, in the map's order.
    std::vector<std::uint32_t> paths_named(std::string_view name) const {
        std::vector<std::uint32_t> found;
        for (std::uint32_t i = 0; world.navigation && i < world.navigation->paths.size(); ++i) {
            if (lower(world.navigation->paths[i].name) == name) found.push_back(i);
        }
        return found;
    }
    // An ActorList of a name, shared with the lists made of it before.
    Value actor_list_of(std::string_view text, std::int32_t types = 0) {
        const ActorQuery query{lower(text), types};
        auto found = std::ranges::find(actor_lists, query);
        if (found == actor_lists.end()) found = actor_lists.insert(actor_lists.end(), query);
        const auto index = static_cast<std::uint32_t>(found - actor_lists.begin());
        return script::Object{actor_list, Handle{actor_list, index, part_generation()}};
    }
    Entity self(const HostCall& call) const { return object_at(std::get<script::Object>(call.self).handle, "the object"); }
    Command& command(const HostCall& call) { return commands.at(std::get<script::Object>(call.self).handle.index); }

    Value make_vector(const HostCall& call, Vec3 point) const {
        Value made = call.record(vector);
        auto& fields = std::get<script::Record>(made).store->slots;
        for (std::size_t i = 0; i < 3; ++i) fields[i] = point[i];
        return made;
    }
    static Vec3 point_of(const Value& value) {
        const auto& fields = std::get<script::Record>(value).store->slots;
        return {std::get<float>(fields[0]), std::get<float>(fields[1]), std::get<float>(fields[2])};
    }
    // Keeps a presentation call for the sound player (presented()), with its receiver and its
    // text, numbers, truth values and Vectors.
    Presented& keep(std::string name, const HostCall& call) {
        Presented& made = presented.emplace_back(Presented{.ms = world.now_ms, .call = std::move(name)});
        if (std::holds_alternative<script::Object>(call.self)) made.object = self(call);
        for (const Value& argument : call.arguments) {
            auto& kept = made.arguments.emplace_back();
            if (const auto* x = std::get_if<bool>(&argument)) kept = *x;
            else if (const auto* x = std::get_if<std::int32_t>(&argument)) kept = *x;
            else if (const auto* x = std::get_if<float>(&argument)) kept = *x;
            else if (const auto* x = std::get_if<double>(&argument)) kept = static_cast<float>(*x);
            else if (const auto* s = std::get_if<script::String>(&argument); s && s->chars) kept = s->chars->text;
            else if (const auto* r = std::get_if<script::Record>(&argument);
                     r && r->store->slots.size() == 3 && std::ranges::all_of(r->store->slots, [](const Value& v) { return std::holds_alternative<float>(v); })) {
                kept = point_of(argument);
            }
        }
        return made;
    }

    // Sounds the engine plays without a script call, reported to the sound player the same way,
    // under names no script function has (Presented). Nothing in the world changes.
    //
    // A unit answers an order, as Specs/audiocommands.xml lists the command, in the voice of a
    // person's prototype's Gender and Voice; a vehicle in its first passenger's, or with none its
    // own prototype's, which has neither (chosen without evidence, probe 51).
    void acknowledge(std::string_view command, Entity unit) {
        Entity speaker = unit;
        if (kind(unit) == Kind::vehicle) {
            if (const auto* cabin = world.registry.try_get<Cabin>(unit); cabin && !cabin->passengers.empty()) speaker = cabin->passengers.front();
        }
        acknowledge(command, world.registry.get<Identity>(speaker).prototype, unit);
    }
    void acknowledge(std::string_view command, const std::string& prototype, std::optional<Entity> unit) {
        const Prototype& read = prototype_of(prototype);
        presented.push_back(Presented{.ms = world.now_ms, .call = "acknowledge", .arguments = {std::string(command), read.gender, read.voice}, .object = unit});
    }
    // A vehicle sounds its siren while it drives with its blue lights on, and stands with the lights
    // alone (chosen without evidence, probe 51). The executable holds
    // "mod:Audio/FX/sirens/Emsiren01.wav" to 05 among its vehicle code beside EnableBlueLights,
    // and LA Mod, which plays its own sirens, replaces 01 to 04 with silent files. Which of the
    // five a vehicle sounds no file says; every vehicle sounds the first (chosen without evidence,
    // probe 51). It is looked for at the end of each tick, with the screams.
    static constexpr std::string_view siren_file = "mod:Audio/FX/sirens/Emsiren01.wav";
    // A person screams once for each of these it comes to be, by the reasons of
    // Specs/audioscreams.xml, looked for at the end of each tick. An injury screams by its cause:
    // shot for a shot, collapse for a freeplay casualty, else injured. Em4.exe's person code holds
    // the reasons shot and collapse beside the animations becomeshot and becomeunconsc, and the
    // freeplay casualties collapse where they stand (chosen without evidence, probe 51). The world
    // has no event for the others: contamination, push and zombie.
    enum Harm : std::uint8_t { harm_injured = 1, harm_dead = 2, harm_treated = 4, harm_carried = 8, harm_fleeing = 16 };
    void listen(bool loud = true) {
        for (const Entity entity : world.spawned) {
            if (alive(world, entity) && kind(entity) == Kind::vehicle) {
                const std::uint64_t spawn = world.registry.get<Identity>(entity).spawn;
                if (spawn >= sirens.size()) sirens.resize(spawn + 1);
                // Between two moves the next one is first in the queue and has not started yet. A
                // return to base puts the lights out as it starts.
                const auto* actions = world.registry.try_get<Actions>(entity);
                const bool drives = moving(world, entity) || (actions && actions->queue.front().type == Action::Type::move && !actions->queue.front().home);
                const bool on = drives && lights_on(world, entity, true);
                if (on == static_cast<bool>(sirens[spawn])) continue;
                sirens[spawn] = on;
                if (loud) {
                    presented.push_back(Presented{.ms = world.now_ms, .call = "siren", .arguments = {std::string(siren_file), on, world.registry.get<Position>(entity).value},
                                                  .object = entity});
                }
                continue;
            }
            if (!alive(world, entity) || kind(entity) != Kind::person) continue;
            const auto* traits = world.registry.try_get<Traits>(entity);
            if (!traits) continue;
            const auto* held = world.registry.try_get<Held>(entity);
            const auto* escape = world.registry.try_get<EscapePath>(entity);
            const std::uint8_t now = (traits->injured ? harm_injured : 0) | (traits->dead ? harm_dead : 0) | (traits->classified ? harm_treated : 0) |
                                     (held && !held->arrested ? harm_carried : 0) | (escape && escape->fleeing ? harm_fleeing : 0);
            const std::uint64_t spawn = world.registry.get<Identity>(entity).spawn;
            if (spawn >= heard.size()) heard.resize(spawn + 1);
            const std::uint8_t fresh = now & ~heard[spawn];
            heard[spawn] = now;
            if (!loud || !fresh) continue;
            // One scream at a time, the gravest (chosen, probe 51).
            const char* reason = fresh & harm_dead ? "death" : fresh & harm_injured ? (traits->injury == Injury::shot ? "shot" : traits->injury == Injury::collapse ? "collapse" : "injured") : fresh & harm_carried ? "carried" : fresh & harm_treated ? "treated" : "flee";
            const Prototype& read = prototype_of(world.registry.get<Identity>(entity).prototype);
            presented.push_back(Presented{.ms = world.now_ms, .call = "scream", .arguments = {std::string(reason), read.gender, read.voice, world.registry.get<Position>(entity).value}, .object = entity});
        }
    }

    static Insert insertion(std::int32_t mode) {
        for (const auto& [name, insert, value] : insertions) {
            if (value == mode) return insert;
        }
        throw HostError("insertion mode " + std::to_string(mode) + " is not an ACTION_* constant");
    }

    float ground(float x, float y) const { return ground_height(heights, x, y); }

    // Where scripts read an object to be: a person carried, enclosed or inside a vehicle off the
    // map, where the original keeps what it takes off it.
    Vec3 position_of(Entity entity) const {
        const Held* held = world.registry.try_get<Held>(entity);
        if ((held && !held->arrested) || world.registry.all_of<Inside>(entity) || enclosing(world, entity)) return off_map;
        return world.registry.get<Position>(entity).value;
    }

    // Where a person or vehicle put at a point stands: on the ground, if the point lies within
    // ground_snap of it, as the original's stood a unit below where scripts and the map put them.
    Vec3 on_ground(Kind kind, Vec3 at) const {
        if ((kind != Kind::person && kind != Kind::vehicle) || heights.values.empty()) return at;
        const float z = ground(at[0], at[1]);
        if (std::abs(at[2] - z) <= ground_snap) at[2] = z;
        return at;
    }

    void report(const script::RuntimeError& error) {
        const std::string text = error.what();
        for (std::size_t start = 0; start < text.size();) {
            const std::size_t end = std::min(text.find('\n', start), text.size());
            note(world, "error " + text.substr(start, end - start));
            start = end + 1;
        }
    }

    std::string describe(const Value& value) const {
        if (std::holds_alternative<std::monostate>(value)) return "";
        if (const auto* x = std::get_if<bool>(&value)) return *x ? " = true" : " = false";
        if (const auto* x = std::get_if<std::int32_t>(&value)) return " = " + std::to_string(*x);
        if (const auto* x = std::get_if<float>(&value)) return " = " + number(*x);
        if (const auto* x = std::get_if<double>(&value)) return " = " + number(*x);
        if (const auto* x = std::get_if<script::String>(&value)) return x->chars ? " = '" + x->chars->text + "'" : " = null";
        return " = (value)";
    }

    // Undoes what the callback that began at begin(world) changed, also the commands it issued.
    std::size_t undo(std::uint64_t first_order, std::tuple<std::int64_t, std::size_t, std::size_t> counts) {
        std::size_t undone = rollback(world);
        undone += std::erase_if(pending, [&](const Order& order) { return order.number >= first_order; });
        std::tie(counted_ms, issued, created) = counts;
        return undone;
    }

    // How long the supervisor speaks a comment: as long as its video, or not at all if no root holds one.
    std::int64_t comment_ms(std::string_view name) const {
        try {
            return content::read_logical(roots, "mod:Lang/en/Supervisor/" + std::string(name) + ".mpg", [](const std::vector<std::byte>& bytes) { return content::video_ms(bytes); });
        } catch (const content::Error&) {
            return 0;
        }
    }

    // Runs one callback. A script error ends it, with every function it was in, and is traced; what
    // it did before the error stays, as on the original (inventory section 8, third probe run),
    // and the run goes on. The actions it pushed start in the next tick.
    std::optional<Value> callback(std::size_t load, const std::string& object, const std::string& method, std::vector<Value> arguments, const std::string& shown) {
        const std::string name = object + "::" + method;
        note(world, "enter " + name + "(" + shown + ") [load " + std::to_string(load + 1) + "]");
        begin(world);
        const std::uint64_t first_order = next_order;
        const auto counts = std::tuple(counted_ms, issued, created);
        std::optional<Value> result;
        try {
            result = runtime->call(*loads[load].module, object, method, arguments);
            commit(world);
            note(world, "return " + name + describe(*result));
        } catch (const script::RuntimeError& error) {
            commit(world);
            report(error);
            failed = true;
        } catch (...) {
            undo(first_order, counts);
            throw;
        }
        checkpoint();
        return result;
    }

    // Asks a command's CheckPossible, CheckGroupVisibility or CheckTarget between ticks, for the
    // HUD: the command's priority after a yes, or none for a no or a script error.
    std::optional<std::int32_t> answer(std::size_t index, const char* method, const std::vector<Value>& arguments) {
        const Command kept = commands[index];
        const std::optional<Value> result = ask_quietly(kept.load, kept.name, method, arguments);
        const auto* yes = result ? std::get_if<bool>(&*result) : nullptr;
        const auto* whole = result ? std::get_if<std::int32_t>(&*result) : nullptr;
        const std::int32_t priority = commands[index].priority;
        commands[index] = kept;
        return (yes ? *yes : whole && *whole != 0) ? std::optional(priority) : std::nullopt;
    }

    // Calls a script between ticks, for the HUD: what it returns, or none for a script error. What it
    // does is undone, the script's variables and the numbers it gave out with the rest, and none of
    // it is traced or counted, so a run whose HUD asks is the same run.
    std::optional<Value> ask_quietly(std::size_t load, const std::string& object, const char* method, const std::vector<Value>& arguments) {
        script::Module* const module = loads[load].module.get();
        const script::Module* const read = module;
        const script::Image variables = runtime->image({&read, 1});
        const std::uint64_t first_order = next_order;
        const auto counts = std::tuple(counted_ms, issued, created);
        const auto numbers = std::tuple(world.next_spawn, world.next_id, world.next_action, world.next_timer);
        const std::size_t lines = world.trace.size(), calls_made = presented.size(), harmed = world.harmed.size();
        const std::array<std::size_t, 6> lists{actor_lists.size(), person_lists.size(), object_lists.size(), path_lists.size(), fire_lists.size(), fire_refs.size()};
        const std::int32_t sound = sounds;
        const bool had_failed = failed;
        ++running;
        asking = true;
        begin(world);
        std::optional<Value> result;
        try {
            result = runtime->call(*module, object, method, arguments);
        } catch (const script::RuntimeError&) {
        }
        undo(first_order, counts);
        asking = false;
        --running;
        next_order = first_order;
        std::tie(world.next_spawn, world.next_id, world.next_action, world.next_timer) = numbers;
        world.trace.resize(lines);
        presented.resize(calls_made);
        world.harmed.resize(harmed);
        actor_lists.resize(lists[0]);
        person_lists.resize(lists[1]);
        object_lists.resize(lists[2]);
        path_lists.resize(lists[3]);
        fire_lists.resize(lists[4]);
        std::erase_if(fire_ref_index, [&](const auto& known) { return known.second >= lists[5]; });
        fire_refs.resize(lists[5]);
        sounds = sound;
        failed = had_failed;
        runtime->restore({&module, 1}, variables);
        return result;
    }

    // What the map holds of the CPE_ bits. Which house has a locked door or a place for a jump pad,
    // and who can be asked, is not kept, so those always count.
    std::int32_t existing() {
        std::int32_t found = exists_locked_house | exists_jump_house | exists_askable;
        const auto add_if = [&](bool is, std::int32_t bit) {
            if (is) found |= bit;
        };
        for (const Entity entity : world.spawned) {
            if (entity == floor || world.registry.all_of<Inside>(entity)) continue;
            const Kind of = kind(entity);
            const Flags* flags = world.registry.try_get<Flags>(entity);
            const std::uint32_t bits = flags ? flags->bits : 0;
            add_if(bits & 0x200, exists_cutable);
            add_if(bits & 0x80, exists_coolable);
            add_if(bits & 0x20, exists_pullable);
            add_if(bits & 0x400, exists_megaphone);
            add_if(of == Kind::open_house && bits & 0x40, exists_open_house);
            add_if(encloses(world, entity), exists_enclosed);
            add_if(burning(entity), exists_burning);
            add_if(hydrant(world, entity) && !world.registry.all_of<Hose>(entity), exists_connection);
            if (const Cabin* cabin = world.registry.try_get<Cabin>(entity); cabin && !cabin->destroyed) {
                add_if(connector_free(world, entity), exists_connection);
                add_if(cabin->energy < cabin->max_energy, exists_repairable);
                add_if((cabin->role ? *cabin->role : cabin->type) == 6, exists_free_dlk);
            }
            if (const Traits* traits = world.registry.try_get<Traits>(entity); traits && of == Kind::person && !traits->dead) {
                add_if(traits->injured, exists_injured);
                add_if(!traits->injured && traits->role != 2 && traits->role != 5, exists_healthy);
                add_if(traits->role == 2 && !traits->injured && traits->health < world.max_life, exists_wounded_squad);
                add_if(traits->role == 4, exists_drowning);
            }
        }
        return found;
    }
    // As the scripts' IsBurning answers.
    bool burning(Entity entity) const {
        const Cabin* cabin = world.registry.try_get<Cabin>(entity);
        return burns(world, entity) || (cabin && cabin->smoking);
    }

    // Whether a unit could take a command at all: what its set-up asks of the unit and the map, then
    // its CheckPossible. exist is what existing found. The rules for equipment and hoses are those
    // of the CheckPossible bodies Data's scripts keep commented out beside the set-up calls.
    bool possible(std::size_t index, Entity unit, std::int32_t exist) {
        const Command& command = commands[index];
        if (command.possible_callers != 0 && !(command.possible_callers & actor_flag(kind(unit)))) return false;
        if (command.possible_exists != 0 && !(command.possible_exists & exist)) return false;
        if (const Traits* traits = world.registry.try_get<Traits>(unit); traits && kind(unit) == Kind::person) {
            const bool joined = world.registry.all_of<Hose>(unit);
            const std::int32_t held = equip_value(traits->tool);
            if (command.possible_equipment && (*command.possible_equipment == 0 ? held != 0 : !(*command.possible_equipment & held))) return false;
            if (command.hose == hose_fails && joined) return false;
            if (command.hose == hose_needed && traits->tool == Tool::hose && !joined) return false;
            if (command.giver != 0) {
                if (holds(traits->tool) == static_cast<std::uint32_t>(command.giver) || joined || world.registry.any_of<Holding, Pulling>(unit)) return false;
            }
        }
        if (command.giver != 0 && std::ranges::none_of(world.spawned, [&](Entity entity) {
                const Flags* flags = world.registry.try_get<Flags>(entity);
                const Cabin* cabin = world.registry.try_get<Cabin>(entity);
                return flags && (flags->bits & static_cast<std::uint32_t>(command.giver)) && !(cabin && cabin->destroyed);
            })) {
            return false;
        }
        if (!loads[command.load].module->defines(command.name, "CheckPossible")) return true;
        return answer(index, "CheckPossible", {handle_of(unit)}).has_value();
    }

    // Whether a target is as a command's restrictions ask. The flags are asked of objects, houses
    // and vehicles alone: Data's Shoot restricts its target to shootable ones and is given persons,
    // who have no such flag.
    bool unrestricted(const Command& command, Entity unit, Entity target) {
        const auto asks = [&](std::int32_t bit) { return (command.restrictions & bit) != 0; };
        if (kind(target) != Kind::person && target != floor) {
            const Flags* flags = world.registry.try_get<Flags>(target);
            for (const auto& [name, restriction] : flag_restrictions) {
                if (asks(restriction.first) && !(flags && (flags->bits & restriction.second))) return false;
            }
        }
        const Cabin* cabin = world.registry.try_get<Cabin>(target);
        if (asks(restrict_notdestroyed) && cabin && cabin->destroyed) return false;
        if (asks(restrict_burning) && !burning(target)) return false;
        if (asks(restrict_notburning) && burning(target)) return false;
        if (asks(restrict_idle) && world.registry.all_of<Actions>(target)) return false;
        if (const Traits* traits = world.registry.try_get<Traits>(target); traits && kind(target) == Kind::person) {
            const bool harmed = traits->injured || traits->dead, linked = world.registry.any_of<Holding, Held>(target);
            if (asks(restrict_injured) && !harmed) return false;
            if (asks(restrict_notinjured) && harmed) return false;
            if (asks(restrict_arrested) && !traits->arrested) return false;
            if (asks(restrict_notarrested) && traits->arrested) return false;
            if (asks(restrict_linked) && !linked) return false;
            if (asks(restrict_notlinked) && linked) return false;
        }
        if (command.restrictions2 & 1 && kind(target) == Kind::object && !hydrant(world, target)) return false;
        if (command.restrictions2 & 2 && kind(target) == Kind::object && !hydrant(world, target)) return false;
        return command.restrictions2 & 2 && kind(target) == Kind::person ? target == unit : true;
    }

    // A command's priority if it takes a click on the target, or on the floor at a point, for the
    // unit; none if not.
    std::optional<std::int32_t> taken(std::size_t index, Entity unit, const std::variant<Entity, Vec3>& target) {
        const Command& command = commands[index];
        const Entity entity = std::holds_alternative<Entity>(target) ? std::get<Entity>(target) : floor;
        if (!(command.valid_targets & actor_flag(kind(entity))) || !unrestricted(command, unit, entity)) return std::nullopt;
        if (!loads[command.load].module->defines(command.name, "CheckTarget")) return command.priority;
        const Vec3* point = std::get_if<Vec3>(&target);
        click = point ? *point : world.registry.get<Position>(entity).value;
        const std::optional<std::int32_t> priority = answer(index, "CheckTarget", {handle_of(unit), handle_of(entity), std::int32_t{0}});
        click.reset();
        return priority;
    }

    // The commands the bar shows: each the unit holds and no script disabled, but those of one
    // group share a place, where the first shows whose CheckGroupVisibility answers yes. Without one
    // the group's leader shows if it defines none itself, as LA's VcmdBuyFBI, and else nothing: LA
    // hides what it keeps on units as marks, its Dummy commands, by a group and no answer. Those of
    // CGROUP_GETEQUIPMENT are the equipment menu's. One not possible now shows disabled: every
    // command of Data and LA has an icon for it, and Em4.exe names Stop's (chosen otherwise).
    std::vector<Offer> offered(Entity unit) {
        std::vector<Offer> out;
        const auto* held = alive(world, unit) ? world.registry.try_get<Commands>(unit) : nullptr;
        if (!held) return out;
        std::vector<std::size_t> holds_now;
        for (const std::string& name : held->names) {
            const auto found = by_name.find(lower(name));
            if (found != by_name.end() && !std::ranges::contains(held->disabled, lower(name)) && !std::ranges::contains(holds_now, found->second)) holds_now.push_back(found->second);
        }
        const std::int32_t exist = existing();
        std::vector<std::int32_t> placed;
        for (const std::size_t held_command : holds_now) {
            const std::int32_t group = commands[held_command].group;
            std::size_t shown = held_command;
            if (group != 0 && group != equipment_group) {
                if (std::ranges::contains(placed, group)) continue;
                placed.push_back(group);
                const auto visible = std::ranges::find_if(holds_now, [&](std::size_t index) {
                    return commands[index].group == group && loads[commands[index].load].module->defines(commands[index].name, "CheckGroupVisibility") &&
                           answer(index, "CheckGroupVisibility", {handle_of(unit)});
                });
                const auto leader = visible != holds_now.end() ? visible : std::ranges::find_if(holds_now, [&](std::size_t index) {
                    return commands[index].group == group && commands[index].group_leader && !loads[commands[index].load].module->defines(commands[index].name, "CheckGroupVisibility");
                });
                if (leader == holds_now.end()) continue;
                shown = *leader;
            }
            out.push_back({.command = shown, .possible = possible(shown, unit, exist), .equipment = group == equipment_group});
        }
        return out;
    }

    // Asks the mission something while a script may be running: inside a callback the call is part
    // of it, as on the original, except that an error in it ends it alone. What the original does
    // after such an error was not observed.
    std::optional<Value> ask(const std::string& method, std::vector<Value> arguments, const std::string& shown) {
        if (!world.journal) return callback(*mission, mission_object, method, std::move(arguments), shown);
        const std::string name = mission_object + "::" + method;
        note(world, "enter " + name + "(" + shown + ") [load " + std::to_string(*mission + 1) + "]");
        try {
            std::optional<Value> result = runtime->call(*loads[*mission].module, mission_object, method, arguments);
            note(world, "return " + name + describe(*result));
            return result;
        } catch (const script::RuntimeError& error) {
            report(error);
            failed = true;
            return std::nullopt;
        }
    }

    // Blows an object up, unless the mission's OnExplode answers false, which leaves it as it was.
    void blow_up(Entity entity, std::string_view how) {
        if (mission && loads[*mission].module->defines(mission_object, "OnExplode")) {
            const std::optional<Value> result = ask("OnExplode", {handle_of(entity)}, label(world, entity));
            const auto* answer = result ? std::get_if<bool>(&*result) : nullptr;
            if (answer && !*answer) {
                note(world, "explode " + label(world, entity) + " (" + std::string(how) + "): the mission stops it");
                return;
            }
            if (!alive(world, entity)) return;
        }
        explode(world, entity, how);
    }

    // The smoke of smoking vehicles rises, and one that has reached the tenth level blows up.
    void smoke() {
        const std::vector<Entity> pass = world.spawned;
        for (const Entity entity : pass) {
            Cabin* cabin = alive(world, entity) ? world.registry.try_get<Cabin>(entity) : nullptr;
            if (!cabin || !cabin->smoking || cabin->destroyed || cabin->smoke_level_s <= 0) continue;
            cabin->smoke_level += static_cast<float>(world.step_ms) / 1000 / cabin->smoke_level_s;
            if (cabin->smoke_level < 9.999f) continue;
            cabin->smoking = false;
            blow_up(entity, "its smoke reached the last level");
        }
    }

    // Gives an entity an action. The mission hears of the action it aborts or ends inside the
    // push, as on the original.
    void push(World&, Entity entity, Insert mode, Action action) {
        const std::size_t before = world.action_events.size();
        game::push(world, entity, mode, std::move(action));
        if (!mission || world.action_events.size() == before) return;
        const std::vector<ActionEvent> events(world.action_events.begin() + static_cast<std::ptrdiff_t>(before), world.action_events.end());
        world.action_events.resize(before);
        for (const ActionEvent& event : events) tell_action(event);
    }

    // Counts one more of what scripts set off at this boundary, or fails the call past the bound.
    void count(std::size_t& counter, std::size_t bound, const char* what) {
        if (counted_ms != world.now_ms) {
            counted_ms = world.now_ms;
            issued = created = 0;
        }
        if (counter == bound) throw HostError("more than " + std::to_string(bound) + " " + what + " by scripts at one tick boundary");
        ++counter;
    }

    // A command a script issues runs at once, inside the call, as on the original: from
    // Game::ExecuteCommand inside the callback issuing it, from an execute action inside the action.
    // The target may have been deleted, as an execute action's can be while it waits, so its
    // label is given: the command is then dropped.
    void issue_scripted(std::string_view command, Entity caller, Entity target, const std::string& target_label, std::int32_t child) {
        count(issued, commands_per_tick, "commands issued");
        run({.due_ms = world.now_ms, .number = 0, .command = std::string(command), .caller = caller, .caller_label = label(world, caller), .target = target,
             .target_label = target_label, .point = {}, .child = child, .scripted = true});
    }

    // A vehicle prototype's doors: each child under Doors with its Door element's ActionType. Its own
    // model hangs from its hinge along y, x pointing out: as on the original, a person stands before
    // the middle of the leaf.
    std::vector<Door> doors_of(const content::E4pElement& root) {
        std::vector<Door> doors;
        for (const content::E4pElement& group : root.children) {
            if (group.name != "Doors") continue;
            for (const content::E4pElement& child : group.children) {
                if (child.name != "Child") continue;
                Door door{-1, {real_attribute(child, "PosX"), real_attribute(child, "PosY"), real_attribute(child, "PosZ")}, {}};
                for (const content::E4pElement& part : child.children) {
                    if (part.name == "Door") door.action = integer_attribute(part, "ActionType").value_or(-1);
                }
                const std::optional<std::array<float, 9>> rotation = rotation_of(child);
                const content::E4pValue* file = child.attribute("Filename");
                if (rotation && file && std::holds_alternative<std::string>(*file)) {
                    door.out = facing_of(*rotation);
                    if (const std::optional<content::RouterBox> box = box_of(prototype_of(std::get<std::string>(*file)))) {
                        const double middle = box->centre[1];
                        const double along_x = (*rotation)[1] * middle, along_y = (*rotation)[4] * middle;
                        door.position[0] = static_cast<float>(door.position[0] + along_x);
                        door.position[1] = static_cast<float>(door.position[1] + along_y);
                    }
                }
                doors.push_back(door);
            }
        }
        return doors;
    }

    Prototype& prototype_of(const std::string& logical) {
        auto [found, added] = prototypes.try_emplace(logical);
        if (added) {
            Prototype& read = found->second;
            try {
                const content::E4pFile file = content::read_e4p(content::read_file(content::find_logical(roots, logical)));
                collect_commands(file.root, "", read.commands);
                read.role = integer_attribute(file.root, "Role");
                read.squad_type = integer_attribute(file.root, "SquadType").value_or(0);
                read.task_type = integer_attribute(file.root, "TaskType");
                read.passengers = integer_attribute(file.root, "NumPassengers").value_or(0);
                read.transports = integer_attribute(file.root, "NumTransports").value_or(0);
                read.gender = integer_attribute(file.root, "Gender").value_or(0);
                read.voice = integer_attribute(file.root, "Voice").value_or(0);
                read.flags = static_cast<std::uint32_t>(integer_attribute(file.root, "Flags").value_or(0));
                read.doors = std::make_shared<const std::vector<Door>>(doors_of(file.root));
                if (const content::E4pValue* model = file.root.attribute("ModelName"); model && std::holds_alternative<std::string>(*model)) read.model = std::get<std::string>(*model);
                read.particle = integer_attribute(file.root, "isparticle").value_or(0) == 1;
                for (const content::E4pElement& group : file.root.children) {
                    if (group.name == "lights") {
                        read.blue_lights = std::ranges::any_of(group.children, [](const content::E4pElement& light) {
                            return light.name == "light" && integer_attribute(light, "lighttype") == static_cast<std::int32_t>(content::LightType::blue);
                        });
                    }
                    if (group.name != "Doors") continue;
                    for (const content::E4pElement& child : group.children) {
                        if (child.name != "Child") continue;
                        const std::int32_t id = integer_attribute(child, "ID").value_or(-1);
                        read.door_ids.push_back(id);
                        const bool entrance = std::ranges::any_of(child.children, [](const content::E4pElement& door) { return door.name == "Door" && integer_attribute(door, "Entrance") == 1; });
                        if (!entrance || read.entrance_door != 0) continue;
                        read.entrance_door = id;
                        read.entrance = {real_attribute(child, "PosX"), real_attribute(child, "PosY"), real_attribute(child, "PosZ")};
                    }
                }
                if (std::vector<Door> connectors = connectors_of(file.root); !connectors.empty()) read.connectors = std::make_shared<const std::vector<Door>>(std::move(connectors));
                for (const content::E4pElement& group : file.root.children) {
                    if (group.name != "animations") continue;
                    for (const content::E4pElement& animation : group.children) {
                        const content::E4pValue* name = animation.attribute("name");
                        if (animation.name == "animation" && name && std::holds_alternative<std::string>(*name)) read.animations.push_back(std::get<std::string>(*name));
                    }
                }
                try {
                    read.mover = content::mover_class(file);
                } catch (const content::Error& error) {
                    read.class_error = error.what();
                }
                read.whole = content::blocks_whole(file);
                if (const content::E4pValue* terrain = file.root.attribute("TerrainNameN"); terrain && std::holds_alternative<std::string>(*terrain)) {
                    read.terrain = std::get<std::string>(*terrain);
                }
                try {
                    read.boxes = content::router_boxes(file);
                } catch (const content::Error& error) {
                    read.box_error = error.what();
                }
                try {
                    read.physics = content::physics_boxes(file);
                    read.physics_material = content::physics_material(file);
                } catch (const content::Error& error) {
                    read.physics_error = error.what();
                }
                try {
                    read.fires = content::fire_children(file);
                } catch (const content::Error& error) {
                    read.fire_error = error.what();
                }
                if (const content::E4pValue* material = file.root.attribute("Material"); material && std::holds_alternative<std::string>(*material)) {
                    read.material = std::get<std::string>(*material);
                }
            } catch (const content::Error& error) {
                read.error = read.class_error = read.box_error = read.physics_error = read.fire_error = error.what();
            }
        }
        return found->second;
    }

    // The particle effect an object's prototype names, read once. Fails for an object whose
    // prototype is no particle effect or whose effect cannot be read.
    const content::Effect& effect_of(Entity entity) {
        Prototype& read = prototype_of(world.registry.get<Identity>(entity).prototype);
        if (!read.particle) throw HostError(label(world, entity) + " is no particle effect");
        if (!read.effect && read.effect_error.empty()) {
            try {
                read.effect = content::read_logical(roots, content::effect_logical(read.model), [](std::vector<std::byte> bytes) { return content::read_effect(bytes); });
            } catch (const content::Error& error) {
                read.effect_error = error.what();
            }
        }
        if (!read.effect) throw HostError("the particle effect of " + label(world, entity) + " cannot be read: " + read.effect_error);
        return *read.effect;
    }

    // A .vmo file of animations, read once; null if no root holds it.
    const content::VmoFile* animation_file(const std::string& logical) {
        auto [found, added] = animation_files.try_emplace(logical);
        if (added) {
            std::filesystem::path file;
            try {
                file = content::find_logical(roots, logical);
            } catch (const content::Error&) {
                return nullptr;
            }
            try {
                found->second = std::make_shared<const content::VmoFile>(content::reading(logical, [&] { return content::read_vmo(content::read_file(file)); }));
            } catch (const content::Error& error) {
                animation_files.erase(found);
                throw HostError(error.what());
            }
        }
        return found->second.get();
    }

    // How long an object plays an animation once: the sum of its frames' times in the .vmo file
    // beside its prototype's model, else in the set persons with the adult skeleton share, names
    // compared without case. Specs/animationinfo.xml gives every animation of the adult set a speed
    // of 1.0, so the times are taken as they are; that an action lasts that long is chosen without
    // evidence (probe 50). Fails for an animation neither holds.
    std::int64_t animation_ms(Entity entity, std::string_view name) {
        const Prototype& read = prototype_of(world.registry.get<Identity>(entity).prototype);
        std::vector<std::string> files;
        if (const std::size_t dot = read.model.rfind('.'); dot != std::string::npos) files.push_back(read.model.substr(0, dot) + ".vmo");
        if (kind(entity) == Kind::person) files.emplace_back(content::adult_animations);
        const std::string wanted = lower(name);
        for (const std::string& logical : files) {
            const content::VmoFile* animations = animation_file(logical);
            if (!animations) continue;
            for (const content::VmoAnimation& animation : animations->animations) {
                if (lower(animation.name) == wanted) return std::accumulate(animation.times.begin(), animation.times.end(), std::int64_t{0});
            }
        }
        throw HostError(label(world, entity) + " has no animation '" + std::string(name) + "'");
    }

    // What an object made from a prototype holds: the prototype's E4P commands.
    const std::vector<std::string>& commands_of(const std::string& logical) {
        Prototype& read = prototype_of(logical);
        if (!read.error.empty() && !read.told_commands) note(world, "prototype " + logical + " gives no commands: " + read.error);
        read.told_commands = true;
        return read.commands;
    }

    // The class of mover a prototype's TerrainClass gives. A vehicle whose prototype gives none
    // is a car and a person a civilian (chosen without evidence).
    content::MoverClass class_of(const std::string& logical, Kind kind) {
        Prototype& read = prototype_of(logical);
        if (read.mover) return *read.mover;
        const content::MoverClass fallback = kind == Kind::vehicle ? content::MoverClass::car : content::MoverClass::civilian;
        if (!read.told_class) note(world, "prototype " + logical + " gives no terrain class: " + read.class_error + "; it moves as class " + std::to_string(static_cast<int>(fallback)));
        read.told_class = true;
        return fallback;
    }

    // The vehicles Specs/vehicles.xml lists and the seats it gives them. Data alone holds the file,
    // and a map loads without it.
    void read_vehicle_spec() {
        spec_seats.clear();
        std::filesystem::path file;
        try {
            file = content::find_logical(roots, "mod:Specs/vehicles.xml");
        } catch (const content::Error&) {
            return;
        }
        try {
            const content::XmlElement spec = content::read_xml(content::read_file(file));
            for (const content::XmlElement& group : spec.children) {
                for (const content::XmlElement& entry : group.children) {
                    const std::string* prototype = entry.attribute("prototype");
                    if (entry.name != "vehicle" || !prototype) continue;
                    const auto seats = [&](std::string_view name) {
                        const std::string* value = entry.attribute(name);
                        return value ? std::atoi(value->c_str()) : 0;
                    };
                    spec_seats.try_emplace(lower(*prototype), seats("space"), seats("loadspace"));
                }
            }
        } catch (const content::Error& error) {
            note(world, std::string("vehicle spec not read: ") + error.what());
        }
    }

    // A vehicle's seats and doors as its prototype gives them, NumPassengers and NumTransports. One
    // a script creates has these, as on the original, where an RTW, an RW and a DLK had no seat
    // until SetMaxPassengers gave them some. Specs/vehicles.xml gives seats for the 29 vehicles it
    // lists, whose prototypes in Data mostly hold none: a called one has its unit's, and one placed
    // on a map takes them here too (chosen without evidence, probe 30).
    // The kind of entry and exit point a vehicle uses, by its class: sea for boats and ships, air
    // for aircraft, ground otherwise.
    static content::VehicleKind gate_kind(const Prototype& read) {
        const content::MoverClass mover = read.mover.value_or(content::MoverClass::car);
        if (mover == content::MoverClass::boat || mover == content::MoverClass::ship) return content::VehicleKind::sea;
        return mover == content::MoverClass::airplane ? content::VehicleKind::air : content::VehicleKind::ground;
    }

    Cabin cabin_of(const std::string& logical) {
        const Prototype& read = prototype_of(logical);
        Cabin cabin{read.passengers, read.transports, false, gate_kind(read), read.task_type.value_or(0), read.doors, {}, {}, read.connectors, {}};
        // As the original's created vehicles went (Cabin::top_speed).
        if (read.physics_material.mass > 0) cabin.top_speed = std::min(1482000 / read.physics_material.mass, 750.0f);
        return cabin;
    }

    // The materials of the first root that holds Specs/materials.xml: Data's, BH's or MT's (LA Mod
    // and South Central ship none). A map loads without it, and then nothing burns.
    // A game string's name for the trace, quoted, followed by its text if a language file has it.
    std::string game_text(std::string_view name) const {
        const std::string* text = strings.find(name);
        return "'" + std::string(name) + "'" + (text ? " \"" + *text + "\"" : "");
    }

    void read_materials() {
        std::filesystem::path file;
        try {
            file = content::find_logical(roots, "mod:Specs/materials.xml");
        } catch (const content::Error&) {
            return;
        }
        try {
            world.materials = content::read_materials(content::read_file(file));
        } catch (const content::Error& error) {
            note(world, std::string("materials not read: ") + error.what());
            return;
        }
        for (std::size_t i = 0; i < world.materials.size(); ++i) world.material_names.emplace(lower(world.materials[i].name), static_cast<std::int32_t>(i));
    }

    // An object's fire objects, its prototype's fire children placed at rotation, and the heat a
    // vehicle feels by its prototype's Material. A fire child naming a material no file
    // defines never burns; that is told once a prototype.
    void give_fire(Entity entity, Kind kind, const std::string& logical, const std::array<float, 9>& rotation) {
        Prototype& read = prototype_of(logical);
        if (!read.told_fire && !read.fire_error.empty() && read.error.empty()) note(world, "prototype " + logical + " gives no fire: " + read.fire_error);
        if (!read.fires.empty()) {
            Fire fire = make_fire(world, read.fires, rotation);
            for (std::size_t i = 0; !read.told_fire && i < fire.objects.size(); ++i) {
                const std::string& material = read.fires[i].material;
                if (fire.objects[i].material < 0 && !material.empty() && lower(material) != "none") {
                    note(world, "prototype " + logical + ": fire child " + std::to_string(read.fires[i].id) + " names material '" + material + "', which no materials file defines");
                }
            }
            world.registry.emplace<Fire>(entity, std::move(fire));
        }
        read.told_fire = true;
        if (kind == Kind::vehicle && !read.material.empty()) {
            if (const std::int32_t material = material_index(world, read.material); material >= 0) world.registry.emplace<Heat>(entity, Heat{material, 0});
        }
    }

    // The box round a prototype's model, or none if it has none or it cannot be read, which
    // box_error then says.
    std::optional<content::RouterBox> box_of(Prototype& read) {
        if (read.model.empty()) return std::nullopt;
        try {
            return content::model_box(content::read_logical(roots, read.model, [](std::vector<std::byte> bytes) { return content::read_v3o(bytes); }));
        } catch (const content::Error& error) {
            read.box_error = error.what();
            return std::nullopt;
        }
    }

    // The boxes a prototype closes the ground with: those its router collisions name, or its
    // model's. None if it cannot be read.
    const std::vector<content::RouterBox>& boxes_of(const std::string& logical) {
        Prototype& read = prototype_of(logical);
        if (read.told_boxes) return read.boxes;
        read.told_boxes = true;
        if (read.whole && !read.particle) {
            if (const std::optional<content::RouterBox> box = box_of(read)) read.boxes.push_back(*box);
        }
        if (!read.box_error.empty()) note(world, "prototype " + logical + " gives no router boxes: " + read.box_error);
        return read.boxes;
    }

    // The shape of the body an object of a prototype gets, if any. A person is an upright cylinder
    // with the persons' walking radius and height: persons' physics is kept in another file or is
    // a ragdoll. A stretcher team, one person 140 units long, is a box as long and high as its model
    // and as wide as that cylinder. A vehicle is its physics boxes, or without any a cylinder with
    // the vehicles' walking radius and height. Any other object is its physics boxes, or has no
    // body (both chosen without evidence, probe 27).
    std::optional<std::uint32_t> person_shape, vehicle_shape;
    std::optional<std::uint32_t> shape_for(const std::string& logical, Kind kind) {
        if (kind == Kind::person) {
            if (const auto unit = kinds.find(lower(logical)); unit != kinds.end() && lower(unit->second) == "paramedics") {
                Prototype& team = prototype_of(logical);
                if (!team.shape) {
                    if (std::optional<content::RouterBox> box = box_of(team)) {
                        box->half[1] = person_agent.radius;
                        team.shape = world.collision->shape({{*box}, 0, 0});
                    }
                }
                if (team.shape) return team.shape;
            }
            if (!person_shape) person_shape = world.collision->shape({{}, person_agent.radius, person_agent.height});
            return person_shape;
        }
        Prototype& read = prototype_of(logical);
        // A file that cannot be read is told of once already, as giving no commands or class.
        if (!read.physics_error.empty() && read.error.empty() && !read.told_physics) note(world, "prototype " + logical + " gives no physics boxes: " + read.physics_error);
        read.told_physics = true;
        if (!read.shape && !read.physics.empty()) read.shape = world.collision->shape({read.physics, 0, 0, read.physics_material});
        if (read.shape || kind != Kind::vehicle) return read.shape;
        if (!vehicle_shape) vehicle_shape = world.collision->shape({{}, vehicle_agent.radius, vehicle_agent.height});
        return vehicle_shape;
    }

    // Bodies for the objects the map places, in its order: built on a map with navigation, where
    // movers go by routes and paths.
    void build_collision(const std::vector<std::pair<Entity, const content::E4mObject*>>& placed);

    // What routes and paths read, built when a map has streets, virtual objects or paths: the
    // network, the areas with the terrain rules of Specs/terrain.xml, each person's and vehicle's
    // class, the placed objects that follow paths, and the ground persons walk and vehicles drive
    // off the streets.
    void build_navigation(const content::E4mMap& map, const std::vector<std::pair<Entity, const content::E4mObject*>>& movers);

    Load& load(std::string_view logical) {
        const std::filesystem::path file = content::find_logical(roots, logical);
        const content::Lookup lookup = content::trace_logical(roots, logical);
        const auto selected = std::ranges::find(lookup.candidates, file, &content::Candidate::file);
        const auto root = static_cast<std::size_t>(std::ranges::find(roots, selected->root) - roots.begin());
        loading = loads.size();
        loads.push_back({std::string(logical), root, nullptr});
        note(world, "load " + std::to_string(loading + 1) + " " + std::string(logical) + " from root " + std::to_string(root));
        begin(world);
        try {
            loads.back().module = runtime->load(roots, logical, static_cast<std::int32_t>(loading + 1));
        } catch (...) {
            rollback(world);
            loads.pop_back();
            throw;
        }
        const std::vector<script::RuntimeError>& errors = loads.back().module->errors();
        for (const script::RuntimeError& error : errors) report(error);
        // A file that loads with errors keeps no change its constructors made to the world.
        if (errors.empty()) {
            commit(world);
        } else if (const std::size_t undone = rollback(world); undone > 0) {
            note(world, "rollback " + std::to_string(undone) + " changes");
        }
        return loads.back();
    }

    // Names the constructed commands of the newest load. The first command loaded under a name,
    // compared without case, answers to it (probes 2 and 3).
    void name_commands() {
        const std::size_t load = loads.size() - 1;
        for (const script::Module::Instance& instance : loads[load].module->instances()) {
            if (instance.error || instance.part.handle.type != command_script) continue;
            const auto [found, added] = by_name.try_emplace(lower(instance.name), instance.part.handle.index);
            if (!added) {
                note(world, "duplicate " + instance.name + " [load " + std::to_string(load + 1) + "]: " + commands[found->second].name + " [load " +
                                std::to_string(commands[found->second].load + 1) + "] keeps the name");
            }
        }
    }

    // OnCollision(GameObject*, GameObject*), as 8 installed missions define it, for what
    // step_bodies gives, in its order, after OnCheckMoveCollision: as in the third probe run, a
    // pair is told both ways round when it begins to touch, and an object on the ground with a
    // null one at every physics step until it rests.
    void tell_collisions(const std::vector<std::pair<Entity, Entity>>& pairs) {
        if (!mission || !loads[*mission].module->defines(mission_object, "OnCollision")) return;
        for (const auto& [a, b] : pairs) {
            const bool grounded = b == entt::null;
            if (!alive(world, a) || (!grounded && !alive(world, b))) continue;
            callback(*mission, mission_object, "OnCollision", {handle_of(a), grounded ? script::Object{game_object, {}} : handle_of(b)},
                     label(world, a) + ", " + (grounded ? "null" : label(world, b)));
        }
    }

    // Each mover that came to halt behind another in this tick's movement pass, in the pass's
    // order, asks the mission's OnCheckMoveCollision(mover, other), as the installed missions
    // define it; its answer applies from the next tick (chosen without evidence, probe 27). A
    // value that is no MCC_ constant is traced as an error and taken as MCC_HALT_CONTINUE, with
    // which a person looks for a way round, as it does where the mission has no such function.
    void ask_contacts() {
        std::vector<std::pair<Entity, Entity>> contacts;
        contacts.swap(world.contacts);
        const bool asks = mission && loads[*mission].module->defines(mission_object, "OnCheckMoveCollision");
        for (const auto& [mover, other] : contacts) {
            if (!alive(world, mover) || !alive(world, other)) continue;
            std::optional<Value> result;
            if (asks) result = callback(*mission, mission_object, "OnCheckMoveCollision", {handle_of(mover), handle_of(other)}, label(world, mover) + ", " + label(world, other));
            if (!alive(world, mover) || !alive(world, other)) continue;
            if (!result) {
                go_round(world, mover);
                continue;
            }
            const auto* answer = std::get_if<std::int32_t>(&*result);
            if (!answer || *answer < 0 || *answer > static_cast<std::int32_t>(ContactAnswer::halt_done)) {
                note(world, "error OnCheckMoveCollision for " + label(world, mover) + " returned no MCC_ constant; it halts");
                failed = true;
                go_round(world, mover);
                continue;
            }
            const auto what = static_cast<ContactAnswer>(*answer);
            if (what == ContactAnswer::halt_continue) go_round(world, mover);
            else answer_contact(world, mover, other, what);
        }
    }

    // OnHit(GameObject*, GameObject*, Vector*), as missions 6 and 18 define it, for each shot that
    // hit in this tick's movement pass, shooter then target and where the target stood, in the
    // order fired, after the shot took effect. Its answer is not read: what the original does
    // with it is not established (chosen without evidence, probe 49).
    // A Vector to give a callback a pointer to.
    Value lent_vector(const Vec3& point) {
        Value made = runtime->record(vector);
        auto& fields = std::get<script::Record>(made).store->slots;
        for (std::size_t i = 0; i < 3; ++i) fields[i] = point[i];
        return made;
    }

    void tell_hits() {
        std::vector<World::Hit> hits;
        hits.swap(world.hits);
        if (!mission || !loads[*mission].module->defines(mission_object, "OnHit")) return;
        for (const World::Hit& hit : hits) {
            if (!alive(world, hit.shooter) || !alive(world, hit.target)) continue;
            const script::Lent point(lent_vector(hit.point));
            callback(*mission, mission_object, "OnHit", {handle_of(hit.shooter), handle_of(hit.target), point.pointer()}, label(world, hit.shooter) + ", " + label(world, hit.target));
        }
    }

    // The mission hears of the injured and the dead at once: of those a script's call harms inside
    // the call, as in the third probe run, and of the others after the step that did it.
    void tell_harmed() {
        std::vector<std::pair<Entity, bool>> harmed;
        harmed.swap(world.harmed);
        for (const auto& [person, died] : harmed) tell(died ? "OnPersonKilled" : "OnPersonInjured", person);
    }

    void fire(const Timer& timer) {
        if (!mission) {
            note(world, "timer '" + timer.name + "' has no mission to call");
            return;
        }
        if (!loads[*mission].module->defines(mission_object, "OnTimer")) {
            note(world, "timer '" + timer.name + "': the mission has no OnTimer");
            return;
        }
        // OnTimer's second argument is the timer's period. Only 3 of 35 installed missions read
        // it, and what the original passes is unknown (probe 8).
        const float period = static_cast<float>(timer.period_ms) / 1000;
        callback(*mission, mission_object, "OnTimer", {script::text(timer.name), period}, "'" + timer.name + "', " + number(period));
    }

    // A countdown that has run out ends, and the mission is told, after the tick's timers.
    void count_down() {
        world.level.countdown_end_ms = -1;
        note(world, "countdown ended");
        if (mission && loads[*mission].module->defines(mission_object, "OnCountDownEnded")) callback(*mission, mission_object, "OnCountDownEnded", {}, "");
    }

    // A camera transition that reached its end in the tick before ends there, and the mission is
    // told, after the tick's timers and countdown.
    void finish_transition() {
        SceneCamera& camera = world.level.camera;
        camera.view = camera.to;
        camera.end_ms = -1;
        note(world, "camera transition ended");
        if (mission && loads[*mission].module->defines(mission_object, "OnCameraTransitionFinished")) callback(*mission, mission_object, "OnCameraTransitionFinished", {}, "");
    }

    // The player's jump to the entry point, keys.xml's Entry. TUT10 has the Home key jump "to the
    // rallying point of your mission vehicles", which the vehicle browser sends them to
    // (ID_TOOLTIP_SEND, "Send Vehicle to Meeting Point"): the view goes to look at the target of
    // the last call made, at its height and angles (chosen, probe 56). Allowed while the player
    // may move the camera or a script enabled the entry point; the mission hears of it.
    void jump_to_entry() {
        SceneCamera& camera = world.level.camera;
        if (!camera.moves && !camera.entry_point) {
            note(world, "the jump to the entry point refused: the player may not move the camera");
            return;
        }
        const auto made = std::ranges::find_if(calls | std::views::reverse, [](const Call& call) { return call.stage == Call::Stage::travelling || call.stage == Call::Stage::arrived; });
        if (made == std::ranges::rend(calls)) {
            note(world, "the jump to the entry point refused: no unit has been called");
            return;
        }
        camera.view = looking_at(made->target, camera.view.eye[2], camera.view.yaw, camera.view.pitch, camera.view.roll);
        note(world, "the jump to the entry point of call " + std::to_string(made->number) + ": the view from " + text(camera.view.eye));
        if (mission && loads[*mission].module->defines(mission_object, "OnJumpToEntryPoint")) callback(*mission, mission_object, "OnJumpToEntryPoint", {}, "");
    }

    // Starts a transition from where the camera is to a view over the seconds given.
    void start_transition(View to, double seconds, bool stop_smooth, bool start_smooth) {
        if (!std::isfinite(seconds) || seconds < 0) throw HostError("a camera transition of " + number(seconds) + " s");
        touch_level(world);
        SceneCamera& camera = world.level.camera;
        camera.from = camera_at(camera, static_cast<double>(world.now_ms));
        camera.to = to;
        camera.start_ms = world.now_ms;
        camera.end_ms = world.now_ms + static_cast<std::int64_t>(std::llround(seconds * 1000));
        camera.stop_smooth = stop_smooth;
        camera.start_smooth = start_smooth;
    }

    // The map's camera location of a name, compared without case: mission 13 names its map's
    // cutscene1 CutScene1.
    View camera_location(std::string_view name) const {
        const auto found = std::ranges::find_if(world.camera_locations, [&](const content::E4mCamera& camera) { return lower(camera.name) == lower(name); });
        if (found == world.camera_locations.end()) throw HostError("no camera location is named '" + std::string(name) + "'");
        return {.eye = found->position, .yaw = found->yaw, .pitch = found->pitch, .roll = found->roll};
    }

    // OnTrigger(const char *trigger, Actor *collider), as 29 installed missions define it, for an
    // object inside a trigger: on every tick it is inside, as on the original. Nothing is called
    // when it leaves. A call that traces what the call for the same object traced a tick before
    // is taken out of the trace again, so a stay leaves its first call and each call that did
    // something else, and a callback failing the same way on every tick is told of once.
    struct TriggerCall {
        std::int64_t at_ms = -1;
        std::vector<std::string> lines;  // Without their times.
    };
    std::map<std::pair<std::string, Entity>, TriggerCall> trigger_calls;
    // The same for the mission's Update and GetMissionState, by method: a call that traces what
    // the call a tick before traced is taken out of the trace.
    std::map<std::string, TriggerCall> mission_calls;
    void on_trigger(const std::string& trigger, Entity entity) {
        if (!mission || !loads[*mission].module->defines(mission_object, "OnTrigger")) return;
        const std::size_t before = world.trace.size();
        callback(*mission, mission_object, "OnTrigger", {script::text(trigger), handle_of(entity)}, "'" + trigger + "', " + label(world, entity));
        std::vector<std::string> lines;
        for (std::size_t i = before; i < world.trace.size(); ++i) lines.push_back(world.trace[i].substr(world.trace[i].find(' ') + 1));
        TriggerCall& last = trigger_calls[{trigger, entity}];
        if (last.at_ms == world.now_ms - world.step_ms && last.lines == lines) world.trace.resize(before);
        else last.lines = std::move(lines);
        last.at_ms = world.now_ms;
    }

    // Runs a mission callback taking one object, if the mission defines it, inside the script that
    // runs, if any (ask).
    void tell(std::string_view method, Entity entity) {
        if (!mission || !alive(world, entity) || !loads[*mission].module->defines(mission_object, method)) return;
        ask(std::string(method), {handle_of(entity)}, label(world, entity));
    }

    // The mission hears of actions once a tick, after vehicles leave the map, in the order they
    // happened (World::action_events): OnPreAction when one starts, OnPostAction when it ends and
    // OnAbortAction when one that started is removed, each with the engine's name for it
    // (callback_names) and an ActionCallback whose Owner is the action's owner. An owner deleted
    // since is not told of. What a push aborts or ends it hears of inside the push (push).
    // ACTION_SKIP from OnPreAction takes the action out before it has moved anything, as in the
    // third probe run; an action that ends in the tick it starts has been done by then. From the
    // other two it does nothing.
    //
    // The parameters by what the action names: a move's target, the bits of its x, y and z in
    // iValue and the values in fValue of 0 to 2; an execute action 0, its childID and the target's
    // ID; getting in and out and loading, the vehicle's ID; treating, lifting, arresting and
    // picking up, the person's; extinguishing, cooling, turning toward, pulling and shooting, the
    // object's; getting equipment, the giver's ID and the EQUIP_ value; using it, the target's
    // ID, the childID and the EQUIP_ value; working an object, its ID and as parameter 2 the
    // seconds, in fValue and where pValue points, which the tutorial sets as it hears of the start;
    // entering, leaving and scouting a house, its ID; moving to a frame, its speed, its bits in
    // iValue and the value in fValue, as mission 11 reads it; nothing else. The first probe run gave those of
    // moves, waits, execute actions, getting in, treating, arresting and cooling (inventory
    // section 8, probe 12); the others are chosen to match. Mission 01 reads the vehicle's ID of
    // getting out, the person's of lifting and the EQUIP_ values of getting and using equipment.
    void tell_actions() {
        std::vector<ActionEvent> events;
        events.swap(world.action_events);
        if (!mission) return;
        for (const ActionEvent& event : events) tell_action(event);
    }
    void tell_action(const ActionEvent& event) {
        constexpr const char* methods[]{"OnPreAction", "OnPostAction", "OnAbortAction"};
        {
            const std::string method = methods[static_cast<int>(event.what)];
            if (!alive(world, event.owner) || !loads[*mission].module->defines(mission_object, method)) return;
            const Action& action = event.action;
            const std::string shown = label(world, event.owner) + " action " + std::to_string(action.id);
            const std::string_view name = callback_names[static_cast<int>(action.type)];
            if (name.empty()) {
                note(world, method + " not called for " + shown + ": the original's name for its kind of action is not known");
                return;
            }
            const script::Lent data(runtime->record(action_callback));
            auto& fields = std::get<script::Record>(data.value()).store->slots;
            fields[0] = script::Object{game_object, handle_of(event.owner).handle};
            auto& parameters = std::get<script::Array>(fields[1]).store->slots;
            const auto set = [&](std::size_t i, std::int32_t value) { std::get<script::Record>(parameters[i]).store->slots[0] = value; };
            const auto id = static_cast<std::int32_t>(event.object_id);
            switch (action.type) {
            case Action::Type::move:
                for (std::size_t i = 0; i < 3; ++i) {
                    set(i, std::bit_cast<std::int32_t>(action.target[i]));
                    std::get<script::Record>(parameters[i]).store->slots[1] = action.target[i];
                }
                break;
            case Action::Type::execute:
                set(1, action.child);
                set(2, id);
                break;
            case Action::Type::enter:
            case Action::Type::leave:
            case Action::Type::load:
            case Action::Type::heal:
            case Action::Type::lift:
            case Action::Type::arrest:
            case Action::Type::pick_up:
            case Action::Type::cool:
            case Action::Type::shoot:
            case Action::Type::fight:
            case Action::Type::enter_house:
            case Action::Type::leave_house:
            case Action::Type::scout:
            case Action::Type::pull: set(0, id); break;
            case Action::Type::press: {
                set(0, id);
                const std::shared_ptr<script::Store> taken = std::get<script::Record>(parameters[2]).store;
                taken->slots[1] = static_cast<float>(static_cast<double>(action.remaining_ms) / 1000);
                taken->slots[3] = script::Pointer{taken, 1, false};
                break;
            }
            case Action::Type::extinguish:
                set(0, id);
                set(1, std::bit_cast<std::int32_t>(action.energy));
                std::get<script::Record>(parameters[1]).store->slots[1] = action.energy;
                break;
            case Action::Type::turn:
                if (!action.to_point) set(0, id);
                break;
            case Action::Type::equip:
                set(0, id);
                set(1, equip_value(action.tool));
                break;
            case Action::Type::use:
                set(0, id);
                set(1, action.child);
                set(2, equip_value(action.tool));
                break;
            case Action::Type::move_to_point:
            case Action::Type::appear:
                set(0, std::bit_cast<std::int32_t>(action.path_speed));
                std::get<script::Record>(parameters[0]).store->slots[1] = action.path_speed;
                break;
            default: break;
            }
            const std::optional<Value> result = ask(method, {script::text(name), data.pointer()}, "'" + std::string(name) + "', " + shown);
            if (!result) return;
            const auto* answer = std::get_if<std::int32_t>(&*result);
            if (!answer || *answer < 0 || *answer > 1) {
                note(world, "error " + method + " for " + shown + " returned no ACTION_ constant; the action goes on");
                failed = true;
            } else if (*answer == 1 && event.what == ActionEvent::What::started) {
                skip_action(world, event.owner, action.id);
            } else if (action.type == Action::Type::press && event.what == ActionEvent::What::started) {
                const auto* actions = world.registry.try_get<Actions>(event.owner);
                const auto* seconds = std::get_if<float>(&std::get<script::Record>(parameters[2]).store->slots[1]);
                if (!actions || actions->queue.front().id != action.id || !seconds || !(*seconds >= 0 && *seconds <= 1e6f)) return;
                touch(world, event.owner);
                world.registry.get<Actions>(event.owner).queue.front().remaining_ms = std::llround(*seconds * 1000);
            }
        }
    }

    // A doctor who has had nothing to do for idle_doctor_ms goes by itself to treat the nearest
    // injured person within idle_doctor_reach whom no one treats or goes to treat, as on the original
    // (inventory section 8, third probe run). Once that patient has its full life it goes straight on
    // to the next (treat).
    void idle_doctors() {
        std::vector<Entity> idle;
        for (const auto [entity, traits] : world.registry.view<Traits>().each()) {
            constexpr std::int32_t squad_role = 2;
            if (traits.role != squad_role || world.now_ms - traits.busy_ms < idle_doctor_ms || traits.injured || traits.dead) continue;
            if (world.registry.any_of<Removed, Actions, PathFollow, Inside, Held>(entity) || person_types[static_cast<std::size_t>(person_type(entity))].second != "PT_DOCTOR") continue;
            idle.push_back(entity);
        }
        if (idle.empty()) return;
        std::ranges::sort(idle, {}, [&](Entity entity) { return world.registry.get<Identity>(entity).spawn; });
        std::set<Entity> taken;
        for (const auto [entity, actions] : world.registry.view<Actions>().each()) {
            for (const Action& action : actions.queue) {
                if (action.type == Action::Type::heal) taken.insert(action.object);
            }
        }
        for (const Entity doctor : idle) {
            const Vec3 at = world.registry.get<Position>(doctor).value;
            std::optional<Entity> patient;
            const double reach = world.registry.get<Traits>(doctor).heal_reach.value_or(idle_doctor_reach);
            double best = reach * reach;
            for (const Entity entity : world.spawned) {
                const Traits* traits = world.registry.try_get<Traits>(entity);
                if (!traits || !traits->injured || traits->dead || traits->stabilised || taken.contains(entity)) continue;
                const Vec3 there = world.registry.get<Position>(entity).value;
                const double dx = static_cast<double>(there[0]) - at[0], dy = static_cast<double>(there[1]) - at[1];
                const double dx2 = dx * dx, dy2 = dy * dy;
                const double d2 = dx2 + dy2;
                if (d2 >= best || world.registry.any_of<Inside, Held>(entity) || enclosing(world, entity)) continue;
                patient = entity;
                best = d2;
            }
            if (!patient) continue;
            taken.insert(*patient);
            const std::string shown = label(world, *patient);
            note(world, label(world, doctor) + " goes to treat " + shown + " by itself");
            push(world, doctor, Insert::append, Action{.type = Action::Type::move, .object = *patient, .object_label = shown, .door = DoorKind::treat});
            push(world, doctor, Insert::append, Action{.type = Action::Type::turn, .object = *patient, .object_label = shown});
            push(world, doctor, Insert::append, Action{.type = Action::Type::heal, .flag = true, .object = *patient, .object_label = shown});
        }
    }

    // Whether a path moves an object now: it has no actions and nothing carries or draws it.
    bool on_path(Entity entity) const { return world.registry.all_of<PathFollow>(entity) && !world.registry.any_of<Actions, Inside, Held, Coupled>(entity); }

    // Each object that reached its path's open end in this tick's movement pass, by an action, a
    // script's order or the map's, in the pass's order, after the actions are told of: the
    // mission's OnPathFinished(path, object), which 19 of Data's mission files define, decides
    // what the object does there. PATH_STOP keeps it where it is, as mission 5 keeps its train at
    // the station to send it on along its second path; PATH_DELETE takes it off the map, which
    // the mission hears of (OnMissionLeft); PATH_RESTART sets it back to the path's beginning, to
    // follow it again; PATH_DEFAULT, or no callback, deletes it if the path says so
    // (path_deletes) and otherwise leaves it there. Any other answer, or a callback that fails,
    // is taken as PATH_DEFAULT, an answer traced as an error. An object at the end of a loop or a
    // ping-pong path is told of too, and with PATH_DEFAULT goes round or turns back. All as in the
    // third probe run, but that the other answers hold on those paths as well is chosen.
    void finish_paths() {
        enum : std::int32_t { by_default, remove, restart, stop };
        std::vector<std::pair<Entity, PathFollow>> ends;
        ends.swap(world.path_events);
        for (const auto& [entity, followed] : ends) {
            if (!alive(world, entity)) continue;
            const std::uint32_t path = followed.path;
            const PathLine& line = world.navigation->paths[path];
            const std::string& name = line.name;
            std::int32_t then = by_default;
            if (mission && loads[*mission].module->defines(mission_object, "OnPathFinished")) {
                const std::optional<Value> result = callback(*mission, mission_object, "OnPathFinished", {script::text(name), handle_of(entity)}, "'" + name + "', " + label(world, entity));
                const auto* answer = result ? std::get_if<std::int32_t>(&*result) : nullptr;
                if (result && (!answer || *answer < by_default || *answer > stop)) {
                    note(world, "error OnPathFinished for " + label(world, entity) + " returned no PATH_ constant; PATH_DEFAULT");
                    failed = true;
                } else if (answer) {
                    then = *answer;
                }
                if (!alive(world, entity)) continue;
            }
            const bool closed = line.mode == content::PathMode::loop || line.mode == content::PathMode::ping_pong;
            if (closed && then == by_default) continue;
            if (then == restart) {
                note(world, "path end " + label(world, entity) + " '" + name + "': starts again (PATH_RESTART)");
                place(world, entity, line.lane[followed.reverse].front());
                world.registry.emplace_or_replace<PathFollow>(entity, PathFollow{path, followed.reverse, 0, followed.speed});
                continue;
            }
            const bool deletes = then == remove || (then == by_default && path_deletes(world, path));
            note(world, "path end " + label(world, entity) + " '" + name + "'" + (then == remove ? ": leaves (PATH_DELETE)" : deletes ? "" : then == stop ? ": stops (PATH_STOP)" : ": stops"));
            if (closed) world.registry.remove<PathFollow>(entity);
            if (then == remove) tell("OnMissionLeft", entity);
            if (deletes && alive(world, entity)) remove_object(world, entity);
        }
    }

    // Runs a mission callback without arguments, if the mission defines it, taking its trace out
    // again when it traces what its call a tick before traced, as OnTrigger's.
    std::optional<Value> call_repeating(const std::string& method) {
        if (!loads[*mission].module->defines(mission_object, method)) return std::nullopt;
        const std::size_t before = world.trace.size();
        std::optional<Value> result = callback(*mission, mission_object, method, {}, "");
        std::vector<std::string> lines;
        for (std::size_t i = before; i < world.trace.size(); ++i) lines.push_back(world.trace[i].substr(world.trace[i].find(' ') + 1));
        TriggerCall& last = mission_calls[method];
        if (last.at_ms == world.now_ms - world.step_ms && last.lines == lines) world.trace.resize(before);
        else last.lines = std::move(lines);
        last.at_ms = world.now_ms;
        return result;
    }

    // The editor manual's mission conditions (section 19), by lower-case name, or none for a name
    // that is none of them. Houses are houses and open houses; objects the other placed objects,
    // not persons or vehicles; squad vehicles those the player may select (squad); civilians,
    // squads, gangsters, drowning persons and animals the persons of roles 1 to 5. The fire
    // counters count houses and objects burning now, those fully burnt (OBS_FULLBURNED), and
    // vehicles destroyed, which the manual calls exploded. Persons count wherever they are, in
    // vehicles too, dead or alive; those injured "in the level" are injured and not dead now, those
    // dead dead now. The totals of deaths and injuries count from the map's load (count_harm): a
    // person the map places injured is no injury, and one who dies uninjured is an injury and a
    // death. Nothing contaminates here, so the contaminated counters are 0. Which persons the
    // original counts in vehicles, and from when it totals, is not established (probe 39).
    std::optional<std::int32_t> world_count(const std::string& name) {
        const auto house = [](Kind of) { return of == Kind::house || of == Kind::open_house; };
        // Counters of persons now: by role, 0 for all; whole, injured and not dead, or dead.
        enum class Now : std::uint8_t { all, injured, dead };
        struct Persons {
            std::string_view name;
            std::int32_t role;
            Now now;
        };
        constexpr Persons persons[]{
            {"persons", 0, Now::all}, {"civils", 1, Now::all}, {"squads", 2, Now::all}, {"gangsters", 3, Now::all}, {"drowning", 4, Now::all}, {"animals", 5, Now::all},
            {"injured civils", 1, Now::injured}, {"injured squads", 2, Now::injured}, {"injured gangsters", 3, Now::injured}, {"injured persons", 0, Now::injured},
            {"dead civils", 1, Now::dead}, {"dead squads", 2, Now::dead}, {"dead gangsters", 3, Now::dead}, {"dead animals", 5, Now::dead}, {"dead persons", 0, Now::dead},
        };
        if (const auto found = std::ranges::find(persons, name, &Persons::name); found != std::end(persons)) {
            std::int32_t count = 0;
            for (const Entity entity : world.spawned) {
                const Traits* traits = world.registry.try_get<Traits>(entity);
                if (!traits || (found->role != 0 && traits->role != found->role)) continue;
                count += found->now == Now::all || (found->now == Now::injured && traits->injured && !traits->dead) || (found->now == Now::dead && traits->dead);
            }
            return count;
        }
        constexpr std::pair<std::string_view, std::size_t> totals[]{{"civil", 1}, {"squad", 2}, {"gangster", 3}, {"animal", 5}, {"person", 0}};
        for (const auto& [group, role] : totals) {
            for (const bool deaths : {true, false}) {
                if (name != std::string(group) + (deaths ? " deaths" : " injuries")) continue;
                const std::array<std::uint32_t, 6>& counted = deaths ? world.level.deaths : world.level.injuries;
                std::uint32_t count = counted[role];
                if (role == 0) count = std::accumulate(counted.begin(), counted.end(), std::uint32_t{0});
                return static_cast<std::int32_t>(count);
            }
        }
        if (name == "smoking vehicles") {
            std::int32_t count = 0;
            for (const auto [entity, cabin] : world.registry.view<Cabin>().each()) count += alive(world, entity) && cabin.smoking;
            return count;
        }
        for (const char* contaminated : {"contaminated civils", "contaminated squads", "contaminated animals", "contaminated gangsters", "contaminated persons"}) {
            if (name == contaminated) return std::int32_t{0};
        }
        constexpr std::string_view placed[]{"objects", "vehicles", "squad vehicles", "houses", "burning houses", "burnt houses", "burning objects", "burnt objects", "burnt vehicles"};
        if (!std::ranges::contains(placed, name)) return std::nullopt;
        std::int32_t count = 0;
        for (const Entity entity : world.spawned) {
            const Kind of = kind(entity);
            if (name == "objects") count += of == Kind::object;
            else if (name == "vehicles") count += of == Kind::vehicle;
            else if (name == "squad vehicles") count += of == Kind::vehicle && squad(world.registry.get<Identity>(entity).prototype, of);
            else if (name == "houses") count += house(of);
            else if (name == "burning houses") count += house(of) && burns(world, entity);
            else if (name == "burnt houses") count += house(of) && burnt_state(world, entity) == full_burned;
            else if (name == "burning objects") count += of == Kind::object && burns(world, entity);
            else if (name == "burnt objects") count += of == Kind::object && burnt_state(world, entity) == full_burned;
            else count += of == Kind::vehicle && world.registry.all_of<Cabin>(entity) && world.registry.get<Cabin>(entity).destroyed;
        }
        return count;
    }
    // What Mission::GetCounter answers: a counter the world counts, with what scripts added to it,
    // or one a script keeps; none for a name that is neither.
    std::optional<std::int32_t> counter(const std::string& name) {
        const auto added = world.level.counters.find(name);
        const std::optional<std::int32_t> counted = world_count(name);
        if (!counted && added == world.level.counters.end()) return std::nullopt;
        return counted.value_or(0) + (added != world.level.counters.end() ? added->second : 0);
    }

    // Each tick begins with the mission's Update, then its GetMissionState, before its triggers,
    // actions and timers, as on the original. MISSION_SUCCEEDED or MISSION_FAILED ends
    // the mission, and no tick runs after it, as the original leaves the map for its summary. On
    // a failure the mission's GetFailReason and GetFailComment are called, which the summary
    // shows; a success is scored and GetSuccessComment called with the scoring (score_mission). A
    // value that is no MISSION_ constant is traced as an error and the mission goes on. A mission
    // whose Start failed is not called: what it would answer rests on the set-up its Start did not
    // finish, as mission 15's objectives.
    void update_mission() {
        if (!mission || !updates || outcome != Outcome::running) return;
        call_repeating("Update");
        const std::optional<Value> state = call_repeating("GetMissionState");
        if (!state) return;
        const auto* value = std::get_if<std::int32_t>(&*state);
        if (!value || *value < 0 || *value > 2) {
            note(world, "error GetMissionState returned no MISSION_ constant; the mission goes on");
            failed = true;
            return;
        }
        if (*value == 0) return;
        outcome = *value == 1 ? Outcome::succeeded : Outcome::failed;
        note(world, std::string("mission ") + (outcome == Outcome::succeeded ? "succeeded" : "failed") + " at " + number(static_cast<double>(world.now_ms) / 1000) +
                        " s; no tick runs after it");
        if (outcome == Outcome::succeeded) {
            if (!tutorial) score_mission();
            return;
        }
        // The reason is a game string the summary shows; the comment names the supervisor's
        // video and speech, and stays a name.
        for (const char* method : {"GetFailReason", "GetFailComment"}) {
            if (!loads[*mission].module->defines(mission_object, method)) continue;
            const std::optional<Value> result = callback(*mission, mission_object, method, {}, "");
            const auto* reason = result ? std::get_if<script::String>(&*result) : nullptr;
            if (method == std::string_view("GetFailReason") && reason && reason->chars && strings.find(reason->chars->text)) {
                note(world, "fail reason " + game_text(reason->chars->text));
            }
        }
    }

    // Scores a success and calls the mission's GetSuccessComment with the scoring, which came to
    // the original's numbers in every success of the third probe run. The map's scoring table gives
    // each row a range and a factor. A row rates 1 at or below its min, 0 at or above its max and
    // linearly between; Efficiency is the mean of the rows' ratings weighted by their factors, times
    // what the mission's GetRating returns if it defines one; TimeResult and BudgetResult are their
    // rows' ratings, ThingsResult and PersonResult the plain means of the burnt rows and of injuries
    // and deaths. A mean over factors that are all 0 is 1 (chosen). The rows count the person injuries, person deaths and burnt
    // counters, the minutes since the map loaded and the money spent of what the mission began
    // with. The score is Efficiency in whole percent, cut as mission 5 logs it.
    void score_mission() {
        const auto counted = [&](const char* name) { return static_cast<double>(counter(name).value_or(0)); };
        constexpr const char* names[]{"injuries", "deaths", "burnt houses", "burnt vehicles", "burnt objects", "minutes", "budget"};
        const content::E4mScoreRow ranges[]{scoring.injuries, scoring.deaths, scoring.burnt_houses, scoring.burnt_vehicles, scoring.burnt_objects, scoring.minutes, scoring.budget};
        const double values[]{counted("person injuries"), counted("person deaths"), counted("burnt houses"), counted("burnt vehicles"), counted("burnt objects"),
                              static_cast<double>(world.now_ms) / 60000, static_cast<double>(start_money - world.money)};
        double ratings[std::size(names)];
        for (std::size_t i = 0; i < std::size(names); ++i) {
            const content::E4mScoreRow& range = ranges[i];
            ratings[i] = values[i] <= range.min ? 1.0 : values[i] >= range.max ? 0.0 : (range.max - values[i]) / (range.max - range.min);
        }
        double weighted = 0, factors = 0;
        for (std::size_t i = 0; i < std::size(names); ++i) {
            weighted += ranges[i].factor * ratings[i];
            factors += ranges[i].factor;
        }
        float rating = 1;
        if (loads[*mission].module->defines(mission_object, "GetRating")) {
            if (const std::optional<Value> result = callback(*mission, mission_object, "GetRating", {}, "")) {
                if (const auto* value = std::get_if<float>(&*result)) {
                    rating = *value;
                } else {
                    note(world, "error GetRating returned no float; the efficiency is not rated");
                    failed = true;
                }
            }
        }
        const float efficiency = static_cast<float>(factors == 0 ? 1.0 : weighted / factors) * rating;
        score = static_cast<std::int32_t>(efficiency * 100.0f);
        if (!freeplay) progress[mission_index] = *score;
        std::string line = "score:";
        for (std::size_t i = 0; i < std::size(names); ++i) {
            line += std::string(i == 0 ? " " : ", ") + names[i] + " " + number(values[i]) + " in " + std::to_string(ranges[i].min) + ".." + std::to_string(ranges[i].max) +
                    " factor " + std::to_string(ranges[i].factor) + " rates " + number(ratings[i]);
        }
        note(world, line);
        // In the order Em4.exe names them: Efficiency, TimeResult, BudgetResult, ThingsResult,
        // PersonResult. The last two are plain means, without the factors, as mission P's three
        // endings gave (inventory section 8, third probe run).
        const float results[]{efficiency, static_cast<float>(ratings[5]), static_cast<float>(ratings[6]), static_cast<float>((ratings[2] + ratings[3] + ratings[4]) / 3), static_cast<float>((ratings[0] + ratings[1]) / 2)};
        note(world, "score " + std::to_string(*score) + ": efficiency " + number(results[0]) + ", time " + number(results[1]) + ", budget " + number(results[2]) +
                        ", things " + number(results[3]) + ", persons " + number(results[4]));
        if (!loads[*mission].module->defines(mission_object, "GetSuccessComment")) return;
        const script::Lent data(runtime->record(mission_scoring));
        auto& fields = std::get<script::Record>(data.value()).store->slots;
        for (std::size_t i = 0; i < std::size(results); ++i) fields[i] = results[i];
        callback(*mission, mission_object, "GetSuccessComment", {data.pointer()}, "efficiency " + number(efficiency));
    }

    // A person's traits: where the map places it, its per-object role, injury, death and the
    // equipment person_tool reads; else, or for a role the map does not give, its prototype's
    // Role, and whole and uninjured.
    Traits traits_of(const std::string& prototype, const content::E4mObject* placed) {
        Traits traits;
        // Firefighters and police run on the original, civilians and the ambulance's walk; TEC's
        // are taken to run (chosen).
        const std::int32_t squad_type = prototype_of(prototype).squad_type;
        traits.runs = squad_type == 1 || squad_type == 2 || squad_type == 4;
        if (placed && placed->role >= 1 && placed->role <= 5) traits.role = static_cast<std::int32_t>(placed->role);
        else if (const std::optional<std::int32_t> role = prototype_of(prototype).role) traits.role = *role;
        if (placed) {
            traits.injured = placed->injured || placed->dead;
            traits.dead = placed->dead;
            traits.tool = person_tool(placed->equipment);
            traits.life = placed->life;
            traits.health = placed->health;
            traits.drain = placed->life_drain;
            traits.gain = placed->life_gain;
        }
        return traits;
    }

    // The index into person_types of a person's kind: that of the first personnel unit file to
    // list its prototype, by Data's unit IDs compared without case, else PT_NOSQUAD.
    std::int32_t person_type(Entity entity) const {
        const auto found = kinds.find(lower(world.registry.get<Identity>(entity).prototype));
        if (found == kinds.end()) return 0;
        for (std::size_t i = 1; i < std::size(person_types); ++i) {
            if (lower(person_types[i].first) == lower(found->second)) return static_cast<std::int32_t>(i);
        }
        return 0;
    }

    // An object made at a point from a prototype, with its commands, class, seats, body and
    // whether the player may select it, under the next ID after the map's.
    Entity create(Kind kind, const std::string& prototype, std::string name, Vec3 at, const std::array<float, 9>& rotation) {
        std::vector<std::string> held = commands_of(prototype);
        Identity identity{.kind = kind, .map_id = world.next_id++, .name = std::move(name), .prototype = prototype};
        if (world.navigation && (kind == Kind::person || kind == Kind::vehicle)) identity.mover = class_of(prototype, kind);
        at = on_ground(kind, at);
        const Entity entity = spawn(world, std::move(identity), at, std::move(held));
        note(world, "create " + label(world, entity) + " from " + prototype + " at " + text(at));
        if (kind == Kind::vehicle) world.registry.emplace<Cabin>(entity, cabin_of(prototype));
        if (kind == Kind::person) world.registry.emplace<Traits>(entity, traits_of(prototype, nullptr)).busy_ms = world.now_ms;
        if (const std::uint32_t bits = prototype_of(prototype).flags; bits != 0) world.registry.emplace<Flags>(entity, bits);
        give_fire(entity, kind, prototype, rotation);
        if (squad(prototype, kind)) world.registry.emplace<Selectable>(entity);
        if (world.collision) {
            if (const std::optional<std::uint32_t> shape = shape_for(prototype, kind)) embody(world, entity, *shape, rotation);
        }
        return entity;
    }

    // Every unit file of Units/Vehicles and Units/Personnel, as the EngineProbe trace shows the
    // original reads them: Data's, and the mod's with Data's names looked up mod first. Here each
    // root's files in turn, names sorted without case, each read once through the resolver, so a
    // mod's file at Data's path is read in place of Data's (the order is chosen, probe 31).
    void read_units() {
        std::vector<std::string> seen;
        std::size_t counts[2]{};
        for (const std::filesystem::path& root : roots) {
            for (const char* kind : {"Vehicles", "Personnel"}) {
                const std::filesystem::path directory = root / "Units" / kind;
                if (!std::filesystem::is_directory(directory)) continue;
                std::vector<std::string> names;
                for (const std::filesystem::directory_entry& entry : std::filesystem::recursive_directory_iterator(directory)) {
                    if (entry.is_regular_file() && lower(entry.path().filename().string()) == "unit.xml") names.push_back(entry.path().lexically_relative(root).generic_string());
                }
                std::ranges::sort(names, [](const std::string& a, const std::string& b) { return std::pair(lower(a), a) < std::pair(lower(b), b); });
                for (const std::string& name : names) {
                    if (std::ranges::contains(seen, lower(name))) continue;
                    seen.push_back(lower(name));
                    const std::string logical = "mod:" + name;
                    try {
                        content::Unit unit = content::read_unit(content::read_file(content::find_logical(roots, logical)));
                        const bool vehicle = std::string_view(kind) == "Vehicles";
                        ++counts[vehicle];
                        if (!vehicle) {
                            for (const std::string& prototype : unit.listed) kinds.try_emplace(lower(prototype), unit.id);
                        }
                        units.push_back({logical, vehicle, std::move(unit)});
                    } catch (const content::Error& error) {
                        note(world, "unit file " + logical + " not read: " + error.what());
                    }
                }
            }
        }
        note(world, "units: " + std::to_string(counts[1]) + " vehicles, " + std::to_string(counts[0]) + " personnel");
    }

    // A map Specs/campaign.xml names is that mission, with its budget; any other is freeplay, index
    // 22 in the unit files, with the endless game's StartBudget and the base's vehicles. Which
    // freeplay parameter file the original reads for a map is not known; endless is chosen.
    void read_mission(std::string_view map_name) {
        freeplay = true;
        tutorial = false;
        mission_index = 22;
        std::vector<content::CampaignMission> campaign;
        try {
            campaign = content::read_campaign(content::read_file(content::find_logical(roots, "mod:Specs/campaign.xml")));
        } catch (const content::Error&) {
        }
        for (const content::CampaignMission& mission : campaign) {
            if (lower(mission.map) != lower(map_name)) continue;
            freeplay = false;
            tutorial = mission.tutorial;
            mission_index = mission.index;
            world.money = mission.budget;
            note(world, "campaign mission " + std::to_string(mission.index) + ": money " + std::to_string(world.money));
            return;
        }
        try {
            world.money = content::read_start_budget(content::read_file(content::find_logical(roots, "mod:Specs/fp_params_endless.xml")));
            note(world, "freeplay: money " + std::to_string(world.money));
        } catch (const content::Error& error) {
            note(world, "freeplay: money 0, no start budget: " + std::string(error.what()));
        }
        try {
            for (const auto& [prototype, count] : content::read_freeplay_base(content::read_file(content::find_logical(roots, "mod:Specs/freeplaybase.xml")))) {
                base.try_emplace(lower(prototype), count);
            }
        } catch (const content::Error&) {
        }
    }

    // The block of a unit file that offers it here, or none.
    const content::UnitOffer* offer_of(const content::Unit& unit) const {
        for (const content::UnitOffer& offer : freeplay ? unit.freeplay : unit.campaign) {
            if (std::ranges::contains(offer.missions, mission_index)) return &offer;
        }
        return nullptr;
    }
    // The first unit file of a vehicle or person with an ID, compared without case, that offers
    // it here, else the first with the ID and no offer, else none. LA Mod holds two units named LF.
    std::pair<const UnitFile*, const content::UnitOffer*> unit_named(std::string_view id, bool vehicle) const {
        const UnitFile* named = nullptr;
        for (const UnitFile& file : units) {
            if (file.vehicle != vehicle || lower(file.unit.id) != lower(id)) continue;
            if (const content::UnitOffer* offer = offer_of(file.unit)) return {&file, offer};
            if (!named) named = &file;
        }
        return {named, nullptr};
    }
    std::string here() const { return freeplay ? "in freeplay" : "in campaign mission " + std::to_string(mission_index); }

    // The vehicles of a prototype called that are on their way or on the map.
    std::int32_t deployed(const std::string& prototype) const {
        return static_cast<std::int32_t>(std::ranges::count_if(calls, [&](const Call& call) {
            const bool counts = call.stage == Call::Stage::travelling || (call.stage == Call::Stage::arrived && alive(world, call.vehicle));
            return counts && lower(call.prototype) == lower(prototype);
        }));
    }

    // Makes a call at its tick boundary. The manual charges each vehicle sent and each squad
    // member it carries when it is sent, and does not let the budget go below 0. Refused, it
    // charges nothing.
    void make_call(Call& call) {
        const std::string name = "call " + std::to_string(call.number) + " '" + call.unit + "'";
        note(world, name + " to " + (call.meets ? "the meeting point" : text(call.target)));
        const auto refuse = [&](const std::string& why) {
            call.stage = Call::Stage::refused;
            note(world, name + " refused: " + why);
        };
        const auto [file, offer] = unit_named(call.unit, true);
        if (!file) return refuse("no vehicle unit is named '" + call.unit + "'");
        if (!offer) return refuse("it is not offered " + here());
        if (offer->hidden) return refuse("the vehicle browser does not show it");
        if (call.meets && offer->to_target_only) return refuse("it is sent to a target only");
        std::vector<std::string> members;
        if (call.chosen) {
            for (const std::string& id : *call.chosen) {
                if (!std::ranges::contains(offer->crew, lower(id), [](const auto& member) { return lower(member.first); })) return refuse("it takes no '" + id + "'");
            }
            members = *call.chosen;
        } else {
            for (const auto& [id, count] : offer->crew) members.insert(members.end(), static_cast<std::size_t>(std::max(count, 0)), id);
        }
        std::int64_t crew_price = 0;
        std::vector<std::pair<std::string, std::string>> crew;
        for (const std::string& id : members) {
            const auto [person, person_offer] = unit_named(id, false);
            if (!person_offer) return refuse("its crew '" + id + "' is not offered " + here());
            crew.emplace_back(person_offer->prototype, person->unit.id);
            crew_price += person_offer->price;
        }
        if (static_cast<std::int64_t>(crew.size()) > offer->space) return refuse("its crew of " + std::to_string(crew.size()) + " exceeds its " + std::to_string(offer->space) + " seats");
        const Prototype& read = prototype_of(offer->prototype);
        const content::VehicleKind kind = gate_kind(read);
        constexpr const char* kinds[]{"ground", "sea", "air"};
        const std::int32_t type = read.task_type.value_or(0);
        const content::E4mEntryExit* entry = gate(world, false, kind, type);
        if (!entry) return refuse("the map has no entry point for " + std::string(kinds[static_cast<int>(kind)]) + " vehicles of type " + std::to_string(type));
        if (const auto held = base.find(lower(offer->prototype)); freeplay && held != base.end()) {
            const std::int32_t out = deployed(offer->prototype);
            if (out >= held->second) return refuse("the base holds " + std::to_string(held->second) + " and " + std::to_string(out) + " are out");
        }
        const std::int64_t cost = offer->price + crew_price;
        if (cost > world.money) return refuse("it costs " + std::to_string(cost) + " and " + std::to_string(world.money) + " is left");
        set_money(world, world.money - cost, name + ", vehicle " + std::to_string(offer->price) + ", crew " + std::to_string(crew_price));
        call.stage = Call::Stage::travelling;
        call.charged = cost;
        call.id = file->unit.id;
        call.prototype = offer->prototype;
        call.entry = *entry;
        if (call.meets) call.target = meeting_place(*entry);
        call.space = offer->space;
        call.loadspace = offer->loadspace;
        call.speed = offer->speed;
        call.crew = std::move(crew);
        call.arrives_ms = world.now_ms + (freeplay ? 0 : world.campaign_travel_ms);
        note(world, name + " from " + file->logical + " arrives at " + number(static_cast<double>(call.arrives_ms) / 1000) + " at the " + kinds[static_cast<int>(kind)] +
                        " entry " + text(entry->position));
        // The crew answers: Spawn, or SpawnBase for a vehicle the freeplay base holds (chosen, probe 51).
        acknowledge(freeplay && base.contains(lower(offer->prototype)) ? "SpawnBase" : "Spawn", call.crew.empty() ? offer->prototype : call.crew.front().first, {});
        queue_arrival(call, call.arrives_ms);
    }

    void queue_arrival(const Call& call, std::int64_t due_ms) {
        queue({.due_ms = due_ms, .number = 0, .command = {}, .caller = floor, .caller_label = "floor", .target = floor, .target_label = "floor", .point = {},
               .child = 0, .scripted = false, .selects = false, .to_selection = false, .names = {}, .call = call.number, .arrives = true});
    }

    // Where the next vehicle sent to the meeting point stops: at the end of its way in, or behind
    // those sent there before that stand there or are on their way, 600 units apart. With the way in
    // full it makes for the end (chosen without evidence).
    Vec3 meeting_place(const content::E4mEntryExit& entry) {
        const auto along = [&](float length) {
            Vec3 point = entry.position;
            for (std::size_t i = 0; i < 3; ++i) point[i] += entry.direction[i] * length;
            return point;
        };
        const auto near = [](const Vec3& a, const Vec3& b) { return std::hypot(a[0] - b[0], a[1] - b[1]) < 300; };
        const auto taken = [&](const Vec3& place) {
            return std::ranges::any_of(calls, [&](const Call& other) {
                if (!other.meets || other.stage != Call::Stage::arrived || !near(other.target, place) || !alive(world, other.vehicle)) return false;
                return world.registry.all_of<Actions>(other.vehicle) || near(world.registry.get<Position>(other.vehicle).value, place);
            });
        };
        std::optional<Vec3> free;
        for (float length = entry.length; length > 0; length -= 600) {
            const Vec3 place = along(length);
            if (taken(place)) free.reset();
            else if (!free) free = place;
        }
        return free.value_or(along(entry.length));
    }

    // A called unit comes onto the map: its vehicle at the entry point facing the entry's way,
    // the seats its unit gives, its crew seated as passengers; it drives in a straight line the
    // entry's length along its way, then to its target by the usual route. The mission hears of
    // the vehicle, then each crew member, at once, both moves pushed, as in the third probe run. It
    // waits while another is in the entry, for one that stands there no longer than 10 s (chosen).
    void arrive(Call& call) {
        const std::string name = "call " + std::to_string(call.number) + " '" + call.unit + "'";
        const Vec3 at = call.entry.position;
        const auto& way = call.entry.direction;
        const std::optional<Facing> facing = facing_along({way[0], way[1], 0});
        const std::optional<std::uint32_t> shape = world.collision ? shape_for(call.prototype, Kind::vehicle) : std::nullopt;
        if (const std::optional<Entity> other = shape ? crowded(world, *shape, at, facing.value_or(Facing{1, 0})) : std::nullopt;
            other && (world.registry.all_of<Actions>(*other) || world.now_ms - call.arrives_ms < 10000)) {
            if (world.now_ms == call.arrives_ms) note(world, name + " waits: " + label(world, *other) + " is in the entry");
            queue_arrival(call, world.now_ms + world.step_ms);
            return;
        }
        note(world, name + " arrives");
        std::array<float, 9> rotation{1, 0, 0, 0, 1, 0, 0, 0, 1};
        if (facing) rotation = {(*facing)[0], -(*facing)[1], 0, (*facing)[1], (*facing)[0], 0, 0, 0, 1};
        const Entity vehicle = create(Kind::vehicle, call.prototype, call.id, at, rotation);
        Cabin& cabin = world.registry.get<Cabin>(vehicle);
        cabin.passenger_seats = call.space;
        cabin.transport_seats = call.loadspace;
        // The unit file's speed in km/h, as metres a second and units a tick (Cabin::top_speed).
        if (call.speed > 0) cabin.top_speed = static_cast<float>(call.speed) * 1000 / 3600 * 20;
        world.registry.emplace_or_replace<Selectable>(vehicle);
        std::vector<Entity> crew;
        for (const auto& [prototype, id] : call.crew) {
            const Entity person = create(Kind::person, prototype, id, at, {1, 0, 0, 0, 1, 0, 0, 0, 1});
            world.registry.emplace_or_replace<Selectable>(person);
            seat(world, person, vehicle, false, name);
            crew.push_back(person);
        }
        call.vehicle = vehicle;
        // It responds with its blue lights on, and so with its siren (listen). No script of Data
        // switches them, so the engine must; until when is chosen without evidence (probe 51): they
        // stay on at the scene and go off when it returns to base.
        if (prototype_of(call.prototype).blue_lights) switch_lights(world, vehicle, true, true, name);
        acknowledge("VehicleArrived", vehicle);
        if (call.meets) call.target = meeting_place(call.entry);
        call.stage = Call::Stage::arrived;
        if (call.entry.length > 0) {
            Vec3 end = at;
            for (std::size_t i = 0; i < 3; ++i) {
                const float along = way[i] * call.entry.length;
                end[i] += along;
            }
            if (call.meets) end = call.target;
            push(world, vehicle, Insert::append, Action{.type = Action::Type::move, .target = end, .straight = true});
        }
        if (!call.meets) push(world, vehicle, Insert::append, Action{.type = Action::Type::move, .target = call.target});
        tell("OnSquadVehicleArrived", vehicle);
        for (const Entity person : crew) tell("OnSquadArrived", person);
    }

    // Vehicles that reached their exit on a return to base leave the map with their occupants,
    // in the order they reached it. The mission's OnMissionLeft runs for each occupant, passengers
    // then transports, then for the vehicle, and nothing is refunded, as in the third probe run.
    void leave() {
        std::vector<Entity> leaving;
        leaving.swap(world.leaving);
        for (const Entity vehicle : leaving) {
            if (!alive(world, vehicle)) continue;
            std::vector<Entity> occupants;
            if (const Cabin* cabin = world.registry.try_get<Cabin>(vehicle)) {
                occupants = cabin->passengers;
                occupants.insert(occupants.end(), cabin->transports.begin(), cabin->transports.end());
                occupants.insert(occupants.end(), cabin->squad.begin(), cabin->squad.end());
            }
            note(world, "leave map " + label(world, vehicle) + " at " + text(world.registry.get<Position>(vehicle).value) + ", occupants " + std::to_string(occupants.size()));
            for (const Entity occupant : occupants) tell("OnMissionLeft", occupant);
            tell("OnMissionLeft", vehicle);
            if (generator && alive(world, vehicle)) {
                if (const Cabin* cabin = world.registry.try_get<Cabin>(vehicle)) {
                    std::vector<Entity> leaving_with = cabin->passengers;
                    leaving_with.insert(leaving_with.end(), cabin->transports.begin(), cabin->transports.end());
                    for (const Entity person : leaving_with) carried_off(world, *generator, person);
                }
            }
            if (alive(world, vehicle)) remove_object(world, vehicle);
        }
    }

    // Cancelling a call: before it is made, nothing was charged; while its unit travels, the
    // charge is refunded and the unit never comes (chosen without evidence: the manual describes
    // no way to recall a unit on its way, probe 31). A unit on the map is sent home instead.
    void cancel(Call& call) {
        const std::string name = "cancel call " + std::to_string(call.number) + " '" + call.unit + "'";
        switch (call.stage) {
        case Call::Stage::ordered:
            call.stage = Call::Stage::cancelled;
            note(world, name + ": not made, nothing charged");
            break;
        case Call::Stage::travelling:
            call.stage = Call::Stage::cancelled;
            set_money(world, world.money + call.charged, name + ": on its way, refunded " + std::to_string(call.charged));
            std::erase_if(pending, [&](const Order& order) { return order.call == call.number && order.arrives; });
            break;
        case Call::Stage::arrived: note(world, name + " refused: its unit is on the map; send it home"); break;
        case Call::Stage::refused:
        case Call::Stage::cancelled: note(world, name + ": nothing to cancel"); break;
        }
    }

    // ---- Saves (Session::save and resume) ----

    // The members a save holds besides the world, the collision world, the prototypes' marks and
    // the scripts' variables, in the order it holds them. The binding names every member, so that
    // one added fails to compile here until a save holds it or this says why not. Not saved:
    // serial, roots, strings, heights, host, units, kinds, freeplay, tutorial, mission_index, spec_seats,
    // animation_files, scoring and the type identifiers, which the content and the host give
    // again; map_name and loads, which name what resuming loads again; runtime and loading, which
    // loading makes; click, running, unload_asked and asking, which hold nothing where a save is made
    // (save_refusal); presented, the sound player's, which starts empty as the trace does;
    // on_call, the harness's; fire_ref_index, made again from fire_refs; prototypes, read again,
    // keeping what they told and their shapes (Marks).
    auto saved_fields() {
        [[maybe_unused]] auto& [serial, roots, map_name, strings, world, floor, heights, host, runtime, loads, loading, commands, by_name, missions, mission, mission_object, click,
                                executed, presented, sounds, heard, sirens, failed, prototypes, animation_files, spec_seats, actor_lists, person_lists, object_lists, pending,
                                units, kinds, freeplay, tutorial, mission_index, hud, notice, agreed, comments_end_ms, base, generator, calls, next_order, counted_ms, issued, created, paused, speed, script_speed, owed, running,
                                unload_asked, asking, on_call, actor, game_object, person, vehicle, command_script, mission_script, vector, move_result, virtual_object, actor_list,
                                person_list, object_list, trigger_actor, path_actor, fire_object, fire_object_list, fire_refs, fire_ref_index, fire_lists, path_class,
                                path_list, vehicle_list, open_house, open_house_list, path_lists, action_callback, outcome, updates, scoring, start_money, score, progress,
                                mission_scoring, person_shape, vehicle_shape, trigger_calls, mission_calls] = *this;
        return std::tie(floor, commands, by_name, missions, mission, mission_object, executed, sounds, heard, sirens, failed, actor_lists, person_lists, object_lists, pending,
                        hud, notice, agreed, comments_end_ms, base, generator, calls, next_order, counted_ms, issued, created, paused, speed, script_speed, owed, fire_refs, fire_lists, path_lists, outcome, updates,
                        start_money, score, progress, person_shape, vehicle_shape, trigger_calls, mission_calls);
    }

    // What a prototype told the trace once and the shape its body got, which a save keeps of it.
    struct Marks {
        bool commands = false, class_ = false, boxes = false, physics = false, fire = false;
        std::optional<std::uint32_t> shape;
    };
    friend void io(Archive& a, Marks& marks) {
        auto& [commands, class_, boxes, physics, fire, shape] = marks;
        fields(a, commands, class_, boxes, physics, fire, shape);
    }
    friend void io(Archive& a, ActorQuery& query) {
        auto& [name, types] = query;
        fields(a, name, types);
    }
    friend void io(Archive& a, Order& order) {
        auto& [due_ms, number, command, caller, caller_label, target, target_label, point, child, scripted, selects, to_selection, names, call, arrives, homes, clears,
               burns, cancels, toggles_lights, caller_name, target_name, view, enters, hud, answer] = order;
        fields(a, due_ms, number, command, caller, caller_label, target, target_label, point, child, scripted, selects, to_selection, names, call, arrives, homes, clears,
               burns, cancels, toggles_lights, caller_name, target_name, view, enters, hud, answer);
    }
    friend void io(Archive& a, Call& call) {
        auto& [number, unit, meets, chosen, id, target, stage, arrives_ms, charged, prototype, entry, space, loadspace, speed, crew, vehicle] = call;
        fields(a, number, unit, meets, chosen, id, target);
        auto raw = static_cast<std::uint8_t>(stage);
        io(a, raw);
        if (raw > static_cast<std::uint8_t>(Call::Stage::cancelled)) a.fail("a call's stage of " + std::to_string(raw));
        stage = static_cast<Call::Stage>(raw);
        fields(a, arrives_ms, charged, prototype, entry, space, loadspace, speed, crew, vehicle);
    }
    friend void io(Archive& a, TriggerCall& call) {
        auto& [at_ms, lines] = call;
        fields(a, at_ms, lines);
    }

    // A save read and checked, which loads nothing: what resume puts back.
    struct Decoded {
        std::string map;
        std::uint64_t map_digest = 0, host_digest = 0;
        std::vector<std::string> roots;
        // Each load: its logical name, the root that held it, and its file's digest.
        std::vector<std::tuple<std::string, std::uint64_t, std::uint64_t>> loads;
        std::unique_ptr<State> state = std::make_unique<State>();  // Its world and saved members.
        std::optional<CollisionState> collision;
        std::map<std::string, Marks> marks;
        script::Image image;  // The scripts' variables.
    };
    static Decoded decode(std::string_view bytes, std::string_view name);
    // The digest of a file the roots hold, 0 for a name no root holds, as a map a test makes.
    std::uint64_t file_digest(std::string_view logical) const;
    // The names of the host's types in order, whose identifiers scripts' values and handles hold.
    std::uint64_t host_digest() const;
    std::optional<std::string> save_refusal() const;
    std::string save();
    void restore(Decoded&& decoded, std::string_view name);
};

void Session::State::load_world(std::vector<std::filesystem::path> search, const content::E4mMap& map, std::string_view map_name) {
    unload_world();
    world.trace.clear();
    executed.clear();
    failed = false;
    clear(world);
    roots = std::move(search);
    this->map_name = map_name;
    heights = {map.height_columns, map.height_rows, map.heights};
    read_vehicle_spec();
    read_materials();
    // English: the installation's em4.cfg sets s_language to en, and Data/Lang holds no other.
    strings = content::load_game_strings(roots, "en");

    // An object's commands are the map's list, or its prototype's when the map's is empty. In the
    // 12 placed objects of the base maps that have a list, the list replaces the prototype's;
    // whether an empty one means none or the prototype's is not known.
    std::size_t counts[6]{};
    floor = spawn(world, Identity{.kind = Kind::floor}, {}, {});
    std::vector<std::pair<Entity, const content::E4mObject*>> placed_all, movers;
    // In the order of their IDs, not the file's: the original's lists of objects and persons are.
    std::vector<const content::E4mObject*> by_id;
    for (const content::E4mObject& placed : map.objects) by_id.push_back(&placed);
    std::ranges::stable_sort(by_id, {}, &content::E4mObject::id);
    for (const content::E4mObject* const each : by_id) {
        const content::E4mObject& placed = *each;
        std::vector<std::string> commands = placed.commands.empty() ? commands_of(placed.prototype) : placed.commands;
        const Kind kind = kind_of(placed.type);
        ++counts[static_cast<int>(kind)];
        const Entity entity = spawn(world, Identity{.kind = kind, .map_id = placed.id, .name = placed.name, .prototype = placed.prototype, .mover = {}, .placed = true}, on_ground(kind, placed.position), std::move(commands));
        if (kind == Kind::vehicle) {
            Cabin& cabin = world.registry.emplace<Cabin>(entity, cabin_of(placed.prototype));
            if (const auto spec = spec_seats.find(lower(placed.prototype)); spec != spec_seats.end()) std::tie(cabin.passenger_seats, cabin.transport_seats) = spec->second;
            cabin.energy = placed.energy;
            cabin.max_energy = placed.max_energy;
        }
        if (kind == Kind::person) world.registry.emplace<Traits>(entity, traits_of(placed.prototype, &placed));
        if (kind == Kind::person) set_animation(world, entity, placed.animation);
        if (kind == Kind::person && placed.gangster) world.registry.emplace<Armed>(entity, armed_of(*placed.gangster));
        if (placed.flags != 0) world.registry.emplace<Flags>(entity, placed.flags);
        give_fire(entity, kind, placed.prototype, placed.rotation);
        world.placed_facings.emplace(placed.id, facing_of(placed.rotation));
        if ((kind == Kind::person || kind == Kind::vehicle) && squad(placed.prototype, kind)) world.registry.emplace<Selectable>(entity);
        placed_all.emplace_back(entity, &placed);
        if (kind == Kind::person || kind == Kind::vehicle) movers.emplace_back(entity, &placed);
        world.next_id = std::max(world.next_id, placed.id + 1);
    }
    note(world, "map " + std::string(map_name) + ": " + std::to_string(map.objects.size()) + " objects, " + std::to_string(counts[static_cast<int>(Kind::person)]) +
                    " persons, " + std::to_string(counts[static_cast<int>(Kind::vehicle)]) + " vehicles, " + std::to_string(counts[static_cast<int>(Kind::house)]) + " houses");
    // A vehicle the map flags OF_PERSON_ENCLOSED encloses the one person named so.
    for (const auto& [entity, placed] : placed_all) {
        if (placed->enclosed.empty() || !(placed->flags & enclosed_flag)) continue;
        std::vector<Entity> named = objects_named(placed->enclosed);
        std::erase_if(named, [&](Entity other) { return kind(other) != Kind::person; });
        if (named.size() == 1) world.registry.emplace<Enclosing>(entity, named[0]);
        else note(world, label(world, entity) + " encloses no one: " + std::to_string(named.size()) + " persons are named '" + placed->enclosed + "'");
    }
    // An object the map has lying on a person lies on the one person named so (Blocking).
    for (const auto& [entity, placed] : placed_all) {
        if (placed->blocks.empty()) continue;
        std::vector<Entity> named = objects_named(placed->blocks);
        std::erase_if(named, [&](Entity other) { return kind(other) != Kind::person; });
        if (named.size() == 1) world.registry.emplace<Blocking>(entity, named[0]);
        else note(world, label(world, entity) + " lies on no one: " + std::to_string(named.size()) + " persons are named '" + placed->blocks + "'");
    }
    // The maps give every person an animation, "none" for some; a person made without a map file
    // may have an empty one, and sets out at once.
    for (const auto& [entity, placed] : placed_all) {
        if (kind(entity) == Kind::person && !placed->injured && !placed->dead && !placed->animation.empty()) hold_back(world, entity);
    }
    // Fire objects the map sets burning burn from the start, at temperature 0. The original tells
    // the mission of each before its Start, with an object whose GetID is 0 (third probe run); no
    // installed mission does anything with that, and here it is not told. The map's own fire
    // objects follow every object's; none is set burning in the files (T08 item 4).
    std::size_t fire_objects = 0, objects_with_fire = 0, set_burning = 0;
    for (const auto& [entity, placed] : placed_all) {
        Fire* fire = world.registry.try_get<Fire>(entity);
        if (fire) {
            fire_objects += fire->objects.size();
            ++objects_with_fire;
        }
        for (const std::int32_t id : placed->burning) {
            const auto found = fire ? std::ranges::find(fire->objects, id, &FireObject::id) : std::vector<FireObject>::iterator{};
            if (!fire || found == fire->objects.end()) {
                note(world, "the map sets fire child " + std::to_string(id) + " of " + label(world, entity) + " burning, which its prototype lacks");
            } else if (found->material < 0) {
                note(world, "the map sets fire child " + std::to_string(id) + " of " + label(world, entity) + " burning, which has no material");
            } else {
                ignite(world, entity, static_cast<std::size_t>(found - fire->objects.begin()), "the map");
                fire->reported = true;
                ++set_burning;
            }
        }
    }
    for (const content::E4mFireObject& loose : map.fire_objects) {
        FireObject fire;
        fire.id = static_cast<std::int32_t>(loose.id);
        fire.material = material_index(world, loose.material);
        fire.offset = loose.position;
        fire.inner = loose.inner_radius;
        fire.outer = loose.outer_radius;
        world.loose_fires.emplace_back(loose.name, fire);
    }
    if (fire_objects > 0 || !world.loose_fires.empty()) {
        note(world, "fire: " + std::to_string(world.materials.size()) + " materials; " + std::to_string(fire_objects) + " fire objects on " + std::to_string(objects_with_fire) + " objects, " +
                        std::to_string(set_burning) + " burning; " + std::to_string(world.loose_fires.size()) + " fire objects of the map");
    }
    for (std::size_t i = 0; i < roots.size(); ++i) note(world, "root " + std::to_string(i) + " " + root_label(roots[i]));
    note(world, "step " + number(static_cast<double>(world.step_ms) / 1000) + " s, persons move " + number(world.person_speed) + " units/s, vehicles " +
                    number(world.vehicle_speed));
    world.gates = map.entries_and_exits;
    world.start_view = {.eye = map.start_view.position, .yaw = map.start_view.yaw, .pitch = map.start_view.pitch, .roll = map.start_view.roll};
    world.level.camera.view = world.start_view;
    world.camera_locations = map.cameras;
    world.level.day_s = map.time_of_day[0] * 3600.0 + map.time_of_day[1] * 60.0 + map.time_of_day[2];
    read_units();
    read_mission(map_name);
    scoring = map.scoring;
    start_money = world.money;
    if (!map.streets.empty() || !map.virtual_objects.empty() || !map.paths.empty()) {
        build_navigation(map, movers);
        build_collision(placed_all);
    }
    // A person or vehicle the map places inside a trigger is inside from the start: no entry is
    // traced for it, and it is reported from the first tick, as the original reports the two
    // persons lying in m01's move_plank.
    for (const content::E4mTrigger& shape : map.triggers) {
        Trigger trigger{shape.name, {}, {}, shape.kinds, shape.target};
        for (const auto& point : shape.points) trigger.outline.push_back({point[0], point[1]});
        if (!shape.points.empty()) {
            const auto [low, high] = std::ranges::minmax(shape.points | std::views::transform([](const std::array<float, 3>& point) { return point[2]; }));
            trigger.bottom = low - 100;
            trigger.top = high + shape.height;
        }
        for (const Entity entity : world.spawned) {
            if (enters_triggers(kind(entity)) && reports(world, trigger, entity) && in_trigger(world, trigger, entity)) trigger.inside.push_back(entity);
        }
        note(world, "trigger '" + trigger.name + "': " + std::to_string(trigger.outline.size()) + " points, kinds " + std::to_string(trigger.kinds) +
                        (trigger.kinds & trigger_by_name ? " '" + trigger.target + "'" : "") + ", " + std::to_string(trigger.inside.size()) + " inside");
        world.triggers.push_back(std::move(trigger));
    }
    listen(false);
    runtime = std::make_unique<script::Runtime>(host);
}

void Session::State::build_navigation(const content::E4mMap& map, const std::vector<std::pair<Entity, const content::E4mObject*>>& movers) {
    std::vector<content::TerrainRule> rules;
    std::string missing;
    try {
        rules = content::reading("mod:Specs/terrain.xml", [&] { return content::read_terrain_rules(content::read_file(content::find_logical(roots, "mod:Specs/terrain.xml"))); });
    } catch (const content::Error& error) {
        missing = error.what();
    }
    auto navigation = std::make_shared<Navigation>(game::build_navigation(map, std::move(rules)));
    const auto streets = [&](bool water) { return std::ranges::count_if(map.streets, [&](const content::E4mStreet& street) { return street.water == water && street.points.size() >= 2; }); };
    note(world, "navigation: " + std::to_string(navigation->areas.size()) + " areas, " + std::to_string(streets(false)) + " streets in " + std::to_string(navigation->land.lanes.size()) +
                    " lanes, " + std::to_string(streets(true)) + " waterways in " + std::to_string(navigation->water.lanes.size()) + " lanes, " + std::to_string(navigation->paths.size()) + " paths");
    if (!missing.empty() && !navigation->areas.empty()) note(world, "no terrain rules, so areas restrict nothing: " + missing);
    for (std::size_t i = 0; i < navigation->areas.size(); ++i) {
        if (navigation->terrains[i] < 0 && missing.empty()) note(world, "area " + std::to_string(i) + " '" + navigation->areas[i].name + "' names a terrain the rules lack");
    }

    for (const content::E4mWaitingPoint& point : map.waiting_points) {
        world.level.waiting_points.push_back({point.name, point.position, point.direction, point.size, point.type, point.active, point.probability, point.duration, point.variance});
    }

    // A vehicle placed on a path moves as traffic while it follows it. Nothing in the files gives
    // cars in traffic that class; BH's siren control sets it again on cars that rejoin their path
    // (chosen without evidence, probe 21). Paths are found by their exact name.
    std::map<std::string, std::uint32_t> paths;
    for (std::uint32_t i = 0; i < navigation->paths.size(); ++i) paths.try_emplace(navigation->paths[i].name, i);
    std::size_t persons = 0, vehicles = 0, lacking = 0;
    for (const auto& [entity, placed] : movers) {
        Identity& identity = world.registry.get<Identity>(entity);
        const bool vehicle = identity.kind == Kind::vehicle;
        identity.mover = class_of(placed->prototype, identity.kind);
        if (placed->path.empty()) continue;
        const auto path = paths.find(placed->path);
        if (path == paths.end()) {
            ++lacking;
            continue;
        }
        if (vehicle) identity.mover = content::MoverClass::traffic;
        world.registry.emplace<PathFollow>(entity, join_path(*navigation, path->second, vehicle, placed->position));
        ++(vehicle ? vehicles : persons);
    }
    if (persons + vehicles + lacking > 0) {
        note(world, "following paths: persons " + std::to_string(persons) + ", vehicles " + std::to_string(vehicles) + "; naming a path the map lacks " + std::to_string(lacking));
    }

    // The walkable ground, around the boxes of the objects the map places whose terrain is closed.
    // Persons and vehicles move and are left out, and objects spawned or deleted later change
    // nothing (both chosen without evidence, probe 24).
    WalkInput input{&navigation->heights, {}, &navigation->areas, walk_extent(map)};
    WalkInput driven = input;
    const auto closed = [&](const std::string& terrain, content::MoverClass mover) {
        const auto rule = std::ranges::find(navigation->rules, terrain, &content::TerrainRule::name);
        return rule == navigation->rules.end() || rule->factors[static_cast<std::size_t>(mover)].value_or(0) == 0;
    };
    std::size_t blocking = 0;
    for (const content::E4mObject& placed : map.objects) {
        const Kind kind = kind_of(placed.type);
        if (kind == Kind::person || kind == Kind::vehicle) continue;
        const std::vector<content::RouterBox>& boxes = boxes_of(placed.prototype);
        if (boxes.empty()) continue;
        const std::string& terrain = prototype_of(placed.prototype).terrain;
        const bool walked = !closed(terrain, content::MoverClass::squad), driveable = !closed(terrain, content::MoverClass::truck);
        blocking += !walked || !driveable;
        for (const content::RouterBox& box : boxes) {
            const std::array<Vec3, 8> corners = place_box(box, placed);
            if (!walked) input.obstacles.push_back(corners);
            if (!driveable) driven.obstacles.push_back(corners);
        }
    }
    navigation->persons = std::make_shared<const WalkMesh>(build_walk_mesh(input, person_agent, *world.jobs));
    navigation->vehicles = std::make_shared<const WalkMesh>(build_walk_mesh(driven, vehicle_agent, *world.jobs));
    const auto described = [](const WalkMesh& mesh) { return std::to_string(mesh.tiles) + " tiles, " + std::to_string(mesh.polygons) + " polygons"; };
    note(world, "walkable ground: " + std::to_string(input.obstacles.size()) + " boxes of " + std::to_string(blocking) + " objects; persons " + described(*navigation->persons) +
                    "; vehicles " + described(*navigation->vehicles));
    world.terrains = std::make_shared<const std::vector<std::int32_t>>(navigation->terrains);
    world.navigation = std::move(navigation);
}

void Session::State::build_collision(const std::vector<std::pair<Entity, const content::E4mObject*>>& placed) {
    world.collision = std::make_unique<Collision>();
    world.collision->ground(world.navigation->heights);
    std::size_t objects = 0, movers = 0;
    for (const auto& [entity, object] : placed) {
        const Kind of = kind(entity);
        // The birds the maps have fly 800 units above the ground meet no one, not even each other,
        // as in the third probe run.
        constexpr std::uint32_t animal = 5;
        if (object->role == animal && object->position[2] - ground(object->position[0], object->position[1]) > 50) continue;
        const std::optional<std::uint32_t> shape = shape_for(object->prototype, of);
        if (!shape) continue;
        embody(world, entity, *shape, object->rotation);
        ++(of == Kind::person || of == Kind::vehicle ? movers : objects);
    }
    note(world, "collision: bodies for " + std::to_string(objects) + " objects and " + std::to_string(movers) + " persons and vehicles, " +
                    std::to_string(world.collision->shapes()) + " shapes");
}

void Session::State::unload_world() {
    unload_asked = false;
    if (!runtime) return;
    // Destructors run newest load first, as the reverse of construction. When the original runs
    // them is not known (probe 4). An unload asked for while they run is this one.
    ++running;
    for (std::size_t i = loads.size(); i-- > 0;) {
        note(world, "unload " + std::to_string(i + 1) + " " + loads[i].logical);
        const std::vector<script::RuntimeError> errors = runtime->unload(*loads[i].module);
        for (const script::RuntimeError& error : errors) report(error);
        failed = failed || !errors.empty();
    }
    --running;
    unload_asked = false;
    std::vector<Load>().swap(loads);
    runtime.reset();
    std::vector<Command>().swap(commands);
    by_name.clear();
    std::vector<std::string>().swap(missions);
    mission.reset();
    mission_object.clear();
    std::vector<std::filesystem::path>().swap(roots);
    heights = {};
    floor = {};
    std::vector<Order>().swap(pending);
    next_order = 0;
    counted_ms = -1;
    issued = created = 0;
    trigger_calls.clear();
    mission_calls.clear();
    outcome = Outcome::running;
    updates = false;
    scoring = {};
    start_money = 0;
    score.reset();
    std::vector<std::string>().swap(path_lists);
    prototypes.clear();
    animation_files.clear();
    person_shape.reset();
    vehicle_shape.reset();
    std::vector<ActorQuery>().swap(actor_lists);
    std::vector<std::vector<Handle>>().swap(person_lists);
    std::vector<std::vector<Handle>>().swap(object_lists);
    std::vector<FireRef>().swap(fire_refs);
    fire_ref_index.clear();
    std::vector<std::string>().swap(fire_lists);
    std::vector<UnitFile>().swap(units);
    kinds.clear();
    std::vector<Call>().swap(calls);
    std::vector<Presented>().swap(presented);
    sounds = 0;
    std::vector<std::uint8_t>().swap(heard);
    std::vector<std::uint8_t>().swap(sirens);
    base.clear();
    freeplay = true;
    tutorial = false;
    mission_index = 0;
    hud = {};
    notice.clear();
    agreed = false;
    comments_end_ms = 0;
    generator.reset();
    spec_seats.clear();
    click.reset();
    paused = false;
    speed = 1;
    script_speed = 1;
    owed = {};
    clear(world);
}

void Session::State::register_host() {
    actor = host.add_class("Actor");
    game_object = host.add_class("GameObject", "Actor");
    person = host.add_class("Person", "GameObject");
    vehicle = host.add_class("Vehicle", "GameObject");
    // A path of the map as mission 01 keeps its workers' escape paths, from a PathList.
    path_class = host.add_class("Path");
    path_list = host.add_class("PathList");
    vehicle_list = host.add_class("VehicleList");
    // An open house of the map, which missions 2, 3, 10, 15 and 17 reach by casting and wrapping.
    // A script can mark a person as in one (SetEnteredHouseID); no one enters one by itself.
    open_house = host.add_class("OpenHouse", "GameObject");
    object_list = host.add_class("GameObjectList");
    // Scripts reach virtual objects as Actors from an ActorList. No script names VirtualObject.
    virtual_object = host.add_class("VirtualObject", "Actor");
    // Likewise triggers and paths. No script names these classes; the scripts' Path is the class
    // above.
    trigger_actor = host.add_class("TriggerActor", "Actor");
    path_actor = host.add_class("PathActor", "Actor");
    actor_list = host.add_class("ActorList");
    // A vehicle's passengers or transports as GetPassengers and GetTransports return them.
    person_list = host.add_class("PersonList");
    // A fire object, an object's fire child or one the map places alone. Scripts call Actor's
    // IsValid and GetPosition on it as well as its own functions.
    fire_object = host.add_class("FireObject", "Actor");
    fire_object_list = host.add_class("FireObjectList");
    // Enumerations scripts declare variables and fields of: PushActionMove's door, and the
    // vehicle type Install keeps.
    host.add_enum("TargetPoint");
    host.add_enum("VehicleType");
    command_script = host.add_class("CommandScript");
    mission_script = host.add_class("MissionScript");
    vector = host.add_struct("struct Vector { float x; float y; float z; };");
    // What CheckMoveConditions returns, with the fields base MoveTo reads. The class of
    // EnterHouse and LeaveHouse is not known; scripts only take their address.
    move_result = host.add_struct(
        "struct MoveResult { int Mode; Vector Target; Vector Intermediate1; Vector Intermediate2; GameObject EnterHouse; GameObject LeaveHouse; bool UnInstall; "
        "bool BasketDown; };");
    // What the mission's action callbacks receive, with the fields missions read (inventory section
    // 3). In C++ terms the four values are a union; the host fills the one it means (tell_actions).
    host.add_struct("struct ActionParameter { int iValue; float fValue; bool bValue; void* pValue; };");
    action_callback = host.add_struct("struct ActionCallback { GameObject* Owner; ActionParameter Parameters[8]; };");
    // What GetSuccessComment receives (score_mission), its members in the order Em4.exe names them.
    mission_scoring = host.add_struct(
        "struct Mission::MissionScoring { float Efficiency; float TimeResult; float BudgetResult; float ThingsResult; float PersonResult; };");

    host.add_constant("NULL", 0);
    host.add_constant("PERSONSTATE_NORMAL", 0);
    // GetBurningStatus's values (burnt_state).
    host.add_constant("OBS_HALFBURNED", half_burned);
    host.add_constant("OBS_FULLBURNED", full_burned);
    for (const Insertion& known : insertions) host.add_constant(known.name, known.value);
    for (const auto& [name, value] : actor_types) host.add_constant(name, value);
    enumeration(host, {"MOVE_ABORT", "MOVE_HOUSE_TO_HOUSE", "MOVE_HOUSE_TO_POSITION", "MOVE_INTO_HOUSE", "MOVE_TO_POSITION"}, 0);
    // The families command constructors pass to their set-up calls.
    for (const auto& [name, restriction] : flag_restrictions) host.add_constant(name, restriction.first);
    for (const auto& [name, value] : state_restrictions) host.add_constant(name, value);
    for (const auto& [name, value] : existences) host.add_constant(name, value);
    for (const auto& [name, value] : command_groups) host.add_constant(name, value);
    for (const auto& [name, value] : {std::pair{"CFN_IGNORE", 0}, std::pair{"CFN_NEEDED", +hose_needed}, std::pair{"CFN_FAIL", +hose_fails}}) host.add_constant(name, value);
    for (const auto& [name, bit] : object_flags) host.add_constant(name, static_cast<std::int32_t>(bit));
    host.add_constant("EQUIP_NONE", 0);
    for (const Equipment& known : equipment) host.add_constant(known.name, known.value);
    // The classes SetTerrain gives, as their numbers in Specs/terrain.xml's order. Scripts never
    // use the numbers. TERRAIN_TRACKVEHICLE is taken for the track class, which Data gives trains
    // (chosen without evidence). TERRAIN_RAISE and TERRAIN_SOFTEN are the editor's brush modes.
    for (const auto& [name, mover] : {std::pair{"TERRAIN_ANYTHING", content::MoverClass::anything}, std::pair{"TERRAIN_CAR", content::MoverClass::car},
                                      std::pair{"TERRAIN_OFFROAD", content::MoverClass::offroad}, std::pair{"TERRAIN_TRACKVEHICLE", content::MoverClass::track},
                                      std::pair{"TERRAIN_BOAT", content::MoverClass::boat}, std::pair{"TERRAIN_TRAFFIC", content::MoverClass::traffic}}) {
        host.add_constant(name, static_cast<std::int32_t>(mover));
    }
    for (const auto& [name, type] : vehicle_types) host.add_constant(name, type);
    for (const auto& [name, value] : target_points) host.add_constant(name, value);
    // A person's Role, the editor's Person Role: 1 on every civilian prototype, 2 on every person of
    // a squad folder, 3 on Data's rebels and street racer, 5 on every animal; no prototype holds 4,
    // which scripts set on persons in water (T08 item 3).
    for (const auto& [name, role] : {std::pair{"ROLE_CIVILIAN", 1}, std::pair{"ROLE_SQUAD", 2}, std::pair{"ROLE_GANGSTER", 3}, std::pair{"ROLE_DROWNING", 4}, std::pair{"ROLE_ANIMAL", 5}}) {
        host.add_constant(name, role);
    }
    // A person's kind, which scripts keep in variables of this type.
    host.add_enum("PersonType");
    for (std::size_t i = 0; i < std::size(person_types); ++i) {
        if (!person_types[i].second.empty()) host.add_constant(person_types[i].second, static_cast<std::int32_t>(i));
    }
    for (std::size_t i = 0; i < std::size(injure_reasons); ++i) host.add_constant(injure_reasons[i], static_cast<std::int32_t>(i));
    host.add_enum("PersonBehaviour");
    for (std::size_t i = 0; i < std::size(behaviour_names); ++i) host.add_constant(behaviour_names[i], static_cast<std::int32_t>(i));
    // What OnCheckMoveCollision returns, this host's own values: scripts use only the names.
    host.add_enum("MoveCollCheck");
    enumeration(host, {"MCC_HALT_CONTINUE", "MCC_IGNORE_CONTINUE", "MCC_HALT_DONE"}, 0);
    for (std::size_t i = 0; i < std::size(collision_modes); ++i) host.add_constant(collision_modes[i].first, static_cast<std::int32_t>(i));
    for (const auto& [name, value] : object_types) {
        if (!name.empty()) host.add_constant(name, value);
    }
    // What GetMissionState and the action callbacks return, with the values the first probe run
    // read (inventory section 8).
    host.add_enum("MissionState");
    enumeration(host, {"MISSION_RUNNING", "MISSION_SUCCEEDED", "MISSION_FAILED"}, 0);
    host.add_enum("ActionCallbackResult");
    enumeration(host, {"ACTION_CONTINUE", "ACTION_SKIP"}, 0);
    // What OnPathFinished returns, with the values the first probe run read.
    host.add_enum("PathFinishedAction");
    host.add_constant("PATH_DEFAULT", 0);
    host.add_constant("PATH_DELETE", 1);
    host.add_constant("PATH_RESTART", 2);
    host.add_constant("PATH_STOP", 3);

    host.alive = [this](const Handle& handle) {
        if (handle.type == command_script) return handle.index < commands.size() && handle.generation == part_generation();
        if (handle.type == mission_script) return handle.index < missions.size() && handle.generation == part_generation();
        if (handle.type == virtual_object) return world.navigation && handle.index < world.navigation->areas.size() && handle.generation == part_generation();
        if (handle.type == trigger_actor) return handle.index < world.triggers.size() && handle.generation == part_generation();
        if (handle.type == path_actor) return world.navigation && handle.index < world.navigation->paths.size() && handle.generation == part_generation();
        if (handle.type == actor_list) return handle.index < actor_lists.size() && handle.generation == part_generation();
        if (handle.type == person_list) return handle.index < person_lists.size() && handle.generation == part_generation();
        if (handle.type == object_list) return handle.index < object_lists.size() && handle.generation == part_generation();
        if (handle.type == fire_object) return handle.index < fire_refs.size() && handle.generation == part_generation() && fire_alive(world, fire_refs[handle.index]);
        if (handle.type == fire_object_list) return handle.index < fire_lists.size() && handle.generation == part_generation();
        if (handle.type == path_class) return world.navigation && handle.index < world.navigation->paths.size() && handle.generation == part_generation();
        if (handle.type == path_list) return handle.index < path_lists.size() && handle.generation == part_generation();
        if (handle.type == vehicle_list) return handle.index < object_lists.size() && handle.generation == part_generation();
        if (handle.type == open_house_list) return handle.index < object_lists.size() && handle.generation == part_generation();
        const Entity entity = entity_of(handle);
        return alive(world, entity) && type_of(kind(entity)) == handle.type;
    };

    // The engine's rewrite gives each object's base constructor the class's and the object's
    // names (inventory section 3). Every object of a command file gets its own command.
    add("CommandScript(const char*, const char*)", [this](HostCall& call) -> Value {
        const std::string name(call.text(1));
        note(world, "enter " + name + "::" + name + "() [load " + std::to_string(loading + 1) + "]");
        const auto index = static_cast<std::uint32_t>(commands.size());
        commands.push_back({.name = name, .load = loading, .icon = {}, .cursor = {}, .possible_equipment = {}});
        return script::Object{command_script, Handle{command_script, index, part_generation()}};
    });
    add("void CommandScript::SetValidTargets(int)", [this](HostCall& call) -> Value {
        command(call).valid_targets = call.integer(0);
        return {};
    });
    // The other set-up calls of command constructors, which configure the command bar, the cursor
    // and which units and targets the command is offered for (offered, fitting).
    for (const auto& [signature, member] : {std::pair{"void CommandScript::SetIcon(const char*)", &Command::icon}, std::pair{"void CommandScript::SetCursor(const char*)", &Command::cursor}}) {
        add(signature, [this, member = member](HostCall& call) -> Value {
            command(call).*member = call.text(0);
            return {};
        });
    }
    for (const auto& [signature, member] :
         {std::pair{"void CommandScript::SetGroupID(int)", &Command::group}, std::pair{"void CommandScript::SetPriority(int)", &Command::priority},
          std::pair{"void CommandScript::SetRestrictions(int)", &Command::restrictions}, std::pair{"void CommandScript::SetRestrictions2(int)", &Command::restrictions2},
          std::pair{"void CommandScript::SetPossibleCallers(int)", &Command::possible_callers}, std::pair{"void CommandScript::SetPossibleExists(int)", &Command::possible_exists},
          std::pair{"void CommandScript::SetNeedsConnectedHose(int)", &Command::hose}, std::pair{"void CommandScript::SetNeedsCarWithFlagSet(int)", &Command::giver}}) {
        add(signature, [this, member = member](HostCall& call) -> Value {
            command(call).*member = call.integer(0);
            return {};
        });
    }
    add("void CommandScript::SetPossibleEquipment(int)", [this](HostCall& call) -> Value {
        command(call).possible_equipment = call.integer(0);
        return {};
    });
    for (const auto& [signature, member] : {std::pair{"void CommandScript::SetGroupLeader(bool)", &Command::group_leader}, std::pair{"void CommandScript::SetKeepAsCurrentCommand(bool)", &Command::stays_current},
                                            std::pair{"void CommandScript::SetDoubleClickable(bool)", &Command::double_clickable}}) {
        add(signature, [this, member = member](HostCall& call) -> Value {
            command(call).*member = call.boolean(0);
            return {};
        });
    }
    // What the first two do is not known. The third gives the objects a chosen command takes an
    // outline, which is not drawn. The fourth is not followed: units stay selected whatever they are
    // ordered, as the tutorial has the firefighter take one order after another, of which the first
    // four do not call it, without selecting them again.
    for (const char* signature : {"void CommandScript::SetSelfClickActivation(bool)", "void CommandScript::SetActivationByLeftClick(bool)",
                                  "void CommandScript::SetHighlightingEnabled(bool)", "void CommandScript::SetDeselectCaller(bool)"}) {
        add(signature, [](HostCall&) -> Value { return {}; });
    }

    add("MissionScript(const char*, const char*)", [this](HostCall& call) -> Value {
        const std::string name(call.text(1));
        note(world, "enter " + name + "::" + name + "() [load " + std::to_string(loading + 1) + "]");
        const auto index = static_cast<std::uint32_t>(missions.size());
        missions.push_back(name);
        return script::Object{mission_script, Handle{mission_script, index, part_generation()}};
    });

    add("Vector(float, float, float)", [this](HostCall& call) -> Value {
        return make_vector(call, {static_cast<float>(call.real(0)), static_cast<float>(call.real(1)), static_cast<float>(call.real(2))});
    });
    // The operators Data's scripts apply to vectors: a difference of positions, a sum, and a
    // vector times a number, always in that order (inventory section 4). Component by component
    // in float, one IEEE operation each. Which others the engine's Vector has, and in which
    // precision, is probe A in inventory section 4.
    add("Vector operator+(Vector, Vector)", [this](HostCall& call) -> Value {
        const Vec3 a = point_of(call.arguments[0]), b = point_of(call.arguments[1]);
        return make_vector(call, {a[0] + b[0], a[1] + b[1], a[2] + b[2]});
    });
    add("Vector operator-(Vector, Vector)", [this](HostCall& call) -> Value {
        const Vec3 a = point_of(call.arguments[0]), b = point_of(call.arguments[1]);
        return make_vector(call, {a[0] - b[0], a[1] - b[1], a[2] - b[2]});
    });
    add("Vector operator*(Vector, float)", [this](HostCall& call) -> Value {
        const Vec3 a = point_of(call.arguments[0]);
        const auto k = static_cast<float>(call.real(1));
        return make_vector(call, {a[0] * k, a[1] * k, a[2] * k});
    });

    add("int Actor::GetType()", [this](HostCall& call) -> Value {
        const TypeId type = std::get<script::Object>(call.self).handle.type;
        if (type == virtual_object) return actor_virtual;
        if (type == path_actor) return actor_path;
        if (type == trigger_actor) return actor_trigger;
        return actor_flag(kind(self(call)));
    });
    // The number of the hose joining a person to a hydrant, which both give, else 0. Scripts test it
    // with > 0 and compare a person's with its hydrant's.
    add("int GameObject::GetFirehoseID()", [this](HostCall& call) -> Value {
        const Hose* hose = world.registry.try_get<Hose>(self(call));
        return static_cast<std::int32_t>(hose ? hose->id : 0);
    });
    // Command names compare without case: base scripts name 10 commands in another case, such as
    // putincar (inventory section 3, probe 2).
    add("bool GameObject::HasCommand(const char*)", [this](HostCall& call) -> Value {
        const std::string wanted = lower(call.text(0));
        const auto* held = world.registry.try_get<Commands>(self(call));
        return held && std::ranges::any_of(held->names, [&](const std::string& name) { return lower(name) == wanted; });
    });
    // A command an object holds is enabled unless a script disabled it (EnableCommand). Data's
    // RemoveEquipment asks it of HolsterWeapon.
    add("bool GameObject::IsCommandEnabled(const char*)", [this](HostCall& call) -> Value {
        const std::string wanted = lower(call.text(0));
        const auto* held = world.registry.try_get<Commands>(self(call));
        return held && !std::ranges::contains(held->disabled, wanted) && std::ranges::any_of(held->names, [&](const std::string& name) { return lower(name) == wanted; });
    });
    add("void GameObject::PushActionMove(int, Vector, bool)", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        if (kind(entity) != Kind::person && kind(entity) != Kind::vehicle) throw HostError(label(world, entity) + " cannot move");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::move, .target = point_of(call.arguments[1]), .flag = call.boolean(2)});
        return {};
    });
    add("void GameObject::PushActionWait(int, float)", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        const double seconds = call.real(1);
        if (!(seconds >= 0) || seconds > 1e6) throw HostError("a wait of " + number(seconds) + " s");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::wait, .remaining_ms = static_cast<std::int64_t>(std::llround(seconds * 1000))});
        return {};
    });
    // Follows a path of the map as an action (use_path), at a speed in the path's units, 0 for the
    // path's own: the installed scripts pass 0 for trains and a van, and 4 to 6.5 for persons and
    // getaway cars, as the maps store for each (the unit chosen without evidence, probe 50). The
    // mission hears of its end (OnPathFinished).
    add("void GameObject::PushActionUsePath(int, const char*, float)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        if (kind(entity) == Kind::house || kind(entity) == Kind::open_house) throw HostError(label(world, entity) + " cannot follow a path");
        const std::vector<std::uint32_t> paths = paths_named(lower(call.text(1)));
        if (paths.empty()) throw HostError("no path is named '" + std::string(call.text(1)) + "'");
        const double speed = call.real(2);
        if (!(speed >= 0) || speed > 1e4) throw HostError("a path speed of " + number(speed));
        push(world, entity, insertion(call.integer(0)),
             Action{.type = Action::Type::use_path, .object_label = world.navigation->paths[paths[0]].name, .path = paths[0], .path_speed = static_cast<float>(speed)});
        return {};
    });
    // A helicopter flies along a path as it would follow it on the ground, at the path's own speed
    // and heights (chosen without evidence).
    add("void GameObject::PushActionFlyTo(int, Path*)", [this](HostCall& call) -> Value {
        const Entity entity = vehicle_at(std::get<script::Object>(call.self).handle, "the helicopter");
        const Handle path = call.handle(1);
        if (path.type == 0) throw HostError("the path is null");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::use_path, .object_label = world.navigation->paths.at(path.index).name, .path = path.index});
        return {};
    });
    // An action that never ends, which holds its owner until another replaces or removes it:
    // mission 20 holds its drifting ship and drowning person off their paths with it at the start
    // and lets the ship go with PushActionWait(ACTION_REPLACEFIRST, 1.f) in its second scene.
    add("void GameObject::PushActionNOP(int)", [this](HostCall& call) -> Value {
        push(world, placed_at(std::get<script::Object>(call.self).handle, "the object"), insertion(call.integer(0)), Action{.type = Action::Type::nop});
        return {};
    });
    // Plays an animation once as an action, which ends after the animation's length
    // (animation_ms).
    add("void GameObject::PushActionInterruptAnim(int, const char*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        const std::int64_t ms = animation_ms(entity, call.text(1));
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::interrupt_anim, .remaining_ms = ms, .command = std::string(call.text(1))});
        return {};
    });
    // Deletes the object when the action starts, with the actions queued behind it.
    add("void GameObject::PushActionDeleteOwner(int)", [this](HostCall& call) -> Value {
        push(world, self(call), insertion(call.integer(0)), Action{.type = Action::Type::delete_owner});
        return {};
    });
    // Runs the command's PushActions when the action starts, with the object as caller, the given
    // target and childID, and the action ends when it returns. Scripts use it to run a command
    // after the actions queued before it. Its last argument is kept and printed; its meaning is
    // unknown.
    add("void GameObject::PushActionExecuteCommand(int, const char*, Actor*, int, bool)", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        const Entity target = object_at(call.handle(2), "the target");
        push(world, entity, insertion(call.integer(0)),
             Action{.type = Action::Type::execute, .flag = call.boolean(4), .command = std::string(call.text(1)), .object = target, .object_label = label(world, target),
                    .child = call.integer(3)});
        return {};
    });
    add("void GameObject::PushActionExecuteCommand(int, const char*, Actor*)", [this](HostCall& call) -> Value {
        const Entity target = object_at(call.handle(2), "the target");
        push(world, self(call), insertion(call.integer(0)),
             Action{.type = Action::Type::execute, .command = std::string(call.text(1)), .object = target, .object_label = label(world, target)});
        return {};
    });
    // A command a script issues runs PushActions alone, inside this call, with childID 0, as on
    // the original: neither the valid targets nor CheckPossible or CheckTarget gate it. LA's
    // MoveTo issues DummyPatrol to end a patrol, and DummyPatrol's CheckPossible and CheckTarget
    // return false; 52 LA Dummy commands that scripts issue set no valid targets.
    add("void Game::ExecuteCommand(const char*, GameObject*, Actor*)", [this](HostCall& call) -> Value {
        const Entity target = object_at(call.handle(2), "the target");
        issue_scripted(call.text(0), object_at(call.handle(1), "the caller"), target, label(world, target), 0);
        return {};
    });
    add("void Game::RemoveGameObject(GameObject*)", [this](HostCall& call) -> Value {
        remove_object(world, object_at(call.handle(0), "the object"));
        return {};
    });
    // An object of the prototype, holding the prototype's commands, under the name given and the
    // next free ID (the IDs are chosen, probe 15). Until a script moves it, it stands unturned at
    // (-65500, 65500, -65500), as on the original (inventory section 8, first probe run); an undo
    // frees its body with its slot. CreateVehicle and CreatePerson, which LA Mod's, BH's and MT's
    // dispatch commands and MT's missions call, make a vehicle with its prototype's seats and
    // doors and a person the same way, at the same place. A path without the prefix mod: makes
    // nothing, and gives a null object, as in the third probe run.
    for (const auto& [signature, kind_made] : {std::pair{"GameObject Game::CreateObject(const char*, const char*)", Kind::object},
                                          std::pair{"Vehicle Game::CreateVehicle(const char*, const char*)", Kind::vehicle},
                                          std::pair{"Person Game::CreatePerson(const char*, const char*)", Kind::person}}) {
        const Kind made = kind_made;
        add(signature, [this, made](HostCall& call) -> Value {
            if (!lower(call.text(0)).starts_with("mod:")) {
                note(world, "create from " + std::string(call.text(0)) + ": nothing, as the path has no mod:");
                return script::Object{type_of(made), {}};
            }
            count(created, objects_per_tick, "objects created");
            return handle_of(create(made, std::string(call.text(0)), std::string(call.text(1)), off_map, {1, 0, 0, 0, 1, 0, 0, 0, 1}));
        });
    }
    // Moves an object at once, a vehicle's occupants with it. 96% of the installed calls pass a
    // Vector; the other forms are not registered.
    add("void GameObject::SetPosition(Vector)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        place(world, entity, on_ground(kind(entity), point_of(call.arguments[0])));
        return {};
    });
    // The budget the specs give the map, which calls spend. LA Mod's dispatch commands and
    // missions read it and set it to charge for units they buy.
    add("int Mission::GetMoneyLeft()", [this](HostCall&) -> Value { return static_cast<std::int32_t>(world.money); });
    add("void Mission::SetMoney(int)", [this](HostCall& call) -> Value {
        set_money(world, call.integer(0), "SetMoney");
        return {};
    });
    // The supervisor's comment on a success that a mission's GetSuccessComment gives none of its
    // own for: one of the five grades of Lang/<language>/supervresult.xml, SUPERV_RES01 best. Each
    // grade has an A and a B wording, and the original takes either at random; here it is always A,
    // so that a run repeats.
    add("const char* Mission::GetDefaultCommentForEfficiency(float)", [](HostCall& call) -> Value {
        const auto efficiency = static_cast<float>(call.real(0));
        const int grade = efficiency >= 0.9f ? 1 : efficiency >= 0.7f ? 2 : efficiency >= 0.5f ? 3 : efficiency >= 0.3f ? 4 : 5;
        return script::text("SUPERV_RES0" + std::to_string(grade) + "A");
    });

    // An area's terrain, by a name in Specs/terrain.xml compared without case. Routes asked for
    // before are asked for again; a mover already on its way keeps its route, and a person stops
    // short of an area newly closed to it (chosen without evidence, probe 23).
    add("void Actor::SetVirtualObjectTerrain(const char*)", [this](HostCall& call) -> Value {
        const Handle handle = std::get<script::Object>(call.self).handle;
        if (handle.type != virtual_object) throw HostError(label(world, self(call)) + " is not a virtual object");
        const std::string name(call.text(0));
        const std::int32_t terrain = find_terrain(world.navigation->rules, name);
        if (terrain < 0) throw HostError("no terrain is named '" + name + "'");
        set_terrain(world, handle.index, terrain);
        return {};
    });
    // An object's class of mover. Base missions 8 and 18 call it on persons and objects too.
    add("void GameObject::SetTerrain(int)", [this](HostCall& call) -> Value {
        const std::int32_t value = call.integer(0);
        if (value < 0 || value >= static_cast<std::int32_t>(content::mover_class_count)) throw HostError("terrain class " + std::to_string(value) + " is not a TERRAIN_* constant");
        set_mover(world, self(call), static_cast<content::MoverClass>(value));
        return {};
    });
    // The actors of a name, compared without case (listed states which and in what order). Scripts
    // fetch gates, water areas, spawn markers, triggers and placed objects this way.
    add("ActorList Game::GetActors(const char*)", [this](HostCall& call) -> Value { return actor_list_of(call.text(0)); });
    // Constructed from a name, as 33 Data calls do, the list GetActors gives.
    add("ActorList(const char*)", [this](HostCall& call) -> Value { return actor_list_of(call.text(0)); });
    add("int ActorList::GetNumActors()", [this](HostCall& call) -> Value { return static_cast<std::int32_t>(listed(call).size()); });
    add("Actor* ActorList::GetActor(int)", [this](HostCall& call) -> Value {
        const std::vector<Handle> actors = listed(call);
        const std::int32_t i = call.integer(0);
        if (i < 0 || static_cast<std::size_t>(i) >= actors.size()) throw HostError("actor " + std::to_string(i) + " of a list of " + std::to_string(actors.size()));
        return script::Object{actor, actors[static_cast<std::size_t>(i)]};
    });

    // Decides how a unit reaches the target of a move. This world has no houses to enter or
    // leave and nothing in the way, so a person or vehicle goes straight to the clicked point.
    // Anything else cannot move (chosen without evidence; probe 9).
    add("MoveResult Commands::CheckMoveConditions(GameObject*, Actor*, int)", [this](HostCall& call) -> Value {
        const Entity caller = object_at(call.handle(0), "the caller");
        const Entity target = object_at(call.handle(1), "the target");
        Value result = call.record(move_result);
        auto& fields = std::get<script::Record>(result).store->slots;
        if (kind(caller) != Kind::person && kind(caller) != Kind::vehicle) {
            fields[0] = std::int32_t{MOVE_ABORT};
            return result;
        }
        if (kind(target) != Kind::floor) throw HostError("moving to " + label(world, target) + " is not implemented, only to a point on the floor");
        if (!click) throw HostError("no point on the floor was clicked");
        fields[0] = std::int32_t{MOVE_TO_POSITION};
        fields[1] = make_vector(call, *click);
        return result;
    });

    // The object model. Person p(Caller) and Vehicle v(Target) wrap the object a GameObject* or
    // Actor* names when it is of that class. A wrapper of an object of another class, the floor
    // or a virtual object is null, so that its IsValid() is false (chosen without evidence, probe
    // 7). A wrapper of the same class or a base, as Actor a = v, copies the handle in the runtime.
    const auto wrapper = [this](TypeId wanted) {
        return [this, wanted](HostCall& call) -> Value {
            const Handle handle = call.handle(0);
            if (handle.type != person && handle.type != vehicle && handle.type != game_object && handle.type != open_house) return script::Object{wanted, {}};
            const bool fits = wanted == game_object || handle.type == wanted;
            return script::Object{wanted, fits ? handle : Handle{}};
        };
    };
    add("Person(Actor*)", wrapper(person));
    add("Vehicle(Actor*)", wrapper(vehicle));
    add("GameObject(Actor*)", wrapper(game_object));
    add("OpenHouse(Actor*)", wrapper(open_house));
    // A null handle reaches the host; for one the host deleted the runtime answers false, as the
    // original does.
    add("bool Actor::IsValid()", [](HostCall& call) -> Value { return std::get<script::Object>(call.self).handle.type != 0; });
    // A path's and a virtual object's ID is the map's. A null object's is -1, the number
    // GetEnteredCarID and GetAimTargetID give for none:
    // mission 10's OnStartBurning compares each burning object's ID with those of five objects it
    // looks for by name, and its map holds four (chosen without evidence, probe 7).
    add("int Actor::GetID()", [this](HostCall& call) -> Value {
        const Handle handle = std::get<script::Object>(call.self).handle;
        if (handle.type == 0) return std::int32_t{-1};
        if (handle.type == virtual_object) return static_cast<std::int32_t>(world.navigation->areas.at(handle.index).id);
        if (handle.type == path_actor) return static_cast<std::int32_t>(world.navigation->paths.at(handle.index).id);
        return static_cast<std::int32_t>(world.registry.get<Identity>(placed_at(handle, "the object")).map_id);
    });
    // A fire object stands where fire_place puts it: d03 asks it of the reactor's.
    add("Vector Actor::GetPosition()", [this](HostCall& call) -> Value {
        const Handle handle = std::get<script::Object>(call.self).handle;
        if (handle.type == fire_object) return make_vector(call, fire_place(world, fire_ref_at(handle, "the fire object")));
        // A virtual object's is the middle of the box around its outline and height, and a path's the
        // origin, as on the original.
        if (handle.type == path_actor) return make_vector(call, {});
        if (handle.type == virtual_object) {
            const Area& area = world.navigation->areas.at(handle.index);
            return make_vector(call, {(area.box[0] + area.box[2]) / 2, (area.box[1] + area.box[3]) / 2, (area.bottom + 100 + area.top) / 2});
        }
        return make_vector(call, position_of(placed_at(handle, "the object")));
    });
    add("int GameObject::GetObjectType()", [this](HostCall& call) -> Value {
        return object_types[static_cast<std::size_t>(kind(placed_at(std::get<script::Object>(call.self).handle, "the object")))].second;
    });
    add("const char* GameObject::GetPrototypeFileName()", [this](HostCall& call) -> Value { return script::text(world.registry.get<Identity>(self(call)).prototype); });
    add("void GameObject::AssignCommand(const char*)", [this](HostCall& call) -> Value {
        assign_command(world, placed_at(std::get<script::Object>(call.self).handle, "the object"), call.text(0));
        return {};
    });
    add("void GameObject::RemoveCommand(const char*)", [this](HostCall& call) -> Value {
        remove_command(world, placed_at(std::get<script::Object>(call.self).handle, "the object"), call.text(0));
        return {};
    });
    // Missions 19 and d03 ask it of persons beside IsIdle. That the action of that name is meant is
    // chosen.
    add("bool Person::IsWaiting()", [this](HostCall& call) -> Value {
        const auto* actions = world.registry.try_get<Actions>(self(call));
        return actions && actions->queue.front().type == Action::Type::wait;
    });
    // The first action in the queue, started or pushed in this callback, by the engine's name for
    // it, compared without case as one script writes EActionloadup (chosen without evidence,
    // probe 10). No action of this world has the name of one it does not have, such as
    // EActionCannonExtinguish.
    // An object on a path, without orders of its own, is busy with one action, EActionMove, as on
    // the original. Its callbacks for each point of the path (OnPreAction, OnPostAction) are not
    // called here.
    add("bool GameObject::IsCurrentAction(const char*)", [this](HostCall& call) -> Value {
        const auto* actions = world.registry.try_get<Actions>(self(call));
        if (!actions) return on_path(self(call)) && lower(call.text(0)) == "eactionmove";
        const std::string_view name = action_names[static_cast<int>(actions->queue.front().type)];
        return !name.empty() && lower(name) == lower(call.text(0));
    });
    // Whether it follows a path: the one named, or any for NULL. Orders of its own leave it its
    // path, as on the original.
    add("bool GameObject::HasObjectPath(Path*)", [this](HostCall& call) -> Value {
        const PathFollow* following = world.registry.try_get<PathFollow>(self(call));
        const Handle path = call.handle(0);
        return following && !world.registry.all_of<Inside>(self(call)) && (path.type == 0 || path.index == following->path);
    });
    add("bool GameObject::HasObjectPath(const char*)", [this](HostCall& call) -> Value {
        const PathFollow* following = world.registry.try_get<PathFollow>(self(call));
        return following && !world.registry.all_of<Inside>(self(call)) && lower(world.navigation->paths[following->path].name) == lower(call.text(0));
    });
    // The map's per-object role where the map places the person, else its prototype's Role. Only
    // a person has one.
    add("int Person::GetRole()", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        const Traits* traits = world.registry.try_get<Traits>(entity);
        if (!traits || traits->role < 0) {
            const Identity& identity = world.registry.get<Identity>(entity);
            const Prototype& read = prototype_of(identity.prototype);
            throw HostError(label(world, entity) + " has no role: prototype " + identity.prototype + " gives no Role" + (read.error.empty() ? "" : ": " + read.error));
        }
        return traits->role;
    });
    add("PersonType Person::GetPersonType()", [this](HostCall& call) -> Value { return person_type(self(call)); });
    // A paramedic team is the PARAMEDICS unit's kind (chosen without evidence with person_types,
    // probe 30).
    add("bool Person::IsParamedicTeam()", [this](HostCall& call) -> Value { return person_types[static_cast<std::size_t>(person_type(self(call)))].second == "PT_PARAMEDIC"; });
    // A civil car is a vehicle that is no squad vehicle: its TaskType is VT_NOSQUAD, VT_TAXI,
    // VT_BUS, VT_DRIVERCAR or none (chosen without evidence, probe 30).
    add("bool Vehicle::IsCivilCar()", [this](HostCall& call) -> Value {
        const Entity entity = vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
        return !squad(world.registry.get<Identity>(entity).prototype, Kind::vehicle);
    });
    // The hint the HUD would show and speak. No script uses anything it returns, so it is traced
    // and nothing more (chosen: the HUD, hints and speech are T09's).
    add("void Mission::PlayHint(const char*)", [this](HostCall& call) -> Value {
        note(world, "hint '" + std::string(call.text(0)) + "'");
        return {};
    });
    // Data's EnterCar and PutInCar say with it why a casualty no doctor has seen is not taken into an
    // ambulance. It goes the way of a hint.
    add("void ScriptInterface::ShowMessageTickerTextForSinglePlayer(GameObject*, const char*)", [this](HostCall& call) -> Value {
        note(world, "hint '" + std::string(call.text(1)) + "'");
        return {};
    });
    // Whether the prototype's animations element lists the name. Scripts ask only for "bark" and
    // "attack", which dog and animal prototypes list; the adult animations persons share from
    // Models/Persons/adult_anim.vmo are not looked at (chosen, probe 30).
    add("bool GameObject::HasAnimation(const char*)", [this](HostCall& call) -> Value {
        const Prototype& read = prototype_of(world.registry.get<Identity>(self(call)).prototype);
        return std::ranges::find(read.animations, call.text(0)) != read.animations.end();
    });
    add("int Vehicle::GetVehicleType()", [this](HostCall& call) -> Value {
        if (const Cabin* cabin = world.registry.try_get<Cabin>(self(call)); cabin && cabin->role) return *cabin->role;
        const Identity& identity = world.registry.get<Identity>(self(call));
        const Prototype& read = prototype_of(identity.prototype);
        if (!read.task_type) throw HostError("prototype " + identity.prototype + " gives no TaskType" + (read.error.empty() ? "" : ": " + read.error));
        return *read.task_type;
    });

    // Questions both installed EnterCar scripts ask of every person or vehicle, about systems
    // this world does not have yet. Each answers what this world holds: nothing here
    // contaminates, or puts up a vehicle's light (IsLightOn), and a headless world has no
    // keyboard. The map's per-object contamination and light switches are not read. The part that
    // adds each system replaces its answer here; T08 item 4 replaced IsDestroyed and the energy,
    // T09 pulling (pull) and the blue and special lights.
    add("bool Person::IsContaminated()", [this](HostCall& call) -> Value {
        self(call);
        return false;
    });
    add("bool GameObject::IsPulling()", [this](HostCall& call) -> Value { return world.registry.all_of<Pulling>(self(call)); });
    // What a person holds, as an EQUIP_ value; other objects hold nothing.
    add("int GameObject::GetEquipment()", [this](HostCall& call) -> Value {
        const Traits* traits = world.registry.try_get<Traits>(self(call));
        return traits ? equip_value(traits->tool) : std::int32_t{0};
    });
    // Blue and special lights are switched by scripts and the player (switch_lights), and show
    // the prototype's lights of that type. Data's mission 7 switches its signals' special lights,
    // its searchlight commands a vehicle's; LA Mod's commands switch vehicles' blue lights.
    for (const bool blue : {true, false}) {
        add(blue ? "void GameObject::EnableBlueLights(bool)" : "void GameObject::EnableSpecialLights(bool)", [this, blue](HostCall& call) -> Value {
            const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
            // A civilian car has no blue lights to switch, as in the third probe run.
            if (blue && !squad(world.registry.get<Identity>(entity).prototype, kind(entity))) {
                note(world, "blue lights of " + label(world, entity) + " not switched: it is no squad vehicle");
                return {};
            }
            switch_lights(world, entity, blue, call.boolean(0), "a script");
            return {};
        });
        add(blue ? "bool GameObject::IsBlueLightEnabled()" : "bool GameObject::IsSpecialLightEnabled()",
            [this, blue](HostCall& call) -> Value { return lights_on(world, self(call), blue); });
    }
    add("bool Vehicle::IsLightOn()", [this](HostCall& call) -> Value {
        self(call);
        return false;
    });
    for (const char* key : {"bool Input::PriorityKeyPressed()", "bool Input::LShiftPressed()", "bool Input::RShiftPressed()"}) {
        add(key, [](HostCall&) -> Value { return false; });
    }
    // Asked by both installed GoHome commands of every vehicle: this world installs nothing, as a
    // turntable ladder or a crane would be, and decontaminates no one. Item 3 (c) replaces the
    // second with decontamination, a later item the first.
    add("bool Vehicle::IsInstalled()", [this](HostCall& call) -> Value {
        vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
        return false;
    });
    add("bool Vehicle::IsDecontaminating()", [this](HostCall& call) -> Value {
        vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
        return false;
    });
    // A vehicle drives to its exit and leaves the map (World's home moves); 88 installed calls,
    // all on vehicles in Data's GoHome. A person's return is not implemented.
    add("void GameObject::PushActionReturnToBase(int)", [this](HostCall& call) -> Value {
        const Entity entity = vehicle_at(std::get<script::Object>(call.self).handle, "the object");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::move, .home = true});
        return {};
    });
    // C's strcmp: negative, zero or positive, comparing bytes with case (chosen without evidence:
    // scripts test only for 0, on prototype file names; probe 30).
    add("int StrCompare(const char*, const char*)", [](HostCall& call) -> Value {
        const int order = call.text(0).compare(call.text(1));
        return std::int32_t{order < 0 ? -1 : order > 0 ? 1 : 0};
    });

    // Seats and occupants.
    add("int Person::GetEnteredCarID()", [this](HostCall& call) -> Value {
        const Inside* inside = world.registry.try_get<Inside>(self(call));
        return inside ? static_cast<std::int32_t>(world.registry.get<Identity>(inside->vehicle).map_id) : std::int32_t{-1};
    });
    const auto cabin_of_self = [this](const HostCall& call) -> const Cabin& { return world.registry.get<Cabin>(vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle")); };
    add("int Vehicle::GetNumPassengers()", [cabin_of_self](HostCall& call) -> Value { return static_cast<std::int32_t>(cabin_of_self(call).passengers.size()); });
    add("int Vehicle::GetNumTransported()", [cabin_of_self](HostCall& call) -> Value { return static_cast<std::int32_t>(cabin_of_self(call).transports.size()); });
    // Seats a script sets instead of the prototype's.
    for (const bool transports : {false, true}) {
        add(transports ? "void Vehicle::SetMaxTransports(int)" : "void Vehicle::SetMaxPassengers(int)", [this, transports](HostCall& call) -> Value {
            const Entity entity = vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
            const std::int32_t seats = call.integer(0);
            if (seats < 0) throw HostError(std::to_string(seats) + " seats");
            touch(world, entity);
            changed(world);
            Cabin& cabin = world.registry.get<Cabin>(entity);
            (transports ? cabin.transport_seats : cabin.passenger_seats) = seats;
            note(world, label(world, entity) + " has " + std::to_string(seats) + (transports ? " transport seats" : " passenger seats"));
            return {};
        });
    }
    add("int Vehicle::GetFreePassengers()", [cabin_of_self](HostCall& call) -> Value {
        const Cabin& cabin = cabin_of_self(call);
        return cabin.passenger_seats - static_cast<std::int32_t>(cabin.passengers.size());
    });
    add("int Vehicle::GetFreeTransports()", [cabin_of_self](HostCall& call) -> Value {
        const Cabin& cabin = cabin_of_self(call);
        return cabin.transport_seats - static_cast<std::int32_t>(cabin.transports.size());
    });
    // A list holds the persons seated when it was asked for, in the order they got in (chosen
    // without evidence, probe 30).
    add("PersonList Vehicle::GetPassengers()", [this, cabin_of_self](HostCall& call) -> Value { return list_of(cabin_of_self(call).passengers); });
    add("PersonList Vehicle::GetTransports()", [this, cabin_of_self](HostCall& call) -> Value { return list_of(cabin_of_self(call).transports); });
    add("int PersonList::GetNumPersons()", [this](HostCall& call) -> Value { return static_cast<std::int32_t>(persons_in(call).size()); });
    // A person deleted since the list was made is a handle that fails when used.
    add("Person* PersonList::GetPerson(int)", [this](HostCall& call) -> Value {
        const std::vector<Handle>& persons = persons_in(call);
        const std::int32_t i = call.integer(0);
        if (i < 0 || static_cast<std::size_t>(i) >= persons.size()) throw HostError("person " + std::to_string(i) + " of a list of " + std::to_string(persons.size()));
        return script::Object{person, persons[static_cast<std::size_t>(i)]};
    });
    // Scripts seat persons at once, as dispatch commands do after creating a car and its crew:
    // no door, no distance, no action. A full vehicle fails the call.
    for (const bool transport : {false, true}) {
        const std::string noun = transport ? "Transport" : "Passenger";
        add("void Vehicle::Add" + noun + "(Person*)", [this, transport](HostCall& call) -> Value {
            const Entity car = vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
            const Entity person = placed_at(call.handle(0), "the person");
            if (const std::string refused = seat_refusal(world, person, car, transport); !refused.empty()) throw HostError(refused);
            seat(world, person, car, transport, transport ? "AddTransport" : "AddPassenger");
            return {};
        });
        add("void Vehicle::Remove" + noun + "(Person*)", [this, transport](HostCall& call) -> Value {
            const Entity car = vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
            const Entity person = placed_at(call.handle(0), "the person");
            const Inside* inside = world.registry.try_get<Inside>(person);
            if (!inside || inside->vehicle != car || inside->squad || inside->transport != transport) throw HostError(label(world, person) + " is not a " + (transport ? "transport" : "passenger") + " of " + label(world, car));
            unseat(world, person, transport ? "RemoveTransport" : "RemovePassenger");
            return {};
        });
        add("void Vehicle::SetMax" + noun + "s(int)", [this, transport](HostCall& call) -> Value {
            try {
                set_seats(world, vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle"), transport, call.integer(0));
            } catch (const std::invalid_argument& error) {
                throw HostError(error.what());
            }
            return {};
        });
    }
    // A vehicle carries persons as its squad outside its seats (add_squad), as the tutorial's
    // transport aid takes its hidden crew at the start.
    add("void Vehicle::AddSquad(Person*)", [this](HostCall& call) -> Value {
        try {
            add_squad(world, vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle"), placed_at(call.handle(0), "the person"));
        } catch (const std::invalid_argument& error) {
            throw HostError(error.what());
        }
        return {};
    });
    // A train draws the objects coupled to it (couple), as mission 5 couples its waggon and
    // mission 7 its freight cars and tankers.
    add("void Vehicle::AddTrainWaggon(GameObject*)", [this](HostCall& call) -> Value {
        try {
            couple(world, vehicle_at(std::get<script::Object>(call.self).handle, "the train"), placed_at(call.handle(0), "the waggon"));
        } catch (const std::invalid_argument& error) {
            throw HostError(error.what());
        }
        return {};
    });
    // The selection. A list holds the objects selected when it was asked for, in the order
    // selected; a script selecting what cannot be selected is traced and refused, not failed
    // (chosen without evidence, probe 31).
    add("GameObjectList Game::GetSelectedGameObjects()", [this](HostCall&) -> Value { return object_list_of(world.selection); });
    add("int Game::GetNumSelectedGameObjects()", [this](HostCall&) -> Value { return static_cast<std::int32_t>(world.selection.size()); });
    add("int GameObjectList::GetNumObjects()", [this](HostCall& call) -> Value {
        const Handle handle = std::get<script::Object>(call.self).handle;
        return static_cast<std::int32_t>(handle.type == 0 ? 0 : object_lists.at(handle.index).size());
    });
    // An object deleted since the list was made is a handle that fails when used.
    add("GameObject* GameObjectList::GetObject(int)", [this](HostCall& call) -> Value {
        const Handle handle = std::get<script::Object>(call.self).handle;
        const std::vector<Handle> none;
        const std::vector<Handle>& objects = handle.type == 0 ? none : object_lists.at(handle.index);
        const std::int32_t i = call.integer(0);
        if (i < 0 || static_cast<std::size_t>(i) >= objects.size()) throw HostError("object " + std::to_string(i) + " of a list of " + std::to_string(objects.size()));
        return script::Object{game_object, objects[static_cast<std::size_t>(i)]};
    });
    add("bool GameObject::IsSelected()", [this](HostCall& call) -> Value { return std::ranges::contains(world.selection, self(call)); });
    add("void GameObject::Select()", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        // As in the third probe run, it adds a civilian too, whom the player cannot select.
        const Traits* traits = world.registry.try_get<Traits>(entity);
        const bool civilian = traits && traits->role == 1 && world.objects_selectable && !world.registry.all_of<Inside>(entity);
        if (const std::string refused = select_refusal(world, entity); !refused.empty() && !civilian) note(world, "select " + label(world, entity) + " refused: " + refused);
        else game::select(world, entity, "Select");
        return {};
    });
    add("void GameObject::Deselect()", [this](HostCall& call) -> Value {
        deselect(world, placed_at(std::get<script::Object>(call.self).handle, "the object"), "Deselect");
        return {};
    });
    add("void GameObject::SetSelectable(bool)", [this](HostCall& call) -> Value {
        set_selectable(world, placed_at(std::get<script::Object>(call.self).handle, "the object"), call.boolean(0));
        return {};
    });

    // Data's EnterCar asks it whether to offer the command. Its commented-out former body tested
    // the person's type against free vehicles of the kinds it may enter; here, a person outside
    // any vehicle while some vehicle has a free passenger seat (chosen without evidence, probe 30).
    add("bool Commands::IsEnterCarPossible(GameObject*)", [this](HostCall& call) -> Value {
        const Entity caller = placed_at(call.handle(0), "the caller");
        if (kind(caller) != Kind::person || world.registry.all_of<Inside>(caller)) return false;
        for (const Entity entity : world.spawned) {
            const Cabin* cabin = world.registry.try_get<Cabin>(entity);
            if (cabin && static_cast<std::int64_t>(cabin->passengers.size()) < cabin->passenger_seats) return true;
        }
        return false;
    });

    // Actions of getting in and out, as the installed EnterCar and EmptyCar push them.
    add("void GameObject::PushActionMove(int, Actor*, TargetPoint)", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        if (kind(entity) != Kind::person && kind(entity) != Kind::vehicle) throw HostError(label(world, entity) + " cannot move");
        const Entity target = placed_at(call.handle(1), "the target");
        const std::int32_t point = call.integer(2);
        const std::optional<DoorKind> door = point_on(kind(target), point);
        if (!door) throw HostError("a move to " + point_name(point) + " of " + label(world, target) + " is not implemented");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::move, .object = target, .object_label = label(world, target), .door = door});
        return {};
    });
    // Where a caller would stand for a target point: door_point's door of a vehicle nearest the
    // caller, or the point beside a person toward it, where a move to it would go if it started now.
    add("Vector Actor::GetTargetPoint(GameObject*, TargetPoint)", [this](HostCall& call) -> Value {
        const Entity target = placed_at(std::get<script::Object>(call.self).handle, "the target");
        const Entity caller = placed_at(call.handle(0), "the caller");
        const std::int32_t point = call.integer(1);
        const std::optional<DoorKind> door = point_on(kind(target), point);
        if (!door) throw HostError(point_name(point) + " of " + label(world, target) + " is not implemented");
        return make_vector(call, door_point(world, target, *door, world.registry.get<Position>(caller).value));
    });
    // Without its third argument, whose meaning is not known, as false (chosen without evidence).
    add("void GameObject::PushActionMove(int, Vector)", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        if (kind(entity) != Kind::person && kind(entity) != Kind::vehicle) throw HostError(label(world, entity) + " cannot move");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::move, .target = point_of(call.arguments[1])});
        return {};
    });

    // Flags and equipment.
    add("bool GameObject::IsFlagSet(int)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        const std::uint32_t bit = flag_of(call.integer(0)).second;
        const Flags* flags = world.registry.try_get<Flags>(entity);
        return flags && (flags->bits & bit) != 0;
    });
    add("bool GameObject::IsEquipped()", [this](HostCall& call) -> Value {
        const Traits* traits = world.registry.try_get<Traits>(self(call));
        return traits && traits->tool != Tool::none;
    });
    add("void GameObject::SetEquipment(int)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        const Tool tool = tool_of(call.integer(0));
        // The tutorial gives the RW a fire hose. What a vehicle hands out is in its OF_HAS flags,
        // which the RW has already, so there is nothing to change.
        if (kind(entity) != Kind::person) note(world, "equipment of " + label(world, entity) + " unchanged: it is not a person");
        else set_tool(world, entity, tool, "SetEquipment");
        return {};
    });
    // Takes the tool from a vehicle at its equipment door, or from an object by its origin, when
    // it starts; the command has walked the person there (World's equip).
    add("void GameObject::PushActionGetEquipment(int, Actor*, int)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        const Entity giver = placed_at(call.handle(1), "the giver");
        const Tool tool = tool_of(call.integer(2));
        if (tool == Tool::none) throw HostError("EQUIP_NONE is no equipment to get");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::equip, .object = giver, .object_label = label(world, giver), .tool = tool});
        return {};
    });
    add("void GameObject::PushActionRemoveEquipment(int)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::unequip});
        return {};
    });

    // Injury and treatment. A person's injury is the map's (Traits); only a person has one.
    const auto traits_of_self = [this](const HostCall& call) -> const Traits& {
        const Entity entity = self(call);
        const Traits* traits = world.registry.try_get<Traits>(entity);
        if (!traits) throw HostError(label(world, entity) + " is not a person");
        return *traits;
    };
    add("bool Person::IsInjured()", [traits_of_self](HostCall& call) -> Value { return traits_of_self(call).injured; });
    add("bool Person::IsDead()", [traits_of_self](HostCall& call) -> Value { return traits_of_self(call).dead; });
    // A squad's person (ROLE_SQUAD) is classified from the start, hurt or not, as on the original.
    add("bool Person::IsClassified()", [traits_of_self](HostCall& call) -> Value {
        const Traits& traits = traits_of_self(call);
        return traits.classified || traits.role == 2;
    });
    add("bool Person::IsDrowning()", [traits_of_self](HostCall& call) -> Value { return traits_of_self(call).role == 4; });
    add("float Person::GetLife()", [traits_of_self](HostCall& call) -> Value { return traits_of_self(call).life; });
    add("float Person::GetHealth()", [traits_of_self](HostCall& call) -> Value { return traits_of_self(call).health; });
    add("float Person::GetMaxLife()", [this, traits_of_self](HostCall& call) -> Value {
        traits_of_self(call);
        return world.max_life;
    });
    add("float Person::GetMaxHealth()", [this, traits_of_self](HostCall& call) -> Value {
        traits_of_self(call);
        return world.max_life;
    });
    // A squad member who has lost health without being injured (chosen without evidence, probe
    // 33). Nothing in this world takes health yet.
    add("bool Person::IsWoundedSquad()", [this, traits_of_self](HostCall& call) -> Value {
        const Traits& traits = traits_of_self(call);
        return traits.role == 2 && !traits.injured && traits.health < world.max_life;
    });
    add("bool Person::IsHealing()", [this](HostCall& call) -> Value { return treated(world, self(call)); });
    // A rescue dog is made by its leader's SendDog, which this world lacks, so no person is one.
    // Heal and Lift ask it of every target; the part that adds rescue dogs replaces it.
    add("bool Person::IsRescueDog()", [this](HostCall& call) -> Value {
        self(call);
        return false;
    });
    // Treats the person when it starts, the command having walked the doctor beside it, until its
    // life is whole (World's heal).
    add("void GameObject::PushActionHeal(int, Actor*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the doctor");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        const Entity patient = placed_at(call.handle(1), "the patient");
        if (kind(patient) != Kind::person) throw HostError(label(world, patient) + " is not a person");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::heal, .object = patient, .object_label = label(world, patient)});
        return {};
    });

    // Carrying and leading (World's hold). Only persons hold or are held.
    const auto holding_of = [this](const HostCall& call, bool arrested) -> const Holding* {
        const Holding* holding = world.registry.try_get<Holding>(self(call));
        return holding && holding->arrested == arrested ? holding : nullptr;
    };
    add("bool Person::IsCarryingPerson()", [holding_of](HostCall& call) -> Value { return holding_of(call, false) != nullptr; });
    add("bool Person::IsLinkedWithPerson()", [holding_of](HostCall& call) -> Value { return holding_of(call, true) != nullptr; });
    // The person carried, or a null Person.
    add("Person Person::GetCarried()", [this, holding_of](HostCall& call) -> Value {
        const Holding* holding = holding_of(call, false);
        return holding ? handle_of(holding->person) : script::Object{person, {}};
    });
    // The person led, or a null Person; its ID, or -1.
    add("Person Person::GetArrested()", [this, holding_of](HostCall& call) -> Value {
        const Holding* holding = holding_of(call, true);
        return holding ? handle_of(holding->person) : script::Object{person, {}};
    });
    add("int Person::GetArrestedID()", [this, holding_of](HostCall& call) -> Value {
        const Holding* holding = holding_of(call, true);
        return holding ? static_cast<std::int32_t>(world.registry.get<Identity>(holding->person).map_id) : std::int32_t{-1};
    });
    // Only persons are carried here: nothing lifts a vehicle or object.
    add("bool GameObject::IsCarried()", [this](HostCall& call) -> Value {
        const Held* held = world.registry.try_get<Held>(self(call));
        return held && !held->arrested;
    });
    // Lift asks these for its place in the command bar: whether the map holds such a person, as for
    // the CPE_ bits.
    for (const auto& [signature, bit] : {std::pair{"bool Game::ExistsInjuredPerson()", exists_injured}, std::pair{"bool Game::ExistsDrowningPerson()", exists_drowning}}) {
        add(signature, [this, bit = bit](HostCall&) -> Value { return (existing() & bit) != 0; });
    }
    // Data's EnterCar asks it for a doctor getting into an RTW or RHC: whether a selected
    // paramedic team carries an injured person. The caller is not looked at (chosen, probe 34).
    add("bool Game::IsParamedicWithInjuredInSelection(GameObject*)", [this](HostCall& call) -> Value {
        placed_at(call.handle(0), "the caller");
        for (const Entity entity : world.selection) {
            const Holding* holding = world.registry.try_get<Holding>(entity);
            if (!holding || holding->arrested || person_types[static_cast<std::size_t>(person_type(entity))].second != "PT_PARAMEDIC") continue;
            if (world.registry.get<Traits>(holding->person).injured) return true;
        }
        return false;
    });
    // Picks the person up when it starts, the command having walked the lifter beside it.
    add("void GameObject::PushActionLift(int, Actor*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the lifter");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        const Entity target = placed_at(call.handle(1), "the person");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::lift, .object = target, .object_label = label(world, target)});
        return {};
    });
    // Puts the person held into the vehicle's transport seat when it starts, from beside a door.
    add("void GameObject::PushActionPutInCar(int, Actor*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the holder");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        const Entity car = vehicle_at(call.handle(1), "the vehicle");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::load, .object = car, .object_label = label(world, car)});
        return {};
    });
    // Arrests the person when it ends, the command having walked the officer beside it (World's
    // arrest). The third argument, whether to fight, is kept and printed: gangsters are not
    // simulated, so nobody fights back.
    add("void GameObject::PushActionArrest(int, Actor*, bool)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the officer");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        const Entity target = placed_at(call.handle(1), "the person");
        if (kind(target) != Kind::person) throw HostError(label(world, target) + " is not a person");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::arrest, .flag = call.boolean(2), .object = target, .object_label = label(world, target)});
        return {};
    });
    add("bool Person::IsArrested()", [traits_of_self](HostCall& call) -> Value { return traits_of_self(call).arrested; });
    // PERSONSTATE_NORMAL for a person who is not injured, dead or carried; 1, the original's value of an
    // injured person, otherwise. An arrested person is normal, as on the original. Scripts name no
    // other state.
    add("int Person::GetState()", [this, traits_of_self](HostCall& call) -> Value {
        const Traits& traits = traits_of_self(call);
        const Held* held = world.registry.try_get<Held>(self(call));
        const bool normal = !traits.injured && !traits.dead && !(held && !held->arrested);
        return std::int32_t{normal ? 0 : 1};
    });
    // An object's physics (rigid.hpp): on or off, standing still, its speed and its mass. A
    // person's or vehicle's is off, as nothing here switches it on. The original answers 1 for
    // the debris the map gives mission 01, whose prototypes have it off; where the map says so is
    // not known.
    add("bool GameObject::IsPhysicsSimulationEnabled()", [this](HostCall& call) -> Value { return simulated(world, self(call)); });
    add("bool GameObject::IsPhysicsFreezed()", [this](HostCall& call) -> Value { return frozen(world, self(call)); });
    add("float GameObject::GetPhysicsMass()", [this](HostCall& call) -> Value { return fall_mass(world, self(call)); });
    add("void GameObject::GetPhysicsLinearVelocity(int, Vector&)", [this](HostCall& call) -> Value {
        call.store(1, make_vector(call, fall_speed(world, self(call))));
        return {};
    });
    // Rescue from a wreck. Using the shears on a vehicle runs the time the command gives, then
    // frees the person it encloses; using a hose on a hydrant joins it to the hydrant, or takes it
    // off the one it is joined to (World's use). Other tools and targets are not implemented.
    // Encloses the one person of a name, whom it injures, as in the third probe run. There the
    // person left the map until freed; here it stays where it is, as those the map encloses do.
    add("void Vehicle::SetEnclosedPerson(const char*)", [this](HostCall& call) -> Value {
        const Entity vehicle = vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
        std::vector<Entity> named = objects_named(call.text(0));
        std::erase_if(named, [&](Entity other) { return kind(other) != Kind::person; });
        if (named.size() != 1) throw HostError(std::to_string(named.size()) + " persons are named '" + std::string(call.text(0)) + "'");
        touch(world, vehicle);
        changed(world);
        world.registry.get_or_emplace<Flags>(vehicle).bits |= enclosed_flag;
        world.registry.emplace_or_replace<Enclosing>(vehicle, named[0]);
        note(world, label(world, vehicle) + " encloses " + label(world, named[0]));
        injure(world, named[0], "enclosed", Injury::other);
        tell_harmed();
        return {};
    });
    add("bool Vehicle::HasEnclosedPerson()", [this](HostCall& call) -> Value { return encloses(world, vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle")); });
    add("void GameObject::PushActionUseEquipment(int, Actor*, int, float)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        const Traits* traits = world.registry.try_get<Traits>(entity);
        if (!traits) throw HostError(label(world, entity) + " is not a person");
        const Entity target = placed_at(call.handle(1), "the target");
        const bool shears = traits->tool == Tool::shears && kind(target) == Kind::vehicle;
        const Cabin* cabin = world.registry.try_get<Cabin>(target);
        const bool hose = traits->tool == Tool::hose && (hydrant(world, target) || (cabin && cabin->connectors));
        if (!shears && !hose) {
            throw HostError("using " + std::string(tool_names[static_cast<int>(traits->tool)]) + " on " + label(world, target) +
                            " is not implemented, only the shears on a vehicle and a hose on a hydrant or a vehicle's connector");
        }
        const double seconds = call.real(3);
        if (!(seconds >= 0) || seconds > 1e6) throw HostError("using equipment for " + number(seconds) + " s");
        push(world, entity, insertion(call.integer(0)),
             Action{.type = Action::Type::use, .remaining_ms = static_cast<std::int64_t>(std::llround(seconds * 1000)), .object = target, .object_label = label(world, target),
                    .child = call.integer(2), .tool = traits->tool});
        return {};
    });
    // Data's UseShears asks it of the wreck. Water bodies are not simulated (T08 item 4), so no
    // vehicle is in one; the part that adds them replaces this answer.
    add("bool GameObject::IsInsideWater()", [this](HostCall& call) -> Value {
        self(call);
        return false;
    });
    // Fire (World's fire_step).
    // A smoking vehicle reads as burning, as in the third probe run.
    add("bool GameObject::IsBurning()", [this](HostCall& call) -> Value {
        return burning(self(call));
    });
    // Sets every fire object of the object that can burn burning, at temperature 0, as missions
    // follow it with SetTemperature to the maximum (T08 item 4); an object with none that can is
    // traced and left as it is. The mission's OnStartBurning runs inside the call, as in the third
    // probe run.
    add("void GameObject::Burn()", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        if (!game::burn(world, entity, "Burn")) {
            note(world, "Burn " + label(world, entity) + ": nothing of it can burn");
            return {};
        }
        Fire& fire = world.registry.get<Fire>(entity);
        if (!std::exchange(fire.reported, true)) tell("OnStartBurning", entity);
        return {};
    });
    add("void GameObject::StopBurning()", [this](HostCall& call) -> Value {
        stop_burning(world, placed_at(std::get<script::Object>(call.self).handle, "the object"), "StopBurning");
        return {};
    });
    add("int GameObject::GetNumFireChilds()", [this](HostCall& call) -> Value {
        const Fire* fire = world.registry.try_get<Fire>(self(call));
        return static_cast<std::int32_t>(fire ? fire->objects.size() : 0);
    });
    add("int GameObject::GetNumActiveFireChilds()", [this](HostCall& call) -> Value { return static_cast<std::int32_t>(active_fires(world, self(call))); });
    add("int GameObject::GetBurningStatus()", [this](HostCall& call) -> Value { return burnt_state(world, self(call)); });
    // Whether a fire object of an Inhouse Fire burns, or one of another: Data's Extinguish and Cool
    // ask it for a person in a turntable ladder's basket.
    add("bool GameObject::IsBurningInside()", [this](HostCall& call) -> Value { return burns_inside(world, self(call), true); });
    add("bool GameObject::IsBurningOutside()", [this](HostCall& call) -> Value { return burns_inside(world, self(call), false); });

    // Fire objects (fire_alive and the functions after it). By index, an object's fire object in
    // its prototype's order; by name, as fire_child_named finds it. One it does not have is a null
    // FireObject, as on the original; missions 7 and 9 test for it with IsValid.
    add("FireObject GameObject::GetFireChild(int)", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        const Fire* fire = world.registry.try_get<Fire>(entity);
        const std::int32_t i = call.integer(0);
        const std::size_t count = fire ? fire->objects.size() : 0;
        if (i < 0 || static_cast<std::size_t>(i) >= count) return script::Object{fire_object, {}};
        return fire_value({entity, static_cast<std::uint32_t>(i), false});
    });
    add("FireObject GameObject::GetFireChild(const char*)", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        const std::optional<std::uint32_t> found = fire_child_named(entity, call.text(0));
        if (!found) return script::Object{fire_object, {}};
        return fire_value({entity, *found, false});
    });
    // Sets the fire child of that name burning, as Burn sets each (mission 18's plane). An object
    // without one of that name fails the call.
    add("void GameObject::SetFireObjectBurning(const char*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        const std::optional<std::uint32_t> found = fire_child_named(entity, call.text(0));
        if (!found) throw HostError(label(world, entity) + " has no fire child named '" + std::string(call.text(0)) + "'");
        light(world, {entity, *found, false}, "SetFireObjectBurning");
        return {};
    });
    add("FireObject()", [this](HostCall&) -> Value { return script::Object{fire_object, {}}; });
    // From an actor that is a fire object, the same; from any other, a null FireObject, as the
    // other wrappers are (probe 7).
    add("FireObject(Actor*)", [this](HostCall& call) -> Value {
        const Handle handle = call.handle(0);
        return script::Object{fire_object, handle.type == fire_object ? handle : Handle{}};
    });
    add("bool FireObject::IsBurned()", [this](HostCall& call) -> Value { return fire_at(world, fire_ref_at(std::get<script::Object>(call.self).handle, "the fire object")).out; });
    // What is left to burn, 1 at first and 0 when burnt out, and what a script sets it to.
    add("float FireObject::GetEnergy()", [this](HostCall& call) -> Value { return static_cast<float>(fire_at(world, fire_ref_at(std::get<script::Object>(call.self).handle, "the fire object")).fuel); });
    add("void FireObject::SetEnergy(float)", [this](HostCall& call) -> Value {
        set_fire_fuel(world, fire_ref_at(std::get<script::Object>(call.self).handle, "the fire object"), call.real(0));
        return {};
    });
    add("void FireObject::SetMaterial(const char*)", [this](HostCall& call) -> Value {
        const std::int32_t material = material_index(world, call.text(0));
        if (material < 0) throw HostError("no material is named '" + std::string(call.text(0)) + "'");
        set_fire_material(world, fire_ref_at(std::get<script::Object>(call.self).handle, "the fire object"), material);
        return {};
    });
    add("bool FireObject::IsBurning()", [this](HostCall& call) -> Value { return fire_at(world, fire_ref_at(std::get<script::Object>(call.self).handle, "the fire object")).burning; });
    add("void FireObject::Burn()", [this](HostCall& call) -> Value {
        light(world, fire_ref_at(std::get<script::Object>(call.self).handle, "the fire object"), "Burn");
        return {};
    });
    // Without a fire it does nothing, as in the third probe run: mission 7 calls it for tankers that
    // have none.
    add("void FireObject::SetActive(bool)", [this](HostCall& call) -> Value {
        if (std::get<script::Object>(call.self).handle.type == 0) return {};
        set_fire_active(world, fire_ref_at(std::get<script::Object>(call.self).handle, "the fire object"), call.boolean(0));
        return {};
    });
    add("void FireObject::SetTemperature(float)", [this](HostCall& call) -> Value {
        const FireRef ref = fire_ref_at(std::get<script::Object>(call.self).handle, "the fire object");
        const double temperature = call.real(0);
        if (!(temperature >= 0) || temperature > 1e9) throw HostError("a temperature of " + number(temperature));
        set_fire_temperature(world, ref, static_cast<float>(temperature));
        return {};
    });
    // A fire object without a material reaches no temperature: 0 (chosen without evidence, probe
    // 35). Mission 9 asks it of every fire child of its bank.
    add("float FireObject::GetMaxMaterialTemperature()", [this](HostCall& call) -> Value {
        const FireObject& fire = fire_at(world, fire_ref_at(std::get<script::Object>(call.self).handle, "the fire object"));
        return fire.material < 0 ? 0.0f : world.materials[static_cast<std::size_t>(fire.material)].max_temperature;
    });
    add("void FireObject::Restart()", [this](HostCall& call) -> Value {
        restart_fire(world, fire_ref_at(std::get<script::Object>(call.self).handle, "the fire object"));
        return {};
    });
    // The map's own fire objects of a name, compared without case, in the map's order (mission 4
    // finds its oil so). A null list is empty.
    add("FireObjectList(const char*)", [this](HostCall& call) -> Value {
        const std::string name = lower(call.text(0));
        auto found = std::ranges::find(fire_lists, name);
        if (found == fire_lists.end()) found = fire_lists.insert(fire_lists.end(), name);
        const auto index = static_cast<std::uint32_t>(found - fire_lists.begin());
        return script::Object{fire_object_list, Handle{fire_object_list, index, part_generation()}};
    });
    const auto fire_list_of = [this](const HostCall& call) {
        const Handle handle = std::get<script::Object>(call.self).handle;
        return handle.type == 0 ? std::vector<std::uint32_t>{} : loose_named(fire_lists.at(handle.index));
    };
    add("int FireObjectList::GetNumFireObjects()", [fire_list_of](HostCall& call) -> Value { return static_cast<std::int32_t>(fire_list_of(call).size()); });
    add("FireObject* FireObjectList::GetFireObject(int)", [this, fire_list_of](HostCall& call) -> Value {
        const std::vector<std::uint32_t> fires = fire_list_of(call);
        const std::int32_t i = call.integer(0);
        if (i < 0 || static_cast<std::size_t>(i) >= fires.size()) throw HostError("fire object " + std::to_string(i) + " of a list of " + std::to_string(fires.size()));
        return fire_value({Entity{}, fires[static_cast<std::size_t>(i)], true});
    });

    // A script adds to a counter the world counts, and keeps counters of its own by names the world
    // counts nothing by (Mission::SetCounter and IncCounter). A name nothing counts reads 0, as on the
    // original.
    add("int Mission::GetCounter(const char*)", [this](HostCall& call) -> Value {
        return counter(lower(call.text(0))).value_or(0);
    });
    // Setting a counter the world counts fails: what the original does with the count it keeps
    // is not established. Adding to one is kept on top of the world's count, and adding to a
    // counter never set starts it at 0 (chosen without evidence, probe 46).
    const auto world_counts = [this](HostCall& call) { return world_count(lower(call.text(0))).has_value(); };
    add("void Mission::SetCounter(const char*, int)", [this, world_counts](HostCall& call) -> Value {
        if (world_counts(call)) throw HostError("setting the counter '" + std::string(call.text(0)) + "', which the world counts, is not implemented");
        touch_level(world);
        world.level.counters[lower(call.text(0))] = call.integer(1);
        note(world, "counter '" + lower(call.text(0)) + "' set to " + std::to_string(call.integer(1)));
        return {};
    });
    for (const char* signature : {"void Mission::IncCounter(const char*)", "void Mission::IncCounter(const char*, int)"}) {
        add(signature, [this](HostCall& call) -> Value {
            const std::int32_t by = call.arguments.size() > 1 ? call.integer(1) : 1;
            touch_level(world);
            world.level.counters[lower(call.text(0))] += by;
            note(world, "counter '" + lower(call.text(0)) + "' raised by " + std::to_string(by));
            return {};
        });
    }
    // How many objects of a list burn now; one deleted since the list was made does not.
    add("int GameObjectList::GetNumBurningObjects()", [this](HostCall& call) -> Value {
        const Handle handle = std::get<script::Object>(call.self).handle;
        std::int32_t count = 0;
        if (handle.type == 0) return count;
        for (const Handle& member : object_lists.at(handle.index)) count += host.alive(member) && burns(world, entity_of(member));
        return count;
    });
    // Whether an object that burns stands, by its origin, where a virtual object of that name
    // applies (covers), or a fire object of the map's own burns there (chosen without evidence,
    // probe 35). BH and South Central call it; on a map without virtual objects nothing is in one.
    add("bool Game::IsBurningObjectInVirtualObject(const char*)", [this](HostCall& call) -> Value {
        const std::string name = lower(call.text(0));
        if (!world.navigation) return false;
        const auto in_area = [&](Vec3 point) {
            return std::ranges::any_of(world.navigation->areas, [&](const Area& area) { return lower(area.name) == name && covers(area, point); });
        };
        for (const Entity entity : world.spawned) {
            if (burns(world, entity) && in_area(world.registry.get<Position>(entity).value)) return true;
        }
        return std::ranges::any_of(world.loose_fires, [&](const auto& loose) { return loose.second.burning && in_area(loose.second.offset); });
    });

    // Explosions, destruction and energy. Explode acts at once unless the mission refuses it
    // (blow_up); Destroy and Damage are a vehicle's (set_energy): mission 8 damages a vehicle by a
    // third of its maximum energy and then asks IsDestroyed, so one damaged until no energy is
    // left is destroyed. SetEnergy destroys nothing, and takes more than the maximum, as in the
    // third probe run.
    add("void GameObject::Explode()", [this](HostCall& call) -> Value {
        blow_up(placed_at(std::get<script::Object>(call.self).handle, "the object"), "Explode");
        return {};
    });
    add("void Vehicle::Destroy()", [this](HostCall& call) -> Value {
        destroy_vehicle(world, vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle"), "Destroy");
        return {};
    });
    add("void Vehicle::Damage(float)", [this](HostCall& call) -> Value {
        const Entity entity = vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
        const double damage = call.real(0);
        if (!(damage >= 0) || damage > 1e9) throw HostError("damage of " + number(damage));
        const Cabin& cabin = world.registry.get<Cabin>(entity);
        if (cabin.destroyed) {
            note(world, "damage " + label(world, entity) + " by " + number(damage) + ": it is destroyed already");
            return {};
        }
        const double left = static_cast<double>(cabin.energy) - damage;
        set_energy(world, entity, left > 0 ? static_cast<float>(left) : 0.0f, "Damage " + number(damage));
        return {};
    });
    add("void Vehicle::SetEnergy(float)", [this](HostCall& call) -> Value {
        const Entity entity = vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
        const double energy = call.real(0);
        if (!(energy >= 0) || energy > 1e9) throw HostError("an energy of " + number(energy) + " for " + label(world, entity));
        touch(world, entity);
        changed(world);
        Cabin& cabin = world.registry.get<Cabin>(entity);
        note(world, "energy of " + label(world, entity) + " " + number(cabin.energy) + " to " + number(energy) + " (SetEnergy)");
        cabin.energy = static_cast<float>(energy);
        return {};
    });
    // A new maximum, as d01 gives its convoy trucks 3,500 of the map's 5,000. The energy stays
    // as it is, above the maximum too.
    add("void Vehicle::SetMaxEnergy(float)", [this](HostCall& call) -> Value {
        const Entity entity = vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
        const double maximum = call.real(0);
        if (!(maximum > 0) || maximum > 1e9) throw HostError("a maximum energy of " + number(maximum));
        touch(world, entity);
        changed(world);
        Cabin& cabin = world.registry.get<Cabin>(entity);
        note(world, "max energy of " + label(world, entity) + " " + number(cabin.max_energy) + " to " + number(maximum));
        cabin.max_energy = static_cast<float>(maximum);
        return {};
    });

    // Injury at run time (injure, hurt, kill). INJUREREASON_ values are this host's own, and only
    // name the reason in the trace. Injure's bool, which missions 1, 9 and 20 pass, is printed;
    // its meaning is unknown. With an amount, as mission 17 passes 250, it injured as without in
    // the third probe run: no health is left and the life stays whole.
    const auto reason_of = [](std::int32_t value) -> std::string {
        if (value < 0 || value >= static_cast<std::int32_t>(std::size(injure_reasons))) throw HostError("injury reason " + std::to_string(value) + " is not an INJUREREASON_* constant");
        return injure_reasons[value];
    };
    const auto person_of_self = [this](const HostCall& call) {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (!world.registry.all_of<Traits>(entity)) throw HostError(label(world, entity) + " is not a person");
        return entity;
    };
    const auto injury_of = [](std::int32_t value) { return value == injure_shot ? Injury::shot : Injury::other; };
    add("void Person::Injure(int)", [this, reason_of, person_of_self, injury_of](HostCall& call) -> Value {
        injure(world, person_of_self(call), "Injure " + reason_of(call.integer(0)), injury_of(call.integer(0)));
        tell_harmed();
        return {};
    });
    add("void Person::Injure(int, bool)", [this, reason_of, person_of_self, injury_of](HostCall& call) -> Value {
        injure(world, person_of_self(call), "Injure " + reason_of(call.integer(0)) + (call.boolean(1) ? ", true" : ", false"), injury_of(call.integer(0)));
        tell_harmed();
        return {};
    });
    add("void Person::Injure(int, float)", [this, reason_of, person_of_self, injury_of](HostCall& call) -> Value {
        injure(world, person_of_self(call), "Injure " + reason_of(call.integer(0)) + ", " + number(call.real(1)), injury_of(call.integer(0)));
        tell_harmed();
        return {};
    });
    // mission 8 hurts persons by a third of their maximum health and then asks IsInjured.
    add("void Person::Hurt(int, float)", [this, reason_of, person_of_self, injury_of](HostCall& call) -> Value {
        const Entity entity = person_of_self(call);
        const std::string reason = reason_of(call.integer(0));
        const double amount = call.real(1);
        if (!(amount >= 0) || amount > 1e9) throw HostError("hurting by " + number(amount));
        hurt(world, entity, static_cast<float>(amount), "Hurt " + reason, injury_of(call.integer(0)));
        tell_harmed();
        return {};
    });
    add("void Person::Kill()", [this, person_of_self](HostCall& call) -> Value {
        kill(world, person_of_self(call), "Kill");
        tell_harmed();
        return {};
    });
    add("void Person::Kill(int)", [this, reason_of, person_of_self](HostCall& call) -> Value {
        kill(world, person_of_self(call), "Kill " + reason_of(call.integer(0)));
        tell_harmed();
        return {};
    });
    // Kept per reason; fire's is read by the fire step (World's Traits).
    add("void Person::SetResistance(int, float)", [this, reason_of, person_of_self](HostCall& call) -> Value {
        const Entity entity = person_of_self(call);
        const std::int32_t reason = call.integer(0);
        const std::string name = reason_of(reason);
        const double value = call.real(1);
        if (!(value >= 0) || value > 1e12) throw HostError("a resistance of " + number(value));
        touch(world, entity);
        changed(world);
        Traits& traits = world.registry.get<Traits>(entity);
        traits.resistance[static_cast<std::size_t>(reason)] = static_cast<float>(value);
        traits.resistance_set = static_cast<std::uint8_t>(traits.resistance_set | (1u << reason));
        world.fire_idle = false;
        note(world, "resistance of " + label(world, entity) + " to " + name + " set to " + number(value));
        return {};
    });

    // Armed persons (gangster.hpp states the rules). Each setter gives the person the defaults
    // first if it has no Armed. Ranges are in the scripts' unit (range_unit).
    const auto set_armed = [this, person_of_self](const HostCall& call, std::string_view what, double value, auto&& apply) {
        if (!std::isfinite(value) || value < 0 || value > 1e9) throw HostError(std::string(what) + " of " + number(value));
        const Entity entity = person_of_self(call);
        apply(arm(world, entity));
        note(world, std::string(what) + " of " + label(world, entity) + " set to " + number(value));
    };
    add("void Person::SetShootFrequency(float)", [set_armed](HostCall& call) -> Value {
        const double value = call.real(0);
        if (!(value >= 1)) throw HostError("a shoot frequency of " + number(value) + " ms");
        set_armed(call, "shoot frequency", value, [&](Armed& armed) { armed.shoot_frequency_ms = static_cast<std::int32_t>(std::lround(std::min(value, 1e9))); });
        return {};
    });
    add("void Person::SetShootRange(float)", [set_armed](HostCall& call) -> Value {
        set_armed(call, "shoot range", call.real(0), [&](Armed& armed) { armed.shoot_range = static_cast<float>(call.real(0)); });
        return {};
    });
    add("void Person::SetShootPower(float)", [set_armed](HostCall& call) -> Value {
        set_armed(call, "shoot power", call.real(0), [&](Armed& armed) { armed.shoot_power = static_cast<float>(call.real(0)); });
        return {};
    });
    add("void Person::SetCivilsFleeRange(float)", [set_armed](HostCall& call) -> Value {
        set_armed(call, "civils flee range", call.real(0), [&](Armed& armed) { armed.civils_flee_range = static_cast<float>(call.real(0)); });
        return {};
    });
    add("void Person::SetShootAtPsychologist(bool)", [set_armed](HostCall& call) -> Value {
        set_armed(call, "shooting at psychologists", call.boolean(0) ? 1 : 0, [&](Armed& armed) { armed.shoot_at_psychologist = call.boolean(0); });
        return {};
    });
    // Mission 20's Start makes this call on persons it has not filled in, and goes on: nothing
    // happens then.
    add("void Person::SetNeverResort(bool)", [set_armed](HostCall& call) -> Value {
        if (std::get<script::Object>(call.self).handle.type == 0) return {};
        set_armed(call, "never resorting", call.boolean(0) ? 1 : 0, [&](Armed& armed) { armed.never_resort = call.boolean(0); });
        return {};
    });
    add("bool Person::IsResorting()", [this, person_of_self](HostCall& call) -> Value { return resorting(world, person_of_self(call)); });
    add("void Person::SetBehaviour(int)", [this, person_of_self](HostCall& call) -> Value {
        const std::int32_t value = call.integer(0);
        if (value < 0 || value >= static_cast<std::int32_t>(std::size(behaviour_names))) throw HostError("behaviour " + std::to_string(value) + " is not a BEHAVIOUR_* constant");
        if (!behaviour_supported(value)) throw HostError(std::string(behaviour_names[value]) + " is not implemented");
        const Entity entity = person_of_self(call);
        arm(world, entity).behaviour = value;
        note(world, "behaviour of " + label(world, entity) + " set to " + behaviour_names[value]);
        return {};
    });
    // The role GetRole answers, which also decides whom gangsters attack and which injuries and
    // deaths count as whose.
    add("void Person::SetRole(int)", [this, person_of_self](HostCall& call) -> Value {
        const std::int32_t value = call.integer(0);
        if (value < 1 || value > 5) throw HostError("role " + std::to_string(value) + " is not a ROLE_* constant");
        const Entity entity = person_of_self(call);
        touch(world, entity);
        changed(world);
        world.registry.get<Traits>(entity).role = value;
        note(world, "role of " + label(world, entity) + " set to " + std::to_string(value));
        return {};
    });
    // Only a person is attacked first; another object clears the primary target (chosen without
    // evidence, probe 49).
    add("void Person::SetPrimaryTarget(GameObject*)", [this, person_of_self](HostCall& call) -> Value {
        const Entity entity = person_of_self(call);
        const Entity target = placed_at(call.handle(0), "the target");
        Armed& armed = arm(world, entity);
        if (kind(target) == Kind::person) armed.primary = target;
        else armed.primary.reset();
        note(world, "primary target of " + label(world, entity) + " set to " + label(world, target) + (kind(target) == Kind::person ? "" : ": it is not a person; it attacks no one first"));
        return {};
    });
    // The ID of the person it is shooting at, -1 while it shoots at none.
    add("int GameObject::GetAimTargetID()", [this](HostCall& call) -> Value {
        const Actions* actions = world.registry.try_get<Actions>(self(call));
        if (!actions || actions->queue.empty() || actions->queue.front().type != Action::Type::shoot) return std::int32_t{-1};
        const Entity target = actions->queue.front().object;
        return alive(world, target) ? static_cast<std::int32_t>(world.registry.get<Identity>(target).map_id) : std::int32_t{-1};
    });
    add("bool GameObject::IsAiming()", [this](HostCall& call) -> Value {
        const Armed* armed = world.registry.try_get<Armed>(self(call));
        return armed && armed->aiming;
    });
    add("void GameObject::PushActionShoot(int, Actor*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the shooter");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        const Entity target = placed_at(call.handle(1), "the target");
        if (kind(target) != Kind::person && kind(target) != Kind::object) throw HostError("shooting at " + label(world, target) + " is not implemented: only persons and objects are shot at");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::shoot, .object = target, .object_label = label(world, target)});
        return {};
    });
    for (const auto& [signature, type] : {std::pair{"void GameObject::PushActionPrepareAim(int)", Action::Type::aim}, std::pair{"void GameObject::PushActionAimEnd(int)", Action::Type::end_aim}}) {
        add(signature, [this, type](HostCall& call) -> Value {
            const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
            if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
            push(world, entity, insertion(call.integer(0)), Action{.type = type});
            return {};
        });
    }
    add("void GameObject::PushActionEquipWeapon(int, bool)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::draw, .flag = call.boolean(1)});
        return {};
    });
    // The type GetVehicleType answers from then on.
    add("void Vehicle::SetVehicleRole(int)", [this](HostCall& call) -> Value {
        const Entity entity = vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
        const std::int32_t value = call.integer(0);
        if (!std::ranges::any_of(vehicle_types, [&](const auto& named) { return named.second == value; })) throw HostError("vehicle role " + std::to_string(value) + " is not a VT_* constant");
        touch(world, entity);
        changed(world);
        world.registry.get<Cabin>(entity).role = value;
        note(world, "vehicle role of " + label(world, entity) + " set to " + std::to_string(value));
        return {};
    });
    // Nothing shoots from a vehicle here, so switching it off changes nothing; switching it on
    // fails.
    add("void Vehicle::SetAutoShoot(bool)", [this](HostCall& call) -> Value {
        const Entity entity = vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
        if (call.boolean(0)) throw HostError("shooting from " + label(world, entity) + " is not implemented");
        note(world, "auto shoot of " + label(world, entity) + " off: nothing shoots from vehicles");
        return {};
    });
    // A vehicle's energy and its maximum as the map stores them, 0 once heat destroyed it.
    // Whether it follows an order or path now. That one waiting on its way counts is chosen.
    add("bool Vehicle::IsMoving()", [this](HostCall& call) -> Value { return moving(world, vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle")); });
    add("bool Vehicle::IsDestroyed()", [this](HostCall& call) -> Value { return world.registry.get<Cabin>(vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle")).destroyed; });
    add("float Vehicle::GetEnergy()", [this](HostCall& call) -> Value { return world.registry.get<Cabin>(vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle")).energy; });
    add("float Vehicle::GetMaxEnergy()", [this](HostCall& call) -> Value { return world.registry.get<Cabin>(vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle")).max_energy; });
    add("bool GameObject::IsHydrant()", [this](HostCall& call) -> Value { return hydrant(world, self(call)); });
    add("bool GameObject::IsHydrantInUse()", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        return hydrant(world, entity) && world.registry.all_of<Hose>(entity);
    });
    // The hydrant a person's hose is joined to, or a null GameObject.
    add("GameObject GameObject::GetHydrant()", [this](HostCall& call) -> Value {
        const Hose* hose = world.registry.try_get<Hose>(self(call));
        if (!hose || kind(self(call)) != Kind::person) return script::Object{game_object, {}};
        return script::Object{game_object, handle_of(hose->other).handle};
    });
    // Data's Extinguish and Cool ask both of every person: this world has no open houses holding
    // objects and no turntable ladder baskets, so no object is in a house and no one can use a
    // basket's cannon. The parts that add them replace these answers.
    add("int GameObject::GetParentHouseID()", [this](HostCall& call) -> Value {
        self(call);
        return std::int32_t{-1};
    });
    add("bool Person::CanUseDLKCannon()", [this](HostCall& call) -> Value {
        self(call);
        return false;
    });
    // A person, or a vehicle with its cannon, sprays its object with water a second (spray_refusal
    // states when it starts and ends). Data's TLF, LPF and fire boat hold Extinguish.
    add("void GameObject::PushActionExtinguish(int, Actor*, float)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the caller");
        if (kind(entity) != Kind::person && kind(entity) != Kind::vehicle) throw HostError(label(world, entity) + " is neither a person nor a vehicle");
        const Entity target = placed_at(call.handle(1), "the target");
        const double energy = call.real(2);
        if (!(energy >= 0) || energy > 1e6) throw HostError("extinguishing with " + number(energy) + " a second");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::extinguish, .object = target, .object_label = label(world, target), .energy = static_cast<float>(energy)});
        return {};
    });
    add("void GameObject::PushActionCool(int, Actor*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the caller");
        if (kind(entity) != Kind::person && kind(entity) != Kind::vehicle) throw HostError(label(world, entity) + " is neither a person nor a vehicle");
        const Entity target = placed_at(call.handle(1), "the target");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::cool, .object = target, .object_label = label(world, target)});
        return {};
    });
    // A vehicle's hose connectors, as Data's AttachFireHose and RemoveFirehose use the GTF's.
    add("bool Vehicle::IsConnectorFree()", [this](HostCall& call) -> Value { return connector_free(world, vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle")); });
    add("bool Vehicle::IsUsingConnector(GameObject*)", [this](HostCall& call) -> Value {
        const Entity entity = vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
        return used_connector(world, entity, placed_at(call.handle(0), "the person")).has_value();
    });
    // Writes where a person stands at the connector its hose is joined to and returns true, or
    // returns false for one joined to none.
    add("bool Vehicle::GetUsedConnectorPosition(GameObject*, Vector&)", [this](HostCall& call) -> Value {
        const Entity entity = vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
        const std::optional<std::size_t> joined = used_connector(world, entity, placed_at(call.handle(0), "the person"));
        if (!joined) return false;
        call.store(1, make_vector(call, connector_point(world, entity, *joined)));
        return true;
    });
    add("void GameObject::PushActionCheckFreeConnector(int, Actor*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        const Entity target = vehicle_at(call.handle(1), "the vehicle");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::check_connector, .object = target, .object_label = label(world, target)});
        return {};
    });

    // Whether the vehicle's cannon reaches the target from where it stands (within_cannon); Data's
    // Extinguish and Cool move the vehicle to TARGET_EXTINGUISH first when it does not.
    add("bool Vehicle::CheckExtinguishDistance(GameObject*)", [this](HostCall& call) -> Value {
        const Entity entity = vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
        return within_cannon(world, entity, placed_at(call.handle(0), "the target"));
    });
    // Turns to face a point, as Extinguish turns a person to the flame.
    add("void GameObject::PushActionTurnTo(int, Vector)", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        if (kind(entity) != Kind::person && kind(entity) != Kind::vehicle) throw HostError(label(world, entity) + " cannot turn");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::turn, .target = point_of(call.arguments[1]), .to_point = true});
        return {};
    });
    // A move, the hose trailing behind: no hose has a length here (chosen without evidence, probe
    // 35). Data's RemoveFirehose walks back to the hydrant with it.
    add("void GameObject::PushActionMoveWithHose(int, Vector)", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::move, .target = point_of(call.arguments[1])});
        return {};
    });

    add("int Person::GetEnteredHouseID()", [this](HostCall& call) -> Value {
        const Traits* traits = world.registry.try_get<Traits>(self(call));
        return traits ? traits->house : std::int32_t{-1};
    });
    add("void GameObject::PushActionTurnTo(int, Actor*)", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        if (kind(entity) != Kind::person && kind(entity) != Kind::vehicle) throw HostError(label(world, entity) + " cannot turn");
        const Entity target = placed_at(call.handle(1), "the target");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::turn, .object = target, .object_label = label(world, target)});
        return {};
    });
    add("void GameObject::PushActionEnterCar(int, Actor*)", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        const Entity car = vehicle_at(call.handle(1), "the target");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::enter, .object = car, .object_label = label(world, car)});
        return {};
    });
    // The second argument, the vehicle itself in EmptyCar, is kept and printed; whether the
    // original uses it is not known (probe 30).
    add("void GameObject::PushActionLeaveCar(int, Actor*)", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        const Entity by = object_at(call.handle(1), "the target");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::leave, .object = by, .object_label = label(world, by)});
        return {};
    });

    // Lists of objects on the map: all of them, those of a name or with a prefix, compared without
    // case, in spawn order, the map's by their IDs, as on the original; the floor in none.
    add("GameObjectList Game::GetGameObjects()", [this](HostCall&) -> Value { return objects_where([](const Identity&) { return true; }); });
    add("GameObjectList Game::GetGameObjects(const char*)", [this](HostCall& call) -> Value {
        const std::string name = lower(call.text(0));
        return objects_where([&](const Identity& identity) { return lower(identity.name) == name; });
    });
    add("GameObjectList(const char*)", [this](HostCall& call) -> Value {
        const std::string name = lower(call.text(0));
        return objects_where([&](const Identity& identity) { return lower(identity.name) == name; });
    });
    add("GameObjectList Game::GetGameObjectsWithPrefix(const char*)", [this](HostCall& call) -> Value {
        const std::string prefix = lower(call.text(0));
        return objects_where([&](const Identity& identity) { return lower(identity.name).starts_with(prefix); });
    });

    // Hiding and showing (World's Hidden).
    add("void Actor::Hide()", [this](HostCall& call) -> Value {
        set_hidden(world, placed_at(std::get<script::Object>(call.self).handle, "the object"), true, "Hide");
        return {};
    });
    add("void Actor::Show()", [this](HostCall& call) -> Value {
        set_hidden(world, placed_at(std::get<script::Object>(call.self).handle, "the object"), false, "Show");
        return {};
    });
    add("bool GameObject::IsHidden()", [this](HostCall& call) -> Value { return world.registry.all_of<Hidden>(self(call)); });
    add("void GameObject::PushActionShowHide(int, bool)", [this](HostCall& call) -> Value {
        push(world, placed_at(std::get<script::Object>(call.self).handle, "the object"), insertion(call.integer(0)), Action{.type = Action::Type::show_hide, .flag = call.boolean(1)});
        return {};
    });

    // Turning and placing. The nine values are rows applied to columns, as the map's rotation;
    // only the facing they give, the model x axis seen from above, is kept (set_facing). Copying
    // another object's rotation copies its facing, and fails for one that has none.
    add("void GameObject::SetRotation(float, float, float, float, float, float, float, float, float)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        std::array<float, 9> rows{};
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const double value = call.real(i);
            if (!std::isfinite(value)) throw HostError("a rotation value of " + number(value));
            rows[i] = static_cast<float>(value);
        }
        set_facing(world, entity, facing_of(rows), "SetRotation");
        return {};
    });
    // An object that stands upright, turned to its facing: the original gives back the nine values
    // set, which are not kept here.
    add("void GameObject::GetRotation(float&, float&, float&, float&, float&, float&, float&, float&, float&)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        const Faces* faces = world.registry.try_get<Faces>(entity);
        const auto placed = world.placed_facings.find(world.registry.get<Identity>(entity).map_id);
        const Facing facing = faces ? faces->value : placed != world.placed_facings.end() ? placed->second : Facing{1, 0};
        const float rows[]{facing[0], -facing[1], 0, facing[1], facing[0], 0, 0, 0, 1};
        for (std::size_t i = 0; i < std::size(rows); ++i) call.store(i, rows[i]);
        return {};
    });
    add("void GameObject::SetRotation(GameObject*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        const Entity other = placed_at(call.handle(0), "the other object");
        // An object that has not turned faces as the map placed it; one a script created and never
        // turned faces as no other does.
        const Faces* faces = world.registry.try_get<Faces>(other);
        const auto placed = world.placed_facings.find(world.registry.get<Identity>(other).map_id);
        if (!faces && placed == world.placed_facings.end()) throw HostError(label(world, other) + " has no facing to copy: it was created and has not turned");
        set_facing(world, entity, faces ? faces->value : placed->second, "SetRotation as " + label(world, other));
        return {};
    });
    // Puts an object on the ground where it stands, as LA Mod's dispatch commands call it after
    // SetPosition and mission 13 on its sunk cars (chosen without evidence, probe 38).
    add("void GameObject::UpdatePlacement()", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        if (world.registry.all_of<Unplaced>(entity)) {
            note(world, label(world, entity) + " stays where it is: its placement is none");
            return {};
        }
        Vec3 at = world.registry.get<Position>(entity).value;
        at[2] = ground(at[0], at[1]);
        place(world, entity, at);
        return {};
    });
    // Missions 8 and 14 take objects they move below or off the ground so, and the tutorial a
    // marker (Unplaced).
    add("void GameObject::SetPlacementNone()", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        if (world.registry.all_of<Unplaced>(entity)) return {};
        touch(world, entity);
        changed(world);
        world.registry.emplace<Unplaced>(entity);
        note(world, "placement of " + label(world, entity) + " none");
        return {};
    });
    // Writes a free position near the one given into it and returns true, or leaves it and returns
    // false (free_position). Mission 19 places squad members it moves so; LA Mod's dispatch
    // commands place called cars. Only the form with a radius is registered.
    // FindAvailablePosition gave the same in the third probe run; without a radius it looks as far as
    // mission 19 does (chosen), and what its last argument says is not known.
    for (const char* signature : {"bool Game::FindFreePosition(GameObject*, Vector&, float)", "bool Game::FindAvailablePosition(GameObject*, Vector&)",
                                  "bool Game::FindAvailablePosition(GameObject*, Vector&, float)", "bool Game::FindAvailablePosition(GameObject*, Vector&, float, bool)"}) add(signature, [this](HostCall& call) -> Value {
        const Entity entity = placed_at(call.handle(0), "the object");
        const auto* pointer = std::get_if<script::Pointer>(&call.arguments[1]);
        const std::shared_ptr<script::Store> store = pointer && !pointer->null ? pointer->store.lock() : nullptr;
        if (!store) throw HostError("the position to look near is null");
        const Vec3 wanted = point_of(store->slots[pointer->index]);
        const double radius = call.arguments.size() > 2 ? call.real(2) : 300;
        if (!(radius >= 0) || radius > 1e5) throw HostError("a radius of " + number(radius));
        const std::optional<Vec3> found = free_position(entity, wanted, radius);
        if (!found) {
            note(world, "free position for " + label(world, entity) + " within " + number(radius) + " of " + text(wanted) + ": none");
            return false;
        }
        note(world, "free position for " + label(world, entity) + " within " + number(radius) + " of " + text(wanted) + ": " + text(*found));
        call.store(1, make_vector(call, *found));
        return true;
    });

    add("float Game::GetGroundHeight(float, float)", [this](HostCall& call) -> Value { return ground(static_cast<float>(call.real(0)), static_cast<float>(call.real(1))); });
    // How many ticks run in the time of one, times the player's speed: in the third probe run the
    // ticks came 25 ms apart at 2.
    add("void Game::SetGameSpeed(float)", [this](HostCall& call) -> Value {
        const double speed = call.real(0);
        if (!(speed > 0) || speed > 100) throw HostError("a game speed of " + number(speed));
        script_speed = speed;
        note(world, "game speed " + number(speed));
        return {};
    });

    // Selectability as a whole (set_objects_selectable), which the tutorial turns off and on.
    add("void Game::SetObjectsSelectable(bool)", [this](HostCall& call) -> Value {
        set_objects_selectable(world, call.boolean(0));
        return {};
    });
    // Sends a person or vehicle off the map at the next boundary, as one that reached its exit
    // leaves, with OnMissionLeft for it and its occupants (chosen without evidence, probe 38).
    add("void GameObject::PushActionPutInBase(int)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        if (kind(entity) != Kind::person && kind(entity) != Kind::vehicle) throw HostError(label(world, entity) + " is neither a person nor a vehicle");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::put_in_base});
        return {};
    });

    // Picking up, dropping and unloading (World's pick_up and put_down). Only persons are carried
    // here, so carrying anything and carrying objects both mean carrying a person: Data's Drop
    // asks the second of a firefighter who picked up a dead animal.
    add("void GameObject::PushActionPickUp(int, Actor*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        if (kind(entity) != Kind::person && kind(entity) != Kind::vehicle) throw HostError(label(world, entity) + " is neither a person nor a vehicle");
        const Entity target = placed_at(call.handle(1), "the target");
        if (kind(target) != Kind::person) throw HostError("picking up " + label(world, target) + ", which is not a person, is not implemented");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::pick_up, .object = target, .object_label = label(world, target)});
        return {};
    });
    for (const auto& [signature, type] : {std::pair{"void GameObject::PushActionDrop(int)", Action::Type::drop}, std::pair{"void GameObject::PushActionUnloadPerson(int)", Action::Type::unload}}) {
        const Action::Type made = type;
        add(signature, [this, made](HostCall& call) -> Value {
            const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
            if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
            push(world, entity, insertion(call.integer(0)), Action{.type = made});
            return {};
        });
    }
    for (const char* signature : {"bool GameObject::IsCarryingAnything()", "bool GameObject::IsCarryingObjects()"}) {
        add(signature, [this](HostCall& call) -> Value {
            const Holding* holding = world.registry.try_get<Holding>(self(call));
            return holding && !holding->arrested;
        });
    }

    // Triggers by name, compared without case (set_trigger_active). Missions switch one off once
    // it has done its work, mission 01's target_church among them. A name no trigger has is traced.
    add("void Game::DeactivateTrigger(const char*)", [this](HostCall& call) -> Value {
        set_trigger_active(world, call.text(0), false);
        return {};
    });
    add("void Game::ActivateTrigger(const char*)", [this](HostCall& call) -> Value {
        set_trigger_active(world, call.text(0), true);
        return {};
    });
    // Whether a squad member or squad vehicle outside any vehicle stands in a trigger of the name,
    // by in_trigger, whatever the trigger's kinds (chosen without evidence, probe 17).
    add("bool Game::IsSquadInTrigger(const char*)", [this](HostCall& call) -> Value {
        const std::string name = lower(call.text(0));
        for (const Trigger& trigger : world.triggers) {
            if (lower(trigger.name) != name) continue;
            for (const Entity entity : world.spawned) {
                if (!enters_triggers(kind(entity)) || world.registry.all_of<Inside>(entity)) continue;
                const Trigger squads{trigger.name, {}, {}, trigger_person_squads | trigger_vehicle_squads, {}};
                if (reports(world, squads, entity) && in_trigger(world, trigger, entity)) return true;
            }
        }
        return false;
    });

    // Timers belong to the mission (Appendix C lists them under Mission).
    const auto timer = [this](HostCall& call, bool repeat) -> Value {
        const double seconds = call.real(1);
        if (!(seconds >= 0) || seconds > 1e6 || (repeat && seconds <= 0)) throw HostError("a timer of " + number(seconds) + " s");
        start_timer(world, call.text(0), static_cast<float>(seconds), repeat);
        return {};
    };
    add("void Mission::StartSingleTimer(const char*, float)", [timer](HostCall& call) { return timer(call, false); });
    add("void Mission::StartIntervalTimer(const char*, float)", [timer](HostCall& call) { return timer(call, true); });
    add("void Mission::StopTimer(const char*)", [this](HostCall& call) -> Value {
        stop_timer(world, call.text(0));
        return {};
    });
    add("bool Mission::TimerIsStarted(const char*)", [this](HostCall& call) -> Value { return std::ranges::contains(world.timers, call.text(0), &Timer::name); });

    // Objects by map ID and name. GetActor gives the object of the ID, or a null Actor for an ID
    // no object has: mission 01 asks it for the IDs its action callbacks receive.
    add("Actor Game::GetActor(int)", [this](HostCall& call) -> Value {
        const std::int32_t id = call.integer(0);
        for (const Entity entity : world.spawned) {
            if (entity != floor && static_cast<std::int32_t>(world.registry.get<Identity>(entity).map_id) == id) return handle_of(entity);
        }
        return script::Object{actor, {}};
    });
    // Idle is having no action queued and following no path, as on the original.
    add("bool GameObject::IsIdle()", [this](HostCall& call) -> Value { return !world.registry.all_of<Actions>(self(call)) && !on_path(self(call)); });
    add("int GameObject::GetNumActions()", [this](HostCall& call) -> Value {
        const Actions* actions = world.registry.try_get<Actions>(self(call));
        return static_cast<std::int32_t>(actions ? actions->queue.size() : on_path(self(call)));
    });

    // Lists of persons and vehicles on the map, in spawn order, those in vehicles among them, as
    // they were when asked for: persons of a name, compared without case; the squad members of
    // the kinds person_type gives, firefighters being FIREFIGHTER, FIREFIGHTERMASK and
    // FIREFIGHTERABC; and vehicles whose type, a VT_ value, lies between the two given, as
    // mission 01 passes the same type twice. Which kinds the original counts as firefighters,
    // and what VehicleList's two values are, is not established (probe 39).
    add("PersonList(const char*)", [this](HostCall& call) -> Value {
        const std::string name = lower(call.text(0));
        std::vector<Entity> found;
        for (const Entity entity : world.spawned) {
            if (kind(entity) == Kind::person && lower(world.registry.get<Identity>(entity).name) == name) found.push_back(entity);
        }
        return list_of(found);
    });
    for (const auto& [signature, kinds] : {std::pair{"PersonList Game::GetFirefighters()", std::vector<std::string_view>{"PT_FIREFIGHTER_NORMAL", "PT_FIREFIGHTER_MASK", "PT_FIREFIGHTER_ABC"}},
                                           std::pair{"PersonList Game::GetDoctors()", std::vector<std::string_view>{"PT_DOCTOR"}},
                                           std::pair{"PersonList Game::GetParamedics()", std::vector<std::string_view>{"PT_PARAMEDIC"}}}) {
        add(signature, [this, kinds](HostCall&) -> Value {
            std::vector<Entity> found;
            for (const Entity entity : world.spawned) {
                if (kind(entity) == Kind::person && std::ranges::contains(kinds, person_types[static_cast<std::size_t>(person_type(entity))].second)) found.push_back(entity);
            }
            return list_of(found);
        });
    }
    add("VehicleList(int, int)", [this](HostCall& call) -> Value {
        const std::int32_t low = call.integer(0), high = call.integer(1);
        std::vector<Entity> found;
        for (const Entity entity : world.spawned) {
            if (kind(entity) != Kind::vehicle) continue;
            const std::optional<std::int32_t> type = prototype_of(world.registry.get<Identity>(entity).prototype).task_type;
            if (type && *type >= low && *type <= high) found.push_back(entity);
        }
        const Value list = object_list_of(found);
        return script::Object{vehicle_list, Handle{vehicle_list, std::get<script::Object>(list).handle.index, part_generation()}};
    });
    const auto vehicles_in = [this](const HostCall& call) -> const std::vector<Handle>& {
        static const std::vector<Handle> none;
        const Handle handle = std::get<script::Object>(call.self).handle;
        return handle.type == 0 ? none : object_lists.at(handle.index);
    };
    add("int VehicleList::GetNumVehicles()", [vehicles_in](HostCall& call) -> Value { return static_cast<std::int32_t>(vehicles_in(call).size()); });
    // A vehicle deleted since the list was made is a handle that fails when used.
    add("Vehicle* VehicleList::GetVehicle(int)", [this, vehicles_in](HostCall& call) -> Value {
        const std::vector<Handle>& vehicles = vehicles_in(call);
        const std::int32_t i = call.integer(0);
        if (i < 0 || static_cast<std::size_t>(i) >= vehicles.size()) throw HostError("vehicle " + std::to_string(i) + " of a list of " + std::to_string(vehicles.size()));
        return script::Object{vehicle, vehicles[static_cast<std::size_t>(i)]};
    });
    // Whether a vehicle of the type stands on the map with no action queued and not destroyed
    // (chosen without evidence, probe 39). Mission 01 passes 0 for the other two values, whose
    // meaning is not known; the original found none with either at 1 or 2 where it did with 0.
    add("bool Game::ExistsFreeVehicle(int, int, int)", [this](HostCall& call) -> Value {
        const std::int32_t type = call.integer(0);
        if (call.integer(1) != 0 || call.integer(2) != 0) return false;
        return std::ranges::any_of(world.spawned, [&](Entity entity) {
            if (kind(entity) != Kind::vehicle || world.registry.all_of<Actions>(entity)) return false;
            const Cabin* cabin = world.registry.try_get<Cabin>(entity);
            return cabin && !cabin->destroyed && prototype_of(world.registry.get<Identity>(entity).prototype).task_type == type;
        });
    });

    // Paths by name, compared without case, in the map's order. Mission 01 keeps its workers'
    // escape paths so and keeps them from deleting the workers at their ends.
    add("PathList(const char*)", [this](HostCall& call) -> Value {
        const std::string name = lower(call.text(0));
        auto found = std::ranges::find(path_lists, name);
        if (found == path_lists.end()) found = path_lists.insert(path_lists.end(), name);
        const auto index = static_cast<std::uint32_t>(found - path_lists.begin());
        return script::Object{path_list, Handle{path_list, index, part_generation()}};
    });
    const auto paths_in = [this](const HostCall& call) {
        const Handle handle = std::get<script::Object>(call.self).handle;
        return handle.type == 0 ? std::vector<std::uint32_t>{} : paths_named(path_lists.at(handle.index));
    };
    add("int PathList::GetNumPaths()", [paths_in](HostCall& call) -> Value { return static_cast<std::int32_t>(paths_in(call).size()); });
    add("Path* PathList::GetPath(int)", [this, paths_in](HostCall& call) -> Value {
        const std::vector<std::uint32_t> paths = paths_in(call);
        const std::int32_t i = call.integer(0);
        if (i < 0 || static_cast<std::size_t>(i) >= paths.size()) throw HostError("path " + std::to_string(i) + " of a list of " + std::to_string(paths.size()));
        return script::Object{path_class, Handle{path_class, paths[static_cast<std::size_t>(i)], part_generation()}};
    });
    // Every waiting point of the name.
    for (const auto& [signature, active] : {std::pair{"void Game::ActivateWaitingPoint(const char*)", true}, std::pair{"void Game::DeactivateWaitingPoint(const char*)", false}}) {
        add(signature, [this, active](HostCall& call) -> Value {
            const std::string name = lower(call.text(0));
            std::size_t count = 0;
            touch_level(world);
            for (WaitingPoint& point : world.level.waiting_points) {
                if (lower(point.name) != name) continue;
                point.active = active;
                ++count;
            }
            note(world, std::string(active ? "activate" : "deactivate") + " waiting point '" + std::string(call.text(0)) + "': " + std::to_string(count) + " of that name");
            return {};
        });
    }
    add("void Path::SetOnFinishDeleteObject(bool)", [this](HostCall& call) -> Value {
        const Handle handle = std::get<script::Object>(call.self).handle;
        if (handle.type == 0) throw HostError("the path is null");
        set_path_deletes(world, handle.index, call.boolean(0));
        return {};
    });
    // Fleeing along a path of the map (set_fleeing states the rules).
    add("void Person::SetEscapePath(const char*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        const std::vector<std::uint32_t> paths = paths_named(lower(call.text(0)));
        if (paths.empty()) throw HostError("no path is named '" + std::string(call.text(0)) + "'");
        set_escape_path(world, entity, paths[0]);
        return {};
    });
    add("void Person::SetFleeing(bool)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        set_fleeing(world, entity, call.boolean(0));
        return {};
    });
    add("void GameObject::SetHighlighted(bool)", [this](HostCall& call) -> Value {
        set_highlighted(world, placed_at(std::get<script::Object>(call.self).handle, "the object"), call.boolean(0));
        return {};
    });
    // Falling objects (rigid.hpp). Mission 01's collapse unfreezes two pieces of its church and
    // pushes the barrel when one hits it. ApplyForce's first value names a body of the object's
    // physics object, as mission 18 passes 3 and 13 for a person's ragdoll; an object's body here
    // is one, 0. The form with a float, which moved nothing in the third probe run, and the forms
    // of EnablePhysicsSimulation with flags are not registered.
    const auto falling_at = [this](const HostCall& call) {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        if (const std::optional<std::string> refusal = fall_refusal(world, entity)) throw HostError(*refusal);
        return entity;
    };
    using Switch = void (*)(World&, Entity);
    for (const auto& [signature, turn] : {std::pair<const char*, Switch>{"void GameObject::UnfreezePhysics()", unfreeze},
                                          std::pair<const char*, Switch>{"void GameObject::FreezePhysics()", freeze},
                                          std::pair<const char*, Switch>{"void GameObject::EnablePhysicsSimulation()", enable_physics},
                                          std::pair<const char*, Switch>{"void GameObject::DisablePhysicsSimulation()", disable_physics}}) {
        add(signature, [this, falling_at, act = turn](HostCall& call) -> Value {
            act(world, falling_at(call));
            return {};
        });
    }
    // The original takes a speed in units a tick and answers it in units a second.
    add("void GameObject::SetPhysicsVelocity(float, float, float)", [this, falling_at](HostCall& call) -> Value {
        const auto unit = [&](std::size_t i) { return static_cast<float>(call.real(i) * 20); };
        set_fall_speed(world, falling_at(call), {unit(0), unit(1), unit(2)});
        return {};
    });
    add("void GameObject::SetPhysicsPosition(Vector)", [this, falling_at](HostCall& call) -> Value {
        place(world, falling_at(call), point_of(call.arguments[0]));
        return {};
    });
    add("void GameObject::ApplyForce(int, Vector, Vector)", [this, falling_at](HostCall& call) -> Value {
        const Entity entity = falling_at(call);
        if (call.integer(0) != 0) throw HostError("body " + std::to_string(call.integer(0)) + " of " + label(world, entity) + ", which has one body, 0");
        apply_force(world, entity, point_of(call.arguments[1]), point_of(call.arguments[2]));
        return {};
    });
    // Settings of a body (rigid.hpp), for objects, persons and vehicles alike. Mission 14 gives
    // its waggons a friction of 9,000,000 before they may slide, missions 14 and 15 set a response
    // by forces on what they then move into others, and mission 11 on its plane.
    const auto settled_at = [this](const HostCall& call) {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        if (const std::optional<std::string> refusal = settings_refusal(world, entity)) throw HostError(*refusal);
        return entity;
    };
    add("void GameObject::SetPhysicsFriction(float)", [this, settled_at](HostCall& call) -> Value {
        set_friction(world, settled_at(call), static_cast<float>(call.real(0)));
        return {};
    });
    add("void GameObject::SetCollisionResponseByForces(float)", [this, settled_at](HostCall& call) -> Value {
        set_response(world, settled_at(call), static_cast<float>(call.real(0)));
        return {};
    });
    // PHYSIC_COLLISION_NOEXTERNALBODIES leaves nothing out that was seen: in the third probe run a
    // barrel with it landed on another as one without did. NOTRACELINE, which only the tutorial's
    // field in the hostages' house gets, collides as any other: no line traced here stops at an
    // object. NOINTERNALBODIES fails: which bodies are internal to an object is not established.
    add("void GameObject::SetCollisionMode(int)", [this, settled_at](HostCall& call) -> Value {
        const Entity entity = settled_at(call);
        const std::int32_t value = call.integer(0);
        if (value < 0 || value >= static_cast<std::int32_t>(std::size(collision_modes))) throw HostError(std::to_string(value) + " is no PHYSIC_COLLISION_ value");
        const auto& [name, mode] = collision_modes[value];
        if (!mode) throw HostError(std::string(name) + " is not implemented: what it leaves out is not established");
        set_collision_mode(world, entity, *mode);
        return {};
    });
    // A particle effect object starts and stops emitting (Emission). HasParticleEffectEnded
    // answers that one stopped or over (effect_end) has ended: mission 10 starts each firework
    // again once it has. Starting one that a script stopped lets it run on from where it was;
    // any other starts afresh. Stopping one stopped already changes nothing. On an object that is
    // no particle effect both are presentation without a window, traced as the others are
    // (below).
    const auto effect_over = [this](Entity entity) {
        const Emission* emission = world.registry.try_get<Emission>(entity);
        return effect_end(effect_of(entity), emission ? emission->started_ms : 0);
    };
    const auto emit = [this, effect_over](HostCall& call, bool start) {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        if (!prototype_of(world.registry.get<Identity>(entity).prototype).particle) {
            note(world, start ? "present GameObject::StartParticleEffect() on " + label(world, entity) : "present " + label(world, entity) + " StopParticleEffect()");
            return;
        }
        const Emission* emission = world.registry.try_get<Emission>(entity);
        if (!start && emission && emission->stopped_ms >= 0) return;
        touch(world, entity);
        changed(world);
        if (start) {
            const bool held = emission && emission->stopped_ms >= 0 && emission->stopped_ms < effect_over(entity);
            const std::int64_t started = held ? emission->started_ms + world.now_ms - emission->stopped_ms : world.now_ms;
            world.registry.emplace_or_replace<Emission>(entity, started, -1);
        } else {
            world.registry.get_or_emplace<Emission>(entity).stopped_ms = world.now_ms;
        }
        note(world, "effect " + label(world, entity) + (start ? " starts" : " stops"));
    };
    add("void GameObject::StartParticleEffect()", [emit](HostCall& call) -> Value {
        emit(call, true);
        return {};
    });
    add("void GameObject::StopParticleEffect()", [emit](HostCall& call) -> Value {
        emit(call, false);
        return {};
    });
    add("bool GameObject::HasParticleEffectEnded()", [this, effect_over](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        const Emission* emission = world.registry.try_get<Emission>(entity);
        return (emission && emission->stopped_ms >= 0) || effect_over(entity) <= world.now_ms;
    });

    // Pulling (World's pull). A person takes hold of an object that is no person or vehicle, as
    // Data's Pull walks it beside one first; StopPull lets go. Pulling anything else does nothing, as
    // pulling a car did on the original.
    add("void GameObject::PushActionPull(int, Actor*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        const Entity target = placed_at(call.handle(1), "the object");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::pull, .object = target, .object_label = label(world, target)});
        return {};
    });
    add("void GameObject::PushActionStopPulling(int)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::stop_pull});
        return {};
    });

    // Objectives, by name, compared with case as the HUD's texts are keys. As in the third probe
    // run, adding a name again leaves it as it is, and setting one never added is remembered
    // without adding it. A mission without objectives has accomplished them all.
    const auto objective = [this](std::string_view name) {
        return std::ranges::find(world.level.objectives, name, &Objective::name);
    };
    const auto add_objective = [this, objective](std::string_view name, std::string_view text, std::string_view done) {
        touch_level(world);
        if (const auto found = objective(name); found != world.level.objectives.end()) {
            if (found->added) {
                note(world, "objective '" + std::string(name) + "' was added already");
                return;
            }
            world.level.objectives.erase(found);
        }
        world.level.objectives.push_back({std::string(name), std::string(text), std::string(done)});
        // The name is the game string the objectives window shows (objectives.xml); the other
        // two name the supervisor's videos in Lang/<language>/Supervisor, and stay names.
        note(world, "objective " + game_text(name) + " added, '" + std::string(text) + "', '" + std::string(done) + "'");
    };
    add("void Mission::AddObjective(const char*)", [add_objective](HostCall& call) -> Value {
        add_objective(call.text(0), "", "");
        return {};
    });
    add("void Mission::AddObjective(const char*, const char*, const char*)", [add_objective](HostCall& call) -> Value {
        add_objective(call.text(0), call.text(1), call.text(2));
        return {};
    });
    // d03 removes its objective to add it again with a new count. One never added is left (chosen
    // without evidence, probe 39).
    add("void Mission::RemoveObjective(const char*)", [this, objective](HostCall& call) -> Value {
        const std::string name(call.text(0));
        const auto found = objective(name);
        if (found == world.level.objectives.end() || !found->added) {
            note(world, "objective '" + name + "' was never added; RemoveObjective leaves it");
            return {};
        }
        touch_level(world);
        world.level.objectives.erase(found);
        note(world, "objective '" + name + "' removed");
        return {};
    });
    add("void Mission::RemoveAllObjectives()", [this](HostCall&) -> Value {
        touch_level(world);
        world.level.objectives.clear();
        note(world, "every objective removed");
        return {};
    });
    add("bool Mission::HasObjective(const char*)", [this, objective](HostCall& call) -> Value {
        const auto found = objective(call.text(0));
        return found != world.level.objectives.end() && found->added;
    });
    add("bool Mission::IsObjectiveAccomplished(const char*)", [this, objective](HostCall& call) -> Value {
        const auto found = objective(call.text(0));
        return found != world.level.objectives.end() && found->accomplished;
    });
    add("void Mission::SetObjectiveAccomplished(const char*, bool)", [this, objective](HostCall& call) -> Value {
        const std::string name(call.text(0));
        // Mission 3 calls it every tick on an objective it adds only once someone is hurt.
        touch_level(world);
        if (objective(name) == world.level.objectives.end()) world.level.objectives.push_back({.name = name, .added = false});
        objective(name)->accomplished = call.boolean(1);
        note(world, "objective '" + name + (call.boolean(1) ? "' accomplished" : "' not accomplished"));
        return {};
    });
    add("bool Mission::AllObjectivesAccomplished()", [this](HostCall&) -> Value {
        return std::ranges::all_of(world.level.objectives, [](const Objective& each) { return each.accomplished || !each.added; });
    });
    // The map's own mission conditions, the editor's default logic, are not read: nothing of them
    // speaks against the mission and nothing is left to fulfil (chosen, probe 39).
    add("bool Mission::IsDefaultLogicPositive()", [](HostCall&) -> Value { return true; });
    add("bool Mission::IsDefaultLogicNegative()", [](HostCall&) -> Value { return false; });
    // A cutscene is kept as running, which scripts read back, with where the camera was when it
    // started. The timers running then wait for its end (hold_timers). It holds the player's view
    // (State::run); the player's other orders are not refused while it runs, as what the original
    // holds back then is not known (probe 39). StartCutScene's bool, useCamLimitsForTransition_ in
    // Em4.exe, is not read: no transition here keeps to the player's limits.
    const auto start_cutscene = [this](HostCall&) -> Value {
        touch_level(world);
        world.level.cutscene = true;
        world.level.camera.before_cutscene = camera_at(world.level.camera, static_cast<double>(world.now_ms));
        hold_timers(world);
        note(world, "cutscene starts");
        return {};
    };
    add("void Mission::StartCutScene()", start_cutscene);
    add("void Mission::StartCutScene(bool)", start_cutscene);
    // EndCutScene(bool restoreOldCamLocation_ = false, float restoreTransitionDuration_ = 0), as
    // Em4.exe gives it: restoring, the camera goes back to where the cutscene found it by a
    // transition, whose end the mission hears of as any other's (chosen without evidence, probe 56).
    const auto end_cutscene = [this](HostCall& call) -> Value {
        touch_level(world);
        world.level.cutscene = false;
        release_timers(world);
        note(world, "cutscene ends");
        if (!call.arguments.empty() && call.boolean(0)) {
            const double seconds = call.arguments.size() > 1 ? call.real(1) : 0;
            start_transition(world.level.camera.before_cutscene, seconds, true, false);
            note(world, "camera transition back over " + number(seconds) + " s");
        }
        return {};
    };
    add("void Mission::EndCutScene()", end_cutscene);
    add("void Mission::EndCutScene(bool)", end_cutscene);
    add("void Mission::EndCutScene(bool, float)", end_cutscene);
    add("bool Mission::IsCutSceneRunning()", [this](HostCall&) -> Value { return world.level.cutscene; });
    // The black bars: ShowBlackBars(float duration_), HideBlackBars(float duration_) and
    // CloseBlackBars(float duration_, float blackDuration_), as Em4.exe names them. A duration of
    // 0, their default, takes em4.cfg's e4_blackbar_fadetime of 3 s (chosen without evidence,
    // probe 56).
    const auto black_bars = [this](SceneCamera::Bars bars, std::string_view shown) {
        return [this, bars, shown](HostCall& call) -> Value {
            const double seconds = call.arguments.empty() ? 0 : call.real(0);
            const double black = call.arguments.size() > 1 ? call.real(1) : 0;
            if (!std::isfinite(seconds) || seconds < 0 || !std::isfinite(black) || black < 0) {
                throw HostError("black bars over " + number(seconds) + " s, black for " + number(black) + " s");
            }
            touch_level(world);
            SceneCamera& camera = world.level.camera;
            camera.bars = bars;
            camera.bars_ms = world.now_ms;
            camera.bars_s = seconds == 0 ? 3.0f : static_cast<float>(seconds);
            camera.black_s = static_cast<float>(black);
            note(world, "black bars " + std::string(shown) + " over " + number(camera.bars_s) + " s" + (black > 0 ? ", black for " + number(black) + " s" : ""));
            return {};
        };
    };
    add("void Mission::ShowBlackBars()", black_bars(SceneCamera::Bars::shown, "shown"));
    add("void Mission::ShowBlackBars(float)", black_bars(SceneCamera::Bars::shown, "shown"));
    add("void Mission::HideBlackBars()", black_bars(SceneCamera::Bars::hidden, "hidden"));
    add("void Mission::HideBlackBars(float)", black_bars(SceneCamera::Bars::hidden, "hidden"));
    add("void Mission::CloseBlackBars(float, float)", black_bars(SceneCamera::Bars::closed, "closed"));

    // The camera: where it is, as the eye's position, and where it looks.
    const auto camera_now = [this] { return camera_at(world.level.camera, static_cast<double>(world.now_ms)); };
    add("Vector Camera::Get()", [this, camera_now](HostCall& call) -> Value { return make_vector(call, camera_now().eye); });
    // GetRotation(float& roll_, float& pitch_, float& yaw_), in Em4.exe's order, which the
    // tutorial follows; missions 4, 6, 7 and 17 and LA's lamod03 name the first yaw.
    add("void Camera::GetRotation(float&, float&, float&)", [camera_now](HostCall& call) -> Value {
        const View view = camera_now();
        call.store(0, view.roll);
        call.store(1, view.pitch);
        call.store(2, view.yaw);
        return {};
    });
    add("void Camera::GetDirection(float&, float&, float&)", [camera_now](HostCall& call) -> Value {
        const View view = camera_now();
        const float yaw = view.yaw * std::numbers::pi_v<float> / 180, pitch = view.pitch * std::numbers::pi_v<float> / 180;
        call.store(0, std::cos(pitch) * std::cos(yaw));
        call.store(1, std::cos(pitch) * std::sin(yaw));
        call.store(2, -std::sin(pitch));
        return {};
    });
    // GetTransition(const char* name_, Vector& pos_, float& yaw_, float& pitch_, float& roll_): a
    // camera location of the map.
    add("void Camera::GetTransition(const char*, Vector&, float&, float&, float&)", [this](HostCall& call) -> Value {
        const View view = camera_location(call.text(0));
        call.store(1, make_vector(call, view.eye));
        call.store(2, view.yaw);
        call.store(3, view.pitch);
        call.store(4, view.roll);
        return {};
    });
    // StartTransition(const char* Target_, float Duration_, bool stopSmooth_ = true, bool
    // startSmooth_ = false): to a camera location of the map.
    add("void Camera::StartTransition(const char*, float)", [this](HostCall& call) -> Value {
        start_transition(camera_location(call.text(0)), call.real(1), true, false);
        note(world, "camera transition to '" + std::string(call.text(0)) + "' over " + number(call.real(1)) + " s");
        return {};
    });
    add("void Camera::StartTransition(const char*, float, bool)", [this](HostCall& call) -> Value {
        start_transition(camera_location(call.text(0)), call.real(1), call.boolean(2), false);
        note(world, "camera transition to '" + std::string(call.text(0)) + "' over " + number(call.real(1)) + " s" + (call.boolean(2) ? "" : ", no smooth stop"));
        return {};
    });
    add("void Camera::StartTransition(const char*, float, bool, bool)", [this](HostCall& call) -> Value {
        start_transition(camera_location(call.text(0)), call.real(1), call.boolean(2), call.boolean(3));
        note(world, "camera transition to '" + std::string(call.text(0)) + "' over " + number(call.real(1)) + " s" + (call.boolean(2) ? "" : ", no smooth stop") +
                        (call.boolean(3) ? ", smooth start" : ""));
        return {};
    });
    // StartTransition(Vector pos_, float yaw_, float pitch_, float roll_, float duration_): to an
    // eye and its angles, as missions 4 and 7 go back to a view Get and GetRotation gave.
    add("void Camera::StartTransition(Vector, float, float, float, float)", [this](HostCall& call) -> Value {
        const View to{.eye = point_of(call.arguments[0]), .yaw = static_cast<float>(call.real(1)), .pitch = static_cast<float>(call.real(2)), .roll = static_cast<float>(call.real(3))};
        start_transition(to, call.real(4), true, false);
        note(world, "camera transition to " + text(to.eye) + " over " + number(call.real(4)) + " s");
        return {};
    });
    // StartTransition(Vector Pos_, float height_, float yaw_, float pitch_, float roll_, float
    // duration_): mission 6 passes an exploding car's position and the camera's height. The eye
    // looks at that point from that height, or stands above it where it cannot look down at it,
    // and then keeps to the player's heights, 1,400 to 3,500 above the ground, as in the third
    // probe run.
    add("void Camera::StartTransition(Vector, float, float, float, float, float)", [this](HostCall& call) -> Value {
        const Vec3 point = point_of(call.arguments[0]);
        View to = looking_at(point, static_cast<float>(call.real(1)), static_cast<float>(call.real(2)), static_cast<float>(call.real(3)), static_cast<float>(call.real(4)));
        const float below = ground(to.eye[0], to.eye[1]);
        to.eye[2] = std::clamp(to.eye[2], below + 1400, below + 3500);
        start_transition(to, call.real(5), true, false);
        note(world, "camera transition to look at " + text(point) + " over " + number(call.real(5)) + " s");
        return {};
    });
    // To a camera location at once. A transition running stops, and its end is not told (chosen
    // without evidence, probe 56).
    add("void Camera::SetCameraToLocation(const char*)", [this](HostCall& call) -> Value {
        const View to = camera_location(call.text(0));
        touch_level(world);
        world.level.camera.view = to;
        world.level.camera.end_ms = -1;
        note(world, "camera set to '" + std::string(call.text(0)) + "'");
        return {};
    });
    // What the player may do to the view, which play holds to. The tutorial calls
    // DisableCameraXYMovement "to disable entry point", so it also withdraws EnableEntryPoint.
    const auto freedom = [this](bool SceneCamera::* flag, bool on, std::string_view shown) {
        return [this, flag, on, shown](HostCall&) -> Value {
            touch_level(world);
            world.level.camera.*flag = on;
            if (flag == &SceneCamera::moves && !on) world.level.camera.entry_point = false;
            note(world, "the player " + std::string(on ? "may " : "may not ") + std::string(shown));
            return {};
        };
    };
    add("void Camera::EnableCameraXYMovement()", freedom(&SceneCamera::moves, true, "move the camera"));
    add("void Camera::DisableCameraXYMovement()", freedom(&SceneCamera::moves, false, "move the camera"));
    add("void Camera::EnableCameraZMovement()", freedom(&SceneCamera::zooms, true, "raise or lower the camera"));
    add("void Camera::DisableCameraZMovement()", freedom(&SceneCamera::zooms, false, "raise or lower the camera"));
    add("void Camera::EnableCameraRotation()", freedom(&SceneCamera::rotates, true, "turn the camera"));
    add("void Camera::DisableCameraRotation()", freedom(&SceneCamera::rotates, false, "turn the camera"));
    add("void Camera::EnableEntryPoint()", freedom(&SceneCamera::entry_point, true, "jump to the entry point"));

    // The rain, kept for scripts to read back: no map's weather is read, and nothing in this world
    // depends on rain (probe 39).
    add("float Weather::GetRainIntensity()", [this](HostCall&) -> Value { return world.level.rain; });
    add("void Weather::SetRainIntensity(float)", [this](HostCall& call) -> Value {
        const double rain = call.real(0);
        if (!std::isfinite(rain)) throw HostError("a rain intensity of " + number(rain));
        touch_level(world);
        world.level.rain = static_cast<float>(rain);
        note(world, "rain intensity " + number(rain));
        return {};
    });
    add("void Weather::SetRainVisible(bool)", [this](HostCall& call) -> Value {
        touch_level(world);
        world.level.rain_visible = call.boolean(0);
        note(world, call.boolean(0) ? "rain shown" : "rain hidden");
        return {};
    });
    add("void Game::EnableUpdateMissionOnPause(bool)", [this](HostCall& call) -> Value {
        touch_level(world);
        world.level.update_on_pause = call.boolean(0);
        note(world, std::string("mission updates on pause ") + (call.boolean(0) ? "on" : "off"));
        return {};
    });
    // Simulated time in milliseconds. The original's is a wall clock that advances about 16 ms at
    // a time (inventory section 8, first probe run); simulated time keeps runs repeatable. Mission
    // 01 spaces its hints by it.
    add("int System::GetTickCount()", [this](HostCall&) -> Value { return static_cast<std::int32_t>(world.now_ms); });

    // Presentation: music, sound, spoken comments, help texts, the HUD's blinking and the liquids
    // mission 20 shows and hides, which stay drawn (chosen). A headless world has none of them, so
    // each is traced as called and changes nothing. Area lights are objects the original makes along
    // a trigger's outline, 400 units apart, which mission 01 finds by name to show and hide; none is
    // made here.
    for (const char* signature : {"void Game::CreateAreaLightsAroundTrigger(const char*, const char*, float)", "void Game::ShowHelpTextWindow(const char*)",
                                  "void Game::ShowHelpTextWindow(const char*, int)", "void Game::CloseHelpTextWindow()", "void Game::SetDefaultMessageGroup(const char*)", "void Game::ActivateLiquid(const char*)", "void Game::DeactivateLiquid(const char*)",
                                  "void Game::StopAmbientSound(const char*)", "void Game::SetAmbientSoundVolumeByName(const char*, float)",
                                  "void Audio::PlaySoundtrack(const char*)", "void Audio::SetMusicLevel(float)", "int Audio::PlaySample(const char*)",
                                  "void System::SetEnv(const char*, int)", "void ScriptInterface::ShowVehicleBrowser()", "void ScriptInterface::BlinkActionButton(int)", "void ScriptInterface::BlinkActionButton(const char*)",
                                  "void ScriptInterface::BlinkEquipmentButton(int)", "void ScriptInterface::BlinkEquipmentButton(const char*)",
                                  "void ScriptInterface::BlinkNavigatorAmbulanceButton(bool)", "void ScriptInterface::BlinkNavigatorFireDepartmentButton(bool)",
                                  "void ScriptInterface::BlinkSendVehicleTargetButton(bool)", "void ScriptInterface::BlinkCrewButton(const char*, bool)",
                                  "void ScriptInterface::BlinkAmbulanceVehicle(const char*, bool)", "void ScriptInterface::BlinkFireDepartmentVehicle(const char*, bool)"}) {
        // Each call is also kept for the sound player (presented()). One declared to return int
        // returns the next sound number from 1, as Audio::PlaySample3D does: how the original
        // numbers its sounds is not known (probe 44).
        const std::string_view whole = signature;
        const std::size_t start = whole.find(' ') + 1;
        const std::string name(whole.substr(start, whole.find('(') - start));
        const bool numbered = whole.starts_with("int ");
        add(signature, [this, name, numbered](HostCall& call) -> Value {
            Presented& made = keep(name, call);
            std::string shown;
            for (const Value& argument : call.arguments) {
                if (!shown.empty()) shown += ", ";
                const std::string value = describe(argument);
                shown += value.substr(std::min<std::size_t>(3, value.size()));
            }
            note(world, "present " + name + "(" + shown + ")");
            if (numbered) return made.result = ++sounds;
            return {};
        });
    }
    // What the HUD shows, as the player's window tells it (set_hud).
    add("bool ScriptInterface::IsCurrentCommand(const char*)", [this](HostCall& call) -> Value { return !hud.command.empty() && lower(call.text(0)) == lower(hud.command); });
    for (const char* signature : {"bool ScriptInterface::IsFireDepartmentVehicleSelected(const char*)", "bool ScriptInterface::IsAmbulanceVehicleSelected(const char*)"}) {
        add(signature, [this](HostCall& call) -> Value { return !hud.unit.empty() && lower(call.text(0)) == lower(hud.unit); });
    }
    add("bool ScriptInterface::IsEquipmentMenuOpen()", [this](HostCall&) -> Value { return hud.equipment; });
    add("bool ScriptInterface::IsFireDepartmentWindowOpen()", [this](HostCall&) -> Value { return hud.fire_department; });
    add("bool ScriptInterface::IsAmbulanceWindowOpen()", [this](HostCall&) -> Value { return hud.ambulance; });
    add("bool ScriptInterface::IsObjectivesWindowOpen()", [this](HostCall&) -> Value { return hud.objectives; });
    add("bool ScriptInterface::GetOrderTargetMode()", [this](HostCall&) -> Value { return hud.aiming; });
    add("int ScriptInterface::GetNumVehicleCrewMembersAdded()", [this](HostCall&) -> Value { return hud.crew; });
    // A question to the player, open until answered (answer_notice).
    add("void ScriptInterface::ShowNotice(const char*)", [this](HostCall& call) -> Value {
        notice = call.text(0);
        agreed = false;
        note(world, "asks the player " + game_text(notice));
        return {};
    });
    add("bool ScriptInterface::NoticeIsHidden()", [this](HostCall&) -> Value { return notice.empty(); });
    add("bool ScriptInterface::DidUserHitOK()", [this](HostCall&) -> Value { return agreed; });
    register_mission_host();
}

void Session::State::register_mission_host() {
    // The name of an actor of any kind: a virtual object, path or trigger by the map's name, an
    // object by its own.
    const auto actor_name = [this](const Handle& handle) -> std::string {
        if (handle.type == virtual_object) return world.navigation->areas.at(handle.index).name;
        if (handle.type == path_actor || handle.type == path_class) return world.navigation->paths.at(handle.index).name;
        if (handle.type == trigger_actor) return world.triggers.at(handle.index).name;
        return world.registry.get<Identity>(object_at(handle, "the actor")).name;
    };
    // Names compare without case, as everywhere in this world.
    add("bool Actor::HasName(const char*)", [this, actor_name](HostCall& call) -> Value {
        return lower(actor_name(std::get<script::Object>(call.self).handle)) == lower(call.text(0));
    });
    add("bool Actor::HasNamePrefix(const char*)", [this, actor_name](HostCall& call) -> Value {
        return lower(actor_name(std::get<script::Object>(call.self).handle)).starts_with(lower(call.text(0)));
    });
    add("bool Game::HasNamePrefix(const char*, const char*)", [](HostCall& call) -> Value { return lower(call.text(0)).starts_with(lower(call.text(1))); });
    for (const char* signature : {"const char* Actor::GetName()", "const char* Path::GetName()"}) {
        add(signature, [actor_name](HostCall& call) -> Value { return script::text(actor_name(std::get<script::Object>(call.self).handle)); });
    }
    // A path from an actor a list of paths gave, as mission 6 keeps its terrorists' paths.
    add("Path(Actor*)", [this](HostCall& call) -> Value {
        const Handle handle = call.handle(0);
        if (handle.type == 0) return script::Object{path_class, {}};
        if (handle.type != path_actor && handle.type != path_class) throw HostError("the actor is not a path");
        return script::Object{path_class, Handle{path_class, handle.index, part_generation()}};
    });

    // Every actor of the types an ACTOR_ value gives, as missions 6, 8, 11 and 15 list the map's
    // paths with ACTOR_PATH (listed states the order).
    add("ActorList Game::GetActors(int)", [this](HostCall& call) -> Value {
        const std::int32_t types = call.integer(0);
        if (types <= 0) throw HostError("actor type " + std::to_string(types) + " is no ACTOR_* value");
        return actor_list_of("", types);
    });
    // The objects of a TYPE_ value, as mission 3 and d03 pass TYPE_PERSON. An ACTOR_ value is no
    // type and finds none: ACTOR_PERSON, which d02 passes, gave the original no objects.
    add("GameObjectList Game::GetGameObjects(int)", [this](HostCall& call) -> Value {
        const std::int32_t type = call.integer(0);
        return objects_where([type](const Identity& identity) { return type != 0 && object_types[static_cast<std::size_t>(identity.kind)].second == type; });
    });

    // OF_ flags a script sets and clears, the same bits as the map's, which the world reads
    // (OF_BLOCKED keeps a person from being lifted).
    for (const bool setting : {true, false}) {
        add(setting ? "void GameObject::SetFlag(int)" : "void GameObject::ClearFlag(int)", [this, setting](HostCall& call) -> Value {
            const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
            const auto& [name, bit] = flag_of(call.integer(0));
            touch(world, entity);
            Flags& flags = world.registry.get_or_emplace<Flags>(entity);
            flags.bits = setting ? flags.bits | bit : flags.bits & ~bit;
            note(world, label(world, entity) + (setting ? " flag " : " flag cleared ") + std::string(name));
            return {};
        });
    }

    add("void Person::SetEnteredHouseID(int)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        touch(world, entity);
        const std::int32_t id = call.integer(0);
        const bool exists = std::ranges::any_of(world.spawned, [&](Entity house) {
            const Identity& identity = world.registry.get<Identity>(house);
            return identity.map_id == id && (identity.kind == Kind::house || identity.kind == Kind::open_house);
        });
        world.registry.get<Traits>(entity).house = exists ? id : -1;
        note(world, label(world, entity) + (exists ? " in house #" + std::to_string(id) : " in no house: none has the ID " + std::to_string(id)));
        return {};
    });

    // The time of day (Level's day clock), and the time since the map loaded, which mission 14
    // times its cutscene by: simulated time in seconds (chosen without evidence, probe 46).
    const auto day_now = [this] {
        const Level& level = world.level;
        return std::fmod(level.day_s + static_cast<double>(world.now_ms - level.day_set_ms) / 1000 * level.time_speed, 86400.0);
    };
    add("void Game::GetTime(int&, int&, int&)", [day_now](HostCall& call) -> Value {
        const auto seconds = static_cast<std::int32_t>(day_now());
        call.store(0, seconds / 3600);
        call.store(1, seconds / 60 % 60);
        call.store(2, seconds % 60);
        return {};
    });
    add("float Game::GetTime()", [this](HostCall&) -> Value { return static_cast<float>(static_cast<double>(world.now_ms) / 1000); });
    add("void Game::SetTimeSpeed(int)", [this, day_now](HostCall& call) -> Value {
        const std::int32_t speed = call.integer(0);
        if (speed < 0) throw HostError("a time speed of " + std::to_string(speed));
        touch_level(world);
        world.level.day_s = day_now();
        world.level.day_set_ms = world.now_ms;
        world.level.time_speed = static_cast<float>(speed);
        note(world, "time speed " + std::to_string(speed));
        return {};
    });

    // Fog, storm, snow and flashes, kept for scripts to read back as the rain is.
    constexpr const char* weathers[]{"Fog", "Storm", "Snow", "Flash"};
    for (std::size_t i = 0; i < std::size(weathers); ++i) {
        const std::string name = weathers[i];
        add("float Weather::Get" + name + "Intensity()", [this, i](HostCall&) -> Value { return world.level.weather[i]; });
        add("void Weather::Set" + name + "Intensity(float)", [this, i, name](HostCall& call) -> Value {
            const double value = call.real(0);
            if (!std::isfinite(value)) throw HostError("a " + lower(name) + " intensity of " + number(value));
            touch_level(world);
            world.level.weather[i] = static_cast<float>(value);
            note(world, lower(name) + " intensity " + number(value));
            return {};
        });
        add("void Weather::Set" + name + "Visible(bool)", [this, i, name](HostCall& call) -> Value {
            touch_level(world);
            world.level.weather_hidden[i] = !call.boolean(0);
            note(world, lower(name) + (call.boolean(0) ? " shown" : " hidden"));
            return {};
        });
    }

    // Messages to the original's log. System::Error is traced and the script goes on: whether the
    // original stops the callback or shows a message is not established (probe 46).
    add("void System::Log(const char*, ...)", [this](HostCall& call) -> Value {
        note(world, "log '" + call.format(0) + "'");
        return {};
    });
    add("void System::Print(const char*, ...)", [this](HostCall& call) -> Value {
        note(world, "print '" + call.format(0) + "'");
        return {};
    });
    add("void System::Error(const char*, ...)", [this](HostCall& call) -> Value {
        note(world, "script error '" + call.format(0) + "'");
        return {};
    });

    // Presentation, as mission 01's: particles, lights, sounds, the countdown's colour, a shader,
    // the group a person's messages come from. Each is
    // traced with the object it is called on and changes nothing.
    const auto shown = [this](const Value& value) -> std::string {
        // The only records these take are Vectors.
        if (std::holds_alternative<script::Record>(value)) return text(point_of(value));
        const std::string described = describe(value);
        return described.substr(std::min<std::size_t>(3, described.size()));
    };
    const auto present = [this, shown](const char* signature) {
        const std::string_view whole = signature;
        const std::size_t space = whole.find(' ');
        const std::string name(whole.substr(space + 1, whole.find('(') - space - 1));
        return [this, shown, name](HostCall& call) {
            std::string line = "present ";
            if (const auto* object = std::get_if<script::Object>(&call.self)) line += label(world, object_at(object->handle, "the object")) + " ";
            line += name + "(";
            for (std::size_t i = 0; i < call.arguments.size(); ++i) line += (i ? ", " : "") + shown(call.arguments[i]);
            note(world, line + ")");
        };
    };
    for (const char* signature : {"void GameObject::SetParticleEffectStrength(float)", "void GameObject::EnableHeadLights(bool)",
                                  "void Mission::SetCountDownColor(float, float, float)", "void Weather::SetFogColor(float, float, float)",
                                  "void GameObject::SetEffect(const char*, const char*)", "void Person::SetMessageGroup(const char*)"}) {
        add(signature, [present = present(signature)](HostCall& call) -> Value {
            present(call);
            return {};
        });
    }
    // Sounds by the number PlaySample3D gave them, kept for the sound player as well. A sound
    // attached to an object follows it; LA Mod's sirens and station alarms are loops attached to
    // a car or a dummy.
    for (const char* signature : {"void Audio::StopSample(int)", "void Audio::SetVolume(int, float)", "void Audio::UpdatePos(int, Vector)", "void Audio::UpdatePos(int, Vector, bool)",
                                  "void GameObject::AttachSound(int)", "void GameObject::UnattachSound(int)"}) {
        const std::string_view whole = signature;
        const std::string name(whole.substr(5, whole.find('(') - 5));
        add(signature, [this, name, present = present(signature)](HostCall& call) -> Value {
            keep(name, call);
            present(call);
            return {};
        });
    }
    // A sound started is given the next number from 1, which scripts stop and move it by (probe
    // 44). Without the bool it plays once, as the player reads a missing bool.
    for (const char* signature : {"int Audio::PlaySample3D(const char*, Vector)", "int Audio::PlaySample3D(const char*, Vector, bool)"}) {
        add(signature, [this, present = present(signature)](HostCall& call) -> Value {
            Presented& made = keep("Audio::PlaySample3D", call);
            present(call);
            return made.result = ++sounds;
        });
    }
    // A helicopter's rotor sound, which mission 3 sets the volume of: no sound plays, so none.
    add("int Vehicle::GetHeliSound()", [present = present("int Vehicle::GetHeliSound()")](HostCall& call) -> Value {
        present(call);
        return std::int32_t{0};
    });
    // The supervisor speaks each comment, a video, after those before it.
    add("void Mission::PlayComment(const char*)", [this, present = present("void Mission::PlayComment(const char*)")](HostCall& call) -> Value {
        keep("Mission::PlayComment", call);
        present(call);
        comments_end_ms = std::max(comments_end_ms, world.now_ms) + comment_ms(call.text(0));
        return {};
    });
    add("bool Mission::IsCommentPlaying()", [this](HostCall&) -> Value { return world.now_ms < comments_end_ms; });
    for (const char* signature : {"void Audio::PlaySoundtrack(const char*, float)", "void ScriptInterface::EnableTutorialMode()",
                                  "void ScriptInterface::DisableTutorialMode()", "void ScriptInterface::CloseTutorialInstruction()",
                                  "void ScriptInterface::ShowTutorialMessage(const char*, const char*)", "void ScriptInterface::ShowInvisibleTutorialOverlay()",
                                  "void ScriptInterface::HideTutorialOverlay()", "void ScriptInterface::BlinkNavigatorObjectivesButton(bool)",
                                  "void ScriptInterface::BlinkSendVehicleButton(bool)", "void ScriptInterface::CloseAllVehicleBrowsers()",
                                  "void ScriptInterface::EnableNavigatorAmbulanceButton(bool)", "void ScriptInterface::EnableNavigatorFireDepartmentButton(bool)",
                                  "void ScriptInterface::EnableOpenCloseBaseWindow()", "void ScriptInterface::HideActionBar()", "void ScriptInterface::ShowActionBar()",
                                  "void ScriptInterface::OpenActionBar()", "void ScriptInterface::HideInterface()", "void ScriptInterface::ResumeFromHideInterface()",
                                  "void ScriptInterface::HideMouseCursor(bool)", "void ScriptInterface::HideNavigator()", "void ScriptInterface::ShowNavigator()",
                                  "void ScriptInterface::OpenNavigator()", "void ScriptInterface::LockObjectivesWindow()", "void ScriptInterface::UnlockObjectivesWindow()",
                                  "void ScriptInterface::OpenInfoBar()", "void ScriptInterface::ShowInfoBar()", "void ScriptInterface::SetBaseWindowKeepOpen(bool)",
                                  "void ScriptInterface::SetEnableActionButtonsBlinking(bool)", "void ScriptInterface::SetMessageTickerSpeed(float)",
                                  "void ScriptInterface::SetShowVehiclePageAfterOrder(bool)", "void ScriptInterface::SetVehicleBrowserAutohide(bool)",
                                  "void ScriptInterface::UnlockExit()"}) {
        const std::string_view whole = signature;
        const std::string name(whole.substr(5, whole.find('(') - 5));
        add(signature, [this, name, present = present(signature)](HostCall& call) -> Value {
            keep(name, call);
            present(call);
            return {};
        });
    }
    // An instruction in a window, which a voice reads out: the number of its sound. The one before,
    // whose sound the tutorial passes, falls silent (chosen without evidence).
    add("int ScriptInterface::ShowTutorialInstruction(const char*, int, float, float)",
        [this, present = present("int ScriptInterface::ShowTutorialInstruction(const char*, int, float, float)")](HostCall& call) -> Value {
            Presented& made = keep("ScriptInterface::ShowTutorialInstruction", call);
            present(call);
            return made.result = ++sounds;
        });
    add("void ScriptInterface::SetRadarTexture(const char*)", [this, present = present("void ScriptInterface::SetRadarTexture(const char*)")](HostCall& call) -> Value {
        present(call);
        touch_level(world);
        world.level.minimap = call.text(0);
        return {};
    });
    // How far a doctor looks for someone to treat by itself (idle_doctors); 0 keeps it from it.
    add("void Person::SetAutoHealDistance(float)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        const double reach = call.real(0);
        if (!world.registry.all_of<Traits>(entity)) throw HostError(label(world, entity) + " is not a person");
        if (!(reach >= 0 && reach <= 1e6)) throw HostError("a distance of " + number(reach));
        touch(world, entity);
        world.registry.get<Traits>(entity).heal_reach = static_cast<float>(reach);
        note(world, label(world, entity) + " looks for injured persons within " + number(reach));
        return {};
    });
    // What Data's Use works, such as a switch. The time it takes unless the mission sets it is
    // chosen.
    add("bool Game::ExistsObjectWithFlagSet(int)", [this](HostCall& call) -> Value {
        const std::uint32_t bit = flag_of(call.integer(0)).second;
        return std::ranges::any_of(world.registry.view<Flags>().each(), [&](const auto& each) { return (std::get<1>(each).bits & bit) != 0; });
    });
    add("void GameObject::PushActionUse(int, Actor*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        const Entity target = placed_at(call.handle(1), "the target");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::press, .remaining_ms = 5000, .object = target, .object_label = label(world, target)});
        return {};
    });
    // Where the click of the command being issued fell; on an object, where it stands (chosen).
    add("Vector Game::GetCommandPos()", [this](HostCall& call) -> Value {
        if (!click) throw HostError("no command is being issued");
        return make_vector(call, *click);
    });
    // Throwing what one holds, as far as 500 units: farther, GetThrowPosition moves the point it is
    // given to where to throw from and answers yes. What a flash grenade does to those near it is
    // not built.
    add("bool Person::GetThrowPosition(Vector&)", [this](HostCall& call) -> Value {
        constexpr double reach = 500;
        const auto* pointer = std::get_if<script::Pointer>(&call.arguments[0]);
        const std::shared_ptr<script::Store> store = pointer && !pointer->null ? pointer->store.lock() : nullptr;
        if (!store) throw HostError("the point to throw at is null");
        const Vec3 at = point_of(store->slots[pointer->index]);
        const Vec3 from = world.registry.get<Position>(placed_at(std::get<script::Object>(call.self).handle, "the person")).value;
        const double x = static_cast<double>(from[0]) - at[0], y = static_cast<double>(from[1]) - at[1];
        const double away = std::hypot(x, y);
        if (away <= reach) return false;
        const auto to_x = static_cast<float>(at[0] + x * (reach / away)), to_y = static_cast<float>(at[1] + y * (reach / away));
        call.store(0, make_vector(call, {to_x, to_y, ground(to_x, to_y)}));
        return true;
    });
    add("void GameObject::PushActionThrow(int, Vector)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        push(world, entity, insertion(call.integer(0)),
             Action{.type = Action::Type::throw_tool, .target = point_of(call.arguments[1]), .remaining_ms = animation_ms(entity, "throwgrenade01")});
        return {};
    });
    add("float GameObject::GetBoundingRadiusDistXYToObject(Actor*)", [this](HostCall& call) -> Value {
        const Vec3 from = world.registry.get<Position>(placed_at(std::get<script::Object>(call.self).handle, "the object")).value;
        const Vec3 to = world.registry.get<Position>(placed_at(call.handle(0), "the other object")).value;
        return static_cast<float>(std::hypot(static_cast<double>(to[0]) - from[0], static_cast<double>(to[1]) - from[1]));
    });
    add("const char* GameObject::GetPrototypeName()", [this](HostCall& call) -> Value { return script::text(world.registry.get<Identity>(self(call)).prototype); });
    // A video a texture shows from then on, over and over or once.
    add("void Audio::PlayTextureVideo(const char*, const char*, bool)",
        [this, present = present("void Audio::PlayTextureVideo(const char*, const char*, bool)")](HostCall& call) -> Value {
            keep("Audio::PlayTextureVideo", call);
            present(call);
            return {};
        });
    // The crane that lifts a wreck in the tutorial's background and puts it down again, and the
    // aeroplane that unloads an ambulance there, are not built. A click reaches what lies behind an
    // object whatever its trace accuracy, and a person finds nothing to do by itself but a doctor
    // (idle_doctors).
    for (const char* signature : {"void GameObject::PushActionLiftWithCrane(int, Actor*)", "void GameObject::PushActionDropWithCrane(int, Vector)",
                                  "void GameObject::PushActionUnloadTransEvac(int)",
                                  "void GameObject::SetTraceAccuracy_NoCollision()", "void GameObject::SetTraceAccuracy_Polygons()",
                                  "void GameObject::EnableAutoTarget(bool)", "void Game::ActivateSceneLens(bool)"}) {
        add(signature, [present = present(signature)](HostCall& call) -> Value {
            present(call);
            return {};
        });
    }
    // Only persons keep it: other objects go on as their models were placed.
    add("void GameObject::SetAnimation(const char*)", [this, present = present("void GameObject::SetAnimation(const char*)")](HostCall& call) -> Value {
        present(call);
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        if (kind(entity) == Kind::person) set_animation(world, entity, call.text(0));
        return {};
    });
    // The HUD has no message ticker, and no installed script shows a tutorial message.
    for (const char* signature : {"bool ScriptInterface::IsMessageTickerOpen()", "bool ScriptInterface::IsTutorialMessageOpen()"}) {
        add(signature, [](HostCall&) -> Value { return false; });
    }

    // Vehicles of a name, compared without case, in spawn order, as mission 3 finds its cars.
    add("VehicleList(const char*)", [this](HostCall& call) -> Value {
        const std::string name = lower(call.text(0));
        std::vector<Entity> found;
        for (const Entity entity : world.spawned) {
            if (kind(entity) == Kind::vehicle && lower(world.registry.get<Identity>(entity).name) == name) found.push_back(entity);
        }
        const Value list = object_list_of(found);
        return script::Object{vehicle_list, Handle{vehicle_list, std::get<script::Object>(list).handle.index, part_generation()}};
    });

    // A person, vehicle or object set following a path of the map, as the map's own followers do
    // (World's PathFollow), or taken off its path with NULL. Missions 13, 14 and 17 set drowning
    // persons and boats on their paths, and mission 17 its ice floes, which are objects. A number
    // is the speed, in the path's units, and a false after it sends the object along the path in
    // reverse, both as in the third probe run. An empty name takes it off its path too (chosen).
    const auto set_path = [this](HostCall& call, std::optional<std::uint32_t> path) {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        if (kind(entity) == Kind::house || kind(entity) == Kind::open_house) throw HostError(label(world, entity) + " cannot follow a path");
        const double speed = call.arguments.size() > 1 ? call.real(1) : 0;
        if (!(speed >= 0 && speed <= 1e4)) throw HostError("a speed of " + number(speed));
        touch(world, entity);
        if (!path) {
            world.registry.remove<PathFollow>(entity);
            note(world, label(world, entity) + " leaves its path");
            return;
        }
        const std::optional<bool> reversed = call.arguments.size() > 2 ? std::optional(!call.boolean(2)) : std::nullopt;
        PathFollow following = join_path(*world.navigation, *path, kind(entity) == Kind::vehicle, world.registry.get<Position>(entity).value, reversed);
        following.speed = static_cast<float>(speed);
        world.registry.emplace_or_replace<PathFollow>(entity, following);
        note(world, label(world, entity) + " follows '" + world.navigation->paths[*path].name + "'" + (speed > 0 ? " at speed " + number(speed) : "") + (reversed && *reversed ? " in reverse" : ""));
    };
    for (const char* signature : {"void GameObject::SetObjectPath(const char*)", "void GameObject::SetObjectPath(const char*, float)", "void GameObject::SetObjectPath(const char*, float, bool)"}) {
        add(signature, [this, set_path](HostCall& call) -> Value {
            const auto* name = std::get_if<script::String>(&call.arguments[0]);
            if (!name || !name->chars || call.text(0).empty()) {
                set_path(call, std::nullopt);
                return {};
            }
            const std::vector<std::uint32_t> paths = paths_named(lower(call.text(0)));
            if (paths.empty()) throw HostError("no path is named '" + std::string(call.text(0)) + "'");
            set_path(call, paths[0]);
            return {};
        });
    }
    // The speed it follows its path at from here on, in the path's units; what a second argument
    // says is not known. Off a path there is none. In the third probe run the car took up the
    // new speed the tick after.
    for (const char* signature : {"void GameObject::SetCurrentPathSpeed(float)", "void GameObject::SetCurrentPathSpeed(float, bool)", "void GameObject::SetCurrentPathSpeed(float, float)"}) {
        add(signature, [this](HostCall& call) -> Value {
            const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
            const double speed = call.real(0);
            if (!(speed >= 0) || speed > 1e4) throw HostError("a path speed of " + number(speed));
            if (!world.registry.all_of<PathFollow>(entity)) {
                note(world, "path speed of " + label(world, entity) + " not set: it follows no path");
                return {};
            }
            touch(world, entity);
            changed(world);
            world.registry.get<PathFollow>(entity).speed = static_cast<float>(speed);
            note(world, label(world, entity) + " follows its path at speed " + number(speed));
            return {};
        });
    }
    add("float GameObject::GetCurrentPathSpeed()", [this](HostCall& call) -> Value {
        const PathFollow* following = world.registry.try_get<PathFollow>(self(call));
        if (!following) return 0.0f;
        return following->speed > 0 ? following->speed : world.navigation->paths[following->path].speed;
    });
    // With a Path a script holds, as with its name.
    add("void GameObject::RemoveObjectPath()", [set_path](HostCall& call) -> Value {
        set_path(call, std::nullopt);
        return {};
    });
    add("void GameObject::SetObjectPath(Path*)", [set_path](HostCall& call) -> Value {
        const Handle path = call.handle(0);
        set_path(call, path.type == 0 ? std::nullopt : std::optional(path.index));
        return {};
    });

    // A command disabled is kept as the object's and IsCommandEnabled answers so. The player's
    // orders are not checked against it.
    add("void GameObject::EnableCommand(const char*, bool)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        const std::string name = lower(call.text(0));
        touch(world, entity);
        std::vector<std::string>& disabled = world.registry.get_or_emplace<Commands>(entity).disabled;
        std::erase(disabled, name);
        if (!call.boolean(1)) disabled.push_back(name);
        note(world, label(world, entity) + (call.boolean(1) ? " command enabled '" : " command disabled '") + name + "'");
        return {};
    });

    // Open houses of a name, compared without case, in spawn order.
    open_house_list = host.add_class("OpenHouseList");
    add("OpenHouseList(const char*)", [this](HostCall& call) -> Value {
        const std::string name = lower(call.text(0));
        std::vector<Entity> found;
        for (const Entity entity : world.spawned) {
            if (kind(entity) == Kind::open_house && lower(world.registry.get<Identity>(entity).name) == name) found.push_back(entity);
        }
        const Value list = object_list_of(found);
        return script::Object{open_house_list, Handle{open_house_list, std::get<script::Object>(list).handle.index, part_generation()}};
    });
    const auto houses_in = [this](const HostCall& call) -> const std::vector<Handle>& {
        static const std::vector<Handle> none;
        const Handle handle = std::get<script::Object>(call.self).handle;
        return handle.type == 0 ? none : object_lists.at(handle.index);
    };
    add("int OpenHouseList::GetNumOpenHouses()", [houses_in](HostCall& call) -> Value { return static_cast<std::int32_t>(houses_in(call).size()); });
    add("OpenHouse* OpenHouseList::GetOpenHouse(int)", [this, houses_in](HostCall& call) -> Value {
        const std::vector<Handle>& houses = houses_in(call);
        const std::int32_t i = call.integer(0);
        if (i < 0 || static_cast<std::size_t>(i) >= houses.size()) throw HostError("open house " + std::to_string(i) + " of a list of " + std::to_string(houses.size()));
        return script::Object{open_house, houses[static_cast<std::size_t>(i)]};
    });
    // An open house's doors are the children under its prototype's Doors element, each with an ID
    // the prototype gives it. GetChildID(i) is the ID of the i-th of them: d03 opens and closes
    // GetChildID(1) of its tent, whose prototype lists two doors and before them twelve beds, a
    // ceiling and walls (chosen without evidence, probe 50). OpenDoor and CloseDoor take a door's
    // ID (set_door).
    const auto house_doors = [this](HostCall& call) -> std::pair<Entity, const std::vector<std::int32_t>*> {
        const Entity house = placed_at(std::get<script::Object>(call.self).handle, "the open house");
        if (kind(house) != Kind::open_house) throw HostError(label(world, house) + " is not an open house");
        return {house, &prototype_of(world.registry.get<Identity>(house).prototype).door_ids};
    };
    add("int OpenHouse::GetChildID(int)", [this, house_doors](HostCall& call) -> Value {
        const auto [house, doors] = house_doors(call);
        const std::int32_t i = call.integer(0);
        if (i < 0 || static_cast<std::size_t>(i) >= doors->size()) throw HostError("door " + std::to_string(i) + " of " + label(world, house) + ", which has " + std::to_string(doors->size()));
        return (*doors)[static_cast<std::size_t>(i)];
    });
    // Whether a door collides, as mission 18 lets its plane's entrance stop no one. The walkable
    // ground leaves open houses' doors out, so no door collides here and the call is traced
    // (set_door).
    add("void OpenHouse::SetDoorCollision(int, bool)", [this, house_doors](HostCall& call) -> Value {
        const auto [house, doors] = house_doors(call);
        const std::int32_t door = call.integer(0);
        if (!std::ranges::contains(*doors, door)) throw HostError(std::to_string(door) + " is no door of " + label(world, house));
        note(world, "door " + std::to_string(door) + " of " + label(world, house) + " collision " + (call.boolean(1) ? "on" : "off") + ": no door collides here");
        return {};
    });
    // The entrance is the door whose Door element in the prototype has Entrance 1, 0 when none
    // has, as the entering commands test it. Of bank_k's two the first is taken (chosen without
    // evidence, probe 53).
    add("int OpenHouse::GetEntranceDoorID()", [this, house_doors](HostCall& call) -> Value {
        const Entity house = house_doors(call).first;
        return prototype_of(world.registry.get<Identity>(house).prototype).entrance_door;
    });
    for (const bool open : {true, false}) {
        add(open ? "void OpenHouse::OpenDoor(int)" : "void OpenHouse::CloseDoor(int)", [this, house_doors, open](HostCall& call) -> Value {
            const auto [house, doors] = house_doors(call);
            const std::int32_t door = call.integer(0);
            if (!std::ranges::contains(*doors, door)) throw HostError(std::to_string(door) + " is no door of " + label(world, house));
            set_door(world, house, door, open);
            return {};
        });
    }
    // Whether an open house's entrance stands open, by a script's OpenDoor: then no one needs
    // EnterHouse to go in. No house is locked: where the map says so is not known.
    add("bool OpenHouse::IsOpen()", [this, house_doors](HostCall& call) -> Value {
        const Entity house = house_doors(call).first;
        return door_open(world, house, prototype_of(world.registry.get<Identity>(house).prototype).entrance_door);
    });
    add("bool OpenHouse::IsLocked()", [house_doors](HostCall& call) -> Value {
        house_doors(call);
        return false;
    });
    add("bool OpenHouse::HasGroundEntrance()", [this, house_doors](HostCall& call) -> Value {
        return prototype_of(world.registry.get<Identity>(house_doors(call).first).prototype).entrance_door != 0;
    });
    // Before an open house's entrance or behind it: out from the side of the model the door is
    // nearest, and as far as a person stands from a vehicle's door unless a distance is given
    // (both chosen without evidence).
    const auto entrance = [this](Entity house, bool front, double away) -> Vec3 {
        const Identity& identity = world.registry.get<Identity>(house);
        Prototype& read = prototype_of(identity.prototype);
        const std::optional<content::RouterBox> box = box_of(read);
        if (read.entrance_door == 0 || !box) throw HostError(label(world, house) + " has no entrance");
        std::array<double, 2> out{};
        double nearest = std::numeric_limits<double>::infinity();
        for (std::size_t axis = 0; axis < 2; ++axis) {
            const double from = static_cast<double>(read.entrance[axis]) - box->centre[axis], left = box->half[axis] - std::abs(from);
            if (left >= nearest) continue;
            nearest = left;
            out = {};
            out[axis] = from < 0 ? -1 : 1;
        }
        const double over = front ? away : -away;
        const double out_x = out[0] * over, out_y = out[1] * over;
        const double x = read.entrance[0] + out_x, y = read.entrance[1] + out_y;
        const auto turned = world.placed_facings.find(identity.map_id);
        const Facing facing = turned == world.placed_facings.end() ? Facing{1, 0} : turned->second;
        const double x_x = facing[0] * x, x_y = facing[1] * y, y_x = facing[1] * x, y_y = facing[0] * y;
        const Vec3 at = world.registry.get<Position>(house).value;
        const auto map_x = static_cast<float>(at[0] + (x_x - x_y)), map_y = static_cast<float>(at[1] + (y_x + y_y));
        return {map_x, map_y, ground(map_x, map_y)};
    };
    add("Vector OpenHouse::GetEntrancePosition(bool)", [this, house_doors, entrance](HostCall& call) -> Value {
        return make_vector(call, entrance(house_doors(call).first, call.boolean(0), world.door_clearance));
    });
    add("Vector OpenHouse::GetEntrancePosition(bool, float)", [this, house_doors, entrance](HostCall& call) -> Value {
        return make_vector(call, entrance(house_doors(call).first, call.boolean(0), call.real(1)));
    });
    // Through the entrance, from before it or behind it.
    for (const bool in : {true, false}) {
        add(in ? "void GameObject::PushActionEnterHouse(int, Actor*)" : "void GameObject::PushActionLeaveHouse(int, Actor*)", [this, entrance, in](HostCall& call) -> Value {
            const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
            const Entity house = placed_at(call.handle(1), "the house");
            if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
            if (kind(house) != Kind::open_house) throw HostError(label(world, house) + " is not an open house");
            push(world, entity, insertion(call.integer(0)),
                 Action{.type = in ? Action::Type::enter_house : Action::Type::leave_house, .target = entrance(house, !in, world.door_clearance), .object = house, .object_label = label(world, house)});
            return {};
        });
    }
    // The time a scout looks into a house is chosen.
    add("void GameObject::PushActionScoutHouse(int, Actor*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        const Entity house = placed_at(call.handle(1), "the house");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        if (kind(house) != Kind::open_house) throw HostError(label(world, house) + " is not an open house");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::scout, .remaining_ms = 5000, .object = house, .object_label = label(world, house)});
        return {};
    });
    add("bool OpenHouse::IsCeilingOpen()", [this, house_doors](HostCall& call) -> Value { return ceiling_open(world, house_doors(call).first); });
    // What the second and third arguments say is not known.
    add("void OpenHouse::ShowCeiling(bool, bool, bool)", [this, house_doors](HostCall& call) -> Value {
        show_ceiling(world, house_doors(call).first, call.boolean(0));
        return {};
    });

    // The persons in an open house, squad members or not (squad_now), in spawn order: those who
    // entered it and those a script put in it by its ID (SetEnteredHouseID), as GetEnteredHouseID
    // answers. The persons the map places inside one are not in it (chosen without evidence,
    // probe 53).
    const auto occupants = [this](HostCall& call, bool squad) {
        const Entity house = placed_at(std::get<script::Object>(call.self).handle, "the open house");
        if (kind(house) != Kind::open_house) throw HostError(label(world, house) + " is not an open house");
        const auto id = static_cast<std::int32_t>(world.registry.get<Identity>(house).map_id);
        std::vector<Entity> found;
        for (const Entity entity : world.spawned) {
            const Traits* traits = world.registry.try_get<Traits>(entity);
            if (kind(entity) == Kind::person && traits && traits->house == id && squad_now(entity) == squad) found.push_back(entity);
        }
        return found;
    };
    for (const bool squad : {true, false}) {
        add(squad ? "PersonList OpenHouse::GetSquadPersonsInside()" : "PersonList OpenHouse::GetNonSquadPersonsInside()",
            [this, occupants, squad](HostCall& call) -> Value { return list_of(occupants(call, squad)); });
        add(squad ? "int OpenHouse::NumSquadPersonsInside()" : "int OpenHouse::NumNonSquadPersonsInside()",
            [occupants, squad](HostCall& call) -> Value { return static_cast<std::int32_t>(occupants(call, squad).size()); });
    }

    add("bool Path::IsValid()", [](HostCall& call) -> Value { return std::get<script::Object>(call.self).handle.type != 0; });
    // Mission 8 lists the map's virtual objects and paths this way, as GetActors(int) does.
    add("ActorList(int)", [this](HostCall& call) -> Value {
        const std::int32_t types = call.integer(0);
        if (types <= 0) throw HostError("actor type " + std::to_string(types) + " is no ACTOR_* value");
        return actor_list_of("", types);
    });
    // Mission 13 moves its cutscene's bridges onto the bridges they stand for. The other object's
    // position only; the facing stays.
    add("void GameObject::SetPosition(GameObject*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        const Entity other = placed_at(call.handle(0), "the other object");
        place(world, entity, world.registry.get<Position>(other).value);
        return {};
    });
    add("void GameObject::ClearActions()", [this](HostCall& call) -> Value {
        clear_actions(world, placed_at(std::get<script::Object>(call.self).handle, "the object"));
        return {};
    });
    // Whether a person or vehicle obeys the player. Kept for the capture: orders are not refused
    // for it, as what the original refuses is not established (probe 46).
    add("void GameObject::SetCommandable(bool)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        touch(world, entity);
        world.registry.get_or_emplace<Flags>(entity).uncommandable = !call.boolean(0);
        note(world, label(world, entity) + (call.boolean(0) ? " commandable" : " not commandable"));
        return {};
    });

    // Life and health as a script sets them, which neither kills nor injures at none, as in the
    // third probe run. A dead person is left (chosen without evidence, probe 46).
    for (const bool life : {true, false}) {
        add(life ? "void Person::SetLife(float)" : "void Person::SetHealth(float)", [this, life](HostCall& call) -> Value {
            const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
            Traits* traits = world.registry.try_get<Traits>(entity);
            if (!traits) throw HostError(label(world, entity) + " is not a person");
            const double value = call.real(0);
            if (!std::isfinite(value)) throw HostError("a person's " + std::string(life ? "life" : "health") + " of " + number(value));
            if (traits->dead) {
                note(world, label(world, entity) + " is dead; " + (life ? "SetLife" : "SetHealth") + " leaves it");
                return {};
            }
            touch(world, entity);
            (life ? traits->life : traits->health) = static_cast<float>(value);
            note(world, label(world, entity) + (life ? " life " : " health ") + number(value));
            return {};
        });
    }
    add("bool Person::IsEngineer()", [this](HostCall& call) -> Value { return person_types[static_cast<std::size_t>(person_type(self(call)))].second == "PT_ENGINEER"; });

    // What an injured person loses a second and what treatment gives it.
    const auto person = [this](const HostCall& call) {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (!world.registry.all_of<Traits>(entity)) throw HostError(label(world, entity) + " is not a person");
        return entity;
    };
    for (const bool drains : {true, false}) {
        add(drains ? "float Person::GetInjuredLifeDrain()" : "float Person::GetMedicalLifeGain()", [this, person, drains](HostCall& call) -> Value {
            const Traits& traits = world.registry.get<Traits>(person(call));
            return drains ? traits.drain : traits.gain;
        });
        add(drains ? "void Person::SetInjuredLifeDrain(float)" : "void Person::SetMedicalLifeGain(float)", [this, person, drains](HostCall& call) -> Value {
            const Entity entity = person(call);
            const double value = call.real(0);
            if (!std::isfinite(value)) throw HostError("a life " + std::string(drains ? "drain" : "gain") + " of " + number(value));
            touch(world, entity);
            changed(world);
            Traits& traits = world.registry.get<Traits>(entity);
            (drains ? traits.drain : traits.gain) = static_cast<float>(value);
            note(world, label(world, entity) + (drains ? " loses " : " gains ") + number(value) + " a second" + (drains ? " injured" : " treated"));
            return {};
        });
    }

    // A vehicle's smoke (Cabin::smoking), rising from none each time it starts. A smoking vehicle
    // reads as burning and without energy, as in the third probe run.
    add("void Vehicle::SetSmoking(bool)", [this](HostCall& call) -> Value {
        const Entity entity = vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
        touch(world, entity);
        Cabin& cabin = world.registry.get<Cabin>(entity);
        if (call.boolean(0) && !cabin.smoking) cabin.energy = cabin.smoke_level = 0;
        cabin.smoking = call.boolean(0);
        note(world, label(world, entity) + (call.boolean(0) ? " smoking" : " not smoking"));
        return {};
    });
    add("bool Vehicle::IsSmoking()", [this](HostCall& call) -> Value {
        return world.registry.get<Cabin>(vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle")).smoking;
    });
    add("void Vehicle::SetSmokeLevelDuration(float)", [this](HostCall& call) -> Value {
        const Entity entity = vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle");
        const double value = call.real(0);
        if (!std::isfinite(value) || value < 0) throw HostError("a smoke level duration of " + number(value));
        touch(world, entity);
        world.registry.get<Cabin>(entity).smoke_level_s = static_cast<float>(value);
        note(world, label(world, entity) + " smoke level duration " + number(value));
        return {};
    });
    add("float Vehicle::GetSmokeLevelDuration()", [this](HostCall& call) -> Value {
        return world.registry.get<Cabin>(vehicle_at(std::get<script::Object>(call.self).handle, "the vehicle")).smoke_level_s;
    });

    // The countdown missions 3 and d01 lose by: OnCountDownEnded is called when it has run out
    // (tick). Starting one replaces any running; one of 0 s never ends, as in the third probe run.
    add("void Mission::StartCountDown(float)", [this](HostCall& call) -> Value {
        const double seconds = call.real(0);
        if (!std::isfinite(seconds) || seconds < 0) throw HostError("a countdown of " + number(seconds) + " s");
        touch_level(world);
        const auto length = static_cast<std::int64_t>(std::llround(seconds * 1000));
        world.level.countdown_end_ms = length > 0 ? world.now_ms + length : -1;
        note(world, "countdown of " + number(seconds) + " s");
        return {};
    });

    // A game string's text, as d03 names its objective, in UTF-8 as the language file holds it.
    // As in the third probe run, a name no language file defines gives the name, and a text that
    // does not fit the buffer gives none.
    add("void Game::GetGameString(const char*, char*, int)", [this](HostCall& call) -> Value {
        const std::string name(call.text(0));
        if (call.integer(2) <= 0) throw HostError("a game string into " + std::to_string(call.integer(2)) + " characters");
        const std::string* text = strings.find(name);
        const std::string_view shown = text ? *text : name;
        call.write(1, shown.size() < static_cast<std::size_t>(call.integer(2)) ? shown : std::string_view());
        note(world, "game string " + game_text(name));
        return {};
    });

    // Multiple selection, the navigator's counter, the map's bounds for the camera and its shake:
    // presentation. The map's bounds are not read (probe 56).
    for (const char* signature : {"void Game::EnableMultiSelection(bool)", "void Game::SetNavigatorCounter(const char*)", "void Game::SetMapBoundsBlockCamera(bool)",
                                  "void Camera::StartCamShake(float, float)", "void Camera::SetShakingEnabled(bool)"}) {
        add(signature, [present = present(signature)](HostCall& call) -> Value {
            present(call);
            return {};
        });
    }

    // The objects of the ACTOR_ types given that stand in a trigger of the name, by in_trigger,
    // outside any vehicle and in spawn order, as missions 10 and 19 find who a collapse or smoke
    // catches. The list given is replaced, and the answer is whether it holds any, as d03 asks
    // (chosen without evidence, probe 46).
    add("bool Game::CollectObstaclesOnTrigger(const char*, GameObjectList&, int)", [this](HostCall& call) -> Value {
        const std::string name = lower(call.text(0));
        const std::int32_t types = call.integer(2);
        std::vector<const Trigger*> triggers;
        for (const Trigger& trigger : world.triggers) {
            if (lower(trigger.name) == name) triggers.push_back(&trigger);
        }
        if (triggers.empty()) throw HostError("no trigger is named '" + std::string(call.text(0)) + "'");
        std::vector<Entity> found;
        for (const Entity entity : world.spawned) {
            if (entity == floor || !(actor_flag(kind(entity)) & types) || world.registry.all_of<Inside>(entity)) continue;
            if (std::ranges::any_of(triggers, [&](const Trigger* trigger) { return in_trigger(world, *trigger, entity); })) found.push_back(entity);
        }
        call.store(1, object_list_of(found));
        return !found.empty();
    });
    // The same for a virtual object of the name. Without types, as mission 13 calls it, objects of
    // every kind: the original gave a traffic light whose arm reaches over the area.
    const auto collect_on_area = [this](HostCall& call, std::int32_t types) {
        const std::string name = lower(call.text(0));
        std::vector<Trigger> areas;
        if (world.navigation) {
            for (const Area& area : world.navigation->areas) {
                if (lower(area.name) == name) areas.push_back({.name = area.name, .outline = area.outline, .bottom = area.bottom, .top = area.top});
            }
        }
        if (areas.empty()) throw HostError("no virtual object is named '" + std::string(call.text(0)) + "'");
        std::vector<Entity> found;
        for (const Entity entity : world.spawned) {
            if (entity == floor || !(actor_flag(kind(entity)) & types) || world.registry.all_of<Inside>(entity)) continue;
            if (std::ranges::any_of(areas, [&](const Trigger& area) { return in_trigger(world, area, entity); })) found.push_back(entity);
        }
        call.store(1, object_list_of(found));
    };
    add("void Game::CollectObstaclesOnVirtualObject(const char*, GameObjectList&, int)", [collect_on_area](HostCall& call) -> Value {
        collect_on_area(call, call.integer(2));
        return {};
    });
    add("void Game::CollectObstaclesOnVirtualObject(const char*, GameObjectList&)", [collect_on_area](HostCall& call) -> Value {
        collect_on_area(call, -1);
        return {};
    });

    // C's rand as Microsoft's runtime computes it, which gives numbers in the original's range, 0
    // to 32,767. The original drew others on each load; here the draws start from 1, so that a
    // mission repeats.
    host.add_constant("Math::RANDMAX", std::int32_t{0x7fff});
    add("float Math::fabs(float)", [](HostCall& call) -> Value { return std::fabs(static_cast<float>(call.real(0))); });
    add("int Math::rand()", [this](HostCall&) -> Value { return next_rand(world); });
    // Injured persons, dead ones among them, outside any vehicle, as d02 counts those still to
    // be carried off. What its argument changes is not established and it is not read (probe 46).
    for (const char* signature : {"int Game::GetNumInjuredPersonNotOnTransport()", "int Game::GetNumInjuredPersonNotOnTransport(bool)"}) add(signature, [this](HostCall&) -> Value {
        std::int32_t count = 0;
        for (const Entity entity : world.spawned) {
            const Traits* traits = world.registry.try_get<Traits>(entity);
            if (traits && traits->injured && !world.registry.all_of<Inside>(entity)) ++count;
        }
        return count;
    });
    // As C's: the text formatted, cut to fit, and the length it would have had.
    add("int snprintf(char*, int, const char*, ...)", [](HostCall& call) -> Value {
        const std::int32_t size = call.integer(1);
        if (size <= 0) throw HostError("snprintf into " + std::to_string(size) + " characters");
        const std::string text = call.format(2);
        call.write(0, std::string_view(text).substr(0, static_cast<std::size_t>(size - 1)));
        return static_cast<std::int32_t>(text.size());
    });

    // Whether a list holds a member of the squad (squad_now), one of the police's (police_squad),
    // or a person or vehicle that is not of the squad. Mods ask ContainsSquad of lists of vehicles
    // alone, so squad vehicles count. An object deleted since the list was made counts as none,
    // and an object that is neither person nor vehicle as no one (chosen without evidence, probe
    // 53).
    const auto list_holds = [this](HostCall& call, auto&& test) {
        const Handle handle = std::get<script::Object>(call.self).handle;
        if (handle.type == 0) return false;
        return std::ranges::any_of(object_lists.at(handle.index), [&](const Handle& member) { return host.alive(member) && test(entity_of(member)); });
    };
    add("bool GameObjectList::ContainsSquad()", [this, list_holds](HostCall& call) -> Value { return list_holds(call, [this](Entity entity) { return squad_now(entity); }); });
    add("bool GameObjectList::ContainsPoliceSquad()", [this, list_holds](HostCall& call) -> Value {
        return list_holds(call, [this](Entity entity) { return police_squad(entity); });
    });
    add("bool GameObjectList::ContainsNonSquad()", [this, list_holds](HostCall& call) -> Value {
        return list_holds(call, [this](Entity entity) { return (kind(entity) == Kind::person || kind(entity) == Kind::vehicle) && !squad_now(entity); });
    });
    // Whether a person of the squad, or of the police's, stands within the distance in map units
    // of the object in x and y, outside any vehicle: d01 passes the range it gives SetShootRange in
    // units of 50 to IsSquadInRange as it is. Squad vehicles do not count, as gangsters attack
    // persons (chosen without evidence, probe 49).
    const auto squad_in_range = [this](HostCall& call, bool police) {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        const double range = call.real(0);
        if (!std::isfinite(range)) throw HostError("a range of " + number(range));
        const Vec3 at = world.registry.get<Position>(entity).value;
        for (const Entity other : world.spawned) {
            if (other == entity || kind(other) != Kind::person || world.registry.all_of<Inside>(other) || !(police ? police_squad(other) : squad_now(other))) continue;
            const Vec3 there = world.registry.get<Position>(other).value;
            const double x = static_cast<double>(there[0]) - at[0];
            const double y = static_cast<double>(there[1]) - at[1];
            const double xx = x * x;
            const double yy = y * y;
            if (xx + yy <= range * range) return true;
        }
        return false;
    };
    add("bool GameObject::IsSquadInRange(float)", [squad_in_range](HostCall& call) -> Value { return squad_in_range(call, false); });
    add("bool GameObject::IsPoliceSquadInRange(float)", [squad_in_range](HostCall& call) -> Value { return squad_in_range(call, true); });
    // The same of the squads' vehicles, by which mission 9's looters notice a car.
    add("bool GameObject::IsSquadCarInRange(float)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        const double range = call.real(0);
        if (!std::isfinite(range)) throw HostError("a range of " + number(range));
        const Vec3 at = world.registry.get<Position>(entity).value;
        return std::ranges::any_of(world.spawned, [&](Entity other) {
            if (other == entity || kind(other) != Kind::vehicle || !squad(world.registry.get<Identity>(other).prototype, Kind::vehicle)) return false;
            const Vec3 there = world.registry.get<Position>(other).value;
            const double x = static_cast<double>(there[0]) - at[0];
            const double y = static_cast<double>(there[1]) - at[1];
            const double xx = x * x;
            const double yy = y * y;
            return xx + yy <= range * range;
        });
    });

    // Whether the object stands in a trigger of the name, by in_trigger, as mission 5 finds which
    // dealer a customer met.
    add("bool GameObject::IsCollidingWithTrigger(const char*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        const std::string name = lower(call.text(0));
        bool named = false;
        for (const Trigger& trigger : world.triggers) {
            if (lower(trigger.name) != name) continue;
            named = true;
            if (!world.registry.all_of<Inside>(entity) && in_trigger(world, trigger, entity)) return true;
        }
        if (!named) throw HostError("no trigger is named '" + std::string(call.text(0)) + "'");
        return false;
    });

    // behaviour_of. The civilians' and the squad's boxes are not read, so one of theirs whom no
    // script gave a behaviour fails.
    add("int Person::GetBehaviour()", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        if (const std::optional<std::int32_t> behaviour = behaviour_of(world, entity)) return *behaviour;
        throw HostError("the behaviour of " + label(world, entity) + " is not known: no script set one and the map gives it no gangster box");
    });

    // A person's prototype's Gender: 0 man, 1 woman, 2 child, 3 animal (T09 item 4), the values
    // the GENDER_ names take here, as scripts compare them only by name.
    for (const auto& [name, value] : {std::pair{"GENDER_MALE", 0}, std::pair{"GENDER_FEMALE", 1}, std::pair{"GENDER_CHILD", 2}, std::pair{"GENDER_ANIMAL", 3}}) {
        host.add_constant(name, value);
    }
    add("int Person::GetGender()", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        const Identity& identity = world.registry.get<Identity>(entity);
        const Prototype& read = prototype_of(identity.prototype);
        if (!read.error.empty()) throw HostError("prototype " + identity.prototype + " could not be read: " + read.error);
        return read.gender;
    });

    // Missions 3, 12 and 20 push this on persons who must come through a fire or wait in one to be
    // saved, and pop it once they are; mission 12 clears the energies the person received with it.
    // Traits::ignore_energy states what it does. A pop with none pushed fails: what the original
    // does then is not established.
    add("void Person::PushIgnoreEnergy()", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        touch(world, entity);
        changed(world);
        const std::uint32_t count = ++world.registry.get<Traits>(entity).ignore_energy;
        note(world, label(world, entity) + " ignores energy (" + std::to_string(count) + ")");
        return {};
    });
    add("void Person::PopIgnoreEnergy()", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the person");
        if (kind(entity) != Kind::person) throw HostError(label(world, entity) + " is not a person");
        Traits& traits = world.registry.get<Traits>(entity);
        if (traits.ignore_energy == 0) throw HostError("PopIgnoreEnergy on " + label(world, entity) + ", which ignores no energy, is not implemented");
        touch(world, entity);
        changed(world);
        const std::uint32_t count = --world.registry.get<Traits>(entity).ignore_energy;
        note(world, label(world, entity) + " ignores energy (" + std::to_string(count) + ")");
        return {};
    });

    // The CONTAMINATION_ values, as Em4.exe lists them. Nothing contaminates here yet.
    for (const auto& [name, value] : {std::pair{"CONTAMINATION_ATOMIC", 0}, std::pair{"CONTAMINATION_CHEMICAL", 1}, std::pair{"CONTAMINATION_BIOLOGICAL", 2}}) {
        host.add_constant(name, value);
    }

    // The persons whose role, as GetRole answers it, is the ROLE_ value, in spawn order, inside
    // vehicles or not, as PersonList of a name lists them (chosen without evidence, probe 53).
    add("PersonList(int)", [this](HostCall& call) -> Value {
        const std::int32_t role = call.integer(0);
        if (role < 1 || role > 5) throw HostError("role " + std::to_string(role) + " is not a ROLE_* constant");
        std::vector<Entity> found;
        for (const Entity entity : world.spawned) {
            const Traits* traits = world.registry.try_get<Traits>(entity);
            if (traits && traits->role == role) found.push_back(entity);
        }
        return list_of(found);
    });

    // Whether an object has an action queued or running, as IsIdle answers the opposite.
    add("bool GameObject::HasAnyAction()", [this](HostCall& call) -> Value { return world.registry.all_of<Actions>(self(call)); });

    // A number a script keeps on an object and reads back. Vehicles' automatic targets skip
    // objects by it (SetIgnoreUserData); nothing targets automatically here. An object never given
    // one answers 0 (chosen without evidence, probe 53).
    add("void GameObject::SetUserData(int)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        touch(world, entity);
        changed(world);
        world.registry.emplace_or_replace<UserData>(entity, UserData{call.integer(0)});
        note(world, "user data of " + label(world, entity) + " set to " + std::to_string(call.integer(0)));
        return {};
    });
    add("int GameObject::GetUserData()", [this](HostCall& call) -> Value {
        const UserData* data = world.registry.try_get<UserData>(placed_at(std::get<script::Object>(call.self).handle, "the object"));
        return data ? data->value : 0;
    });

    // A turn that takes time, as mission 5 turns its customers to the dealer with 0.5 and mission
    // 14 its helicopter with 20: 0.9 s for each 1 of the number, by half turns with 0.5 and 2 in
    // the third probe run. A smaller turn takes as long, and its owner faces the target at the
    // end rather than bit by bit (both chosen).
    const auto turn_ms = [](double seconds) -> std::int64_t {
        if (!(seconds >= 0 && seconds <= 1e5)) throw HostError("a turn of " + number(seconds) + " is not implemented");
        return std::llround(seconds * 900);
    };
    add("void GameObject::PushActionTurnTo(int, Actor*, float)", [this, turn_ms](HostCall& call) -> Value {
        const Entity entity = self(call);
        if (kind(entity) != Kind::person && kind(entity) != Kind::vehicle) throw HostError(label(world, entity) + " cannot turn");
        const Entity target = placed_at(call.handle(1), "the target");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::turn, .remaining_ms = turn_ms(call.real(2)), .object = target, .object_label = label(world, target)});
        return {};
    });
    add("void GameObject::PushActionTurnTo(int, Vector, float)", [this, turn_ms](HostCall& call) -> Value {
        const Entity entity = self(call);
        if (kind(entity) != Kind::person && kind(entity) != Kind::vehicle) throw HostError(label(world, entity) + " cannot turn");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::turn, .target = point_of(call.arguments[1]), .remaining_ms = turn_ms(call.real(2)), .to_point = true});
        return {};
    });
    // Switches the animation its owner plays from then on, which takes no time.
    add("void GameObject::PushActionSwitchAnim(int, const char*)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::switch_anim, .command = std::string(call.text(1))});
        return {};
    });

    // A move to a frame, as missions 8, 11, 14 and 18 slide house parts, waggons and planes along
    // the frames their maps place: toward where the frame stands now, ending at the speed given in
    // map units a tick, and where missions 8 and 14 pass a fourth number after that many seconds.
    // The frame's rotation is not taken.
    const auto move_to_point = [this](HostCall& call) {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        const Entity frame = placed_at(call.handle(1), "the frame");
        const float speed = call.real(2);
        if (!(speed > 0 && speed <= 1e4F)) throw HostError("a move to a frame at speed " + number(speed) + " is not implemented");
        const double seconds = call.arguments.size() > 3 ? call.real(3) : 0;
        if (!(seconds >= 0 && seconds <= 1e5)) throw HostError("a move to a frame in " + number(seconds) + " s is not implemented");
        push(world, entity, insertion(call.integer(0)),
             Action{.type = Action::Type::move_to_point, .target = world.registry.get<Position>(frame).value, .remaining_ms = std::llround(seconds * 1000), .object = frame, .object_label = label(world, frame), .path_speed = speed});
    };
    add("void GameObject::PushActionMoveToPoint(int, GameObject*, float)", [move_to_point](HostCall& call) -> Value {
        move_to_point(call);
        return {};
    });
    add("void GameObject::PushActionMoveToPoint(int, GameObject*, float, float)", [move_to_point](HostCall& call) -> Value {
        move_to_point(call);
        return {};
    });

    // Mission 8 sets barrels 250 units under their path's start and raises them.
    add("void GameObject::PushActionAppear(int, float)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        const float speed = call.real(1);
        if (!(speed > 0 && speed <= 1e4F)) throw HostError("appearing at speed " + number(speed) + " is not implemented");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::appear, .path_speed = speed});
        return {};
    });

    // A vector's length, as mission 6 measures distances: one IEEE operation a statement in
    // double, as the world's distances.
    add("float Vector::GetLen()", [](HostCall& call) -> Value {
        const Vec3 v = point_of(call.self);
        const double x = v[0];
        const double y = v[1];
        const double z = v[2];
        const double xx = x * x;
        const double yy = y * y;
        const double zz = z * z;
        const double xy = xx + yy;
        return static_cast<float>(std::sqrt(xy + zz));
    });

    // A path's first point in its stored order, and its stored speed, as mission 8 starts objects
    // on its paths.
    const auto path_of = [this](const HostCall& call) -> const PathLine& {
        const Handle handle = std::get<script::Object>(call.self).handle;
        if (handle.type == 0) throw HostError("the path is null");
        return world.navigation->paths.at(handle.index);
    };
    add("Vector Path::GetStartPosition()", [this, path_of](HostCall& call) -> Value {
        const PathLine& line = path_of(call);
        return make_vector(call, line.points.front());
    });
    add("float Path::GetPathSpeed()", [path_of](HostCall& call) -> Value { return path_of(call).speed; });
    // The speed an object follows its path at, in the path's units, as mission 8 gives each object
    // its path's own. On an object following no path it is traced and nothing reads it: missions
    // 11, 14 and 18 set it just before they move the object to frames at speeds of their own
    // (chosen without evidence, probe 50).
    add("void GameObject::SetSpeed(float)", [this](HostCall& call) -> Value {
        const Entity entity = placed_at(std::get<script::Object>(call.self).handle, "the object");
        const double speed = call.real(0);
        if (!(speed > 0) || speed > 1e4) throw HostError("a speed of " + number(speed));
        touch(world, entity);
        if (PathFollow* following = world.registry.try_get<PathFollow>(entity)) following->speed = static_cast<float>(speed);
        else world.registry.emplace_or_replace<OwnSpeed>(entity, static_cast<float>(speed));
        note(world, label(world, entity) + " speed " + number(speed));
        return {};
    });

    // An engine setting from the player's em4.cfg, which is not read: the values the third probe
    // run gave, and 0 for a name the original does not know.
    add("int System::GetEnvInt(const char*)", [](HostCall& call) -> Value {
        constexpr std::pair<std::string_view, std::int32_t> settings[]{{"e4_detaillevel", 2}, {"e4_difficulty", 1}, {"soundMaxDistance", 6000}};
        const auto found = std::ranges::find(settings, call.text(0), &std::pair<std::string_view, std::int32_t>::first);
        return found == std::end(settings) ? 0 : found->second;
    });

    // The fog's colour by component, 0 to 2, as mission 6 sets it, the symbol shown over a
    // gangster's head, which d01 hides, and a vehicle's door animations, which d01 plays on a
    // convoy truck: presentation. The DAT_ values are Em4.exe's.
    for (const auto& [name, value] : {std::pair{"DAT_NONE", 0}, std::pair{"DAT_EQUIPMENT", 1}, std::pair{"DAT_PERSON", 2}, std::pair{"DAT_SPECIAL", 3}}) {
        host.add_constant(name, value);
    }
    for (const char* signature : {"void Weather::SetFogColor(int, int)", "void Person::SetDisableGangsterSymbol(bool)", "void Vehicle::PlayAnimOpenDoor(int, float)",
                                  "void Vehicle::PlayAnimCloseDoor(int, float)"}) {
        add(signature, [present = present(signature)](HostCall& call) -> Value {
            present(call);
            return {};
        });
    }
}

Session::Session(std::vector<std::filesystem::path> roots, const content::E4mMap& map, std::string_view map_name, jobs::Scheduler* jobs)
    : state_(std::make_unique<State>()) {
    State& state = *state_;
    state.world.jobs = jobs ? jobs : &state.serial;
    // An execute action runs its command as it starts, outside any callback. One past the
    // bound is traced as an error and the action ends without it.
    state.world.execute = [&state](Entity owner, const Action& action) {
        try {
            state.issue_scripted(action.command, owner, action.object, action.object_label, action.child);
        } catch (const HostError& error) {
            note(state.world, "error " + label(state.world, owner) + " action " + std::to_string(action.id) + ": " + error.what());
            state.failed = true;
        }
    };
    state.register_host();
    state_->load_world(std::move(roots), map, map_name);
}

Session::~Session() = default;

void Session::load_world(std::vector<std::filesystem::path> roots, const content::E4mMap& map, std::string_view map_name) {
    if (state_->running > 0) throw std::logic_error("a world cannot be loaded while the session runs scripts");
    state_->load_world(std::move(roots), map, map_name);
}

void Session::unload_world() {
    State& state = *state_;
    if (state.running == 0) {
        state.unload_world();
        return;
    }
    if (!state.unload_asked) note(state.world, "unload asked for");
    state.unload_asked = true;
}

std::uint64_t Session::generation() const { return state_->world.generation; }

void Session::on_host_call(std::function<void(std::string_view signature, const script::HostCall& call)> hook) { state_->on_call = std::move(hook); }

Load& Session::load(std::string_view logical) {
    State& state = *state_;
    const std::uint64_t generation = state.world.generation;
    Load* loaded = nullptr;
    state.guarded([&] { loaded = &state.load(logical); });
    if (state.world.generation != generation) throw std::logic_error("the world was unloaded while " + std::string(logical) + " loaded");
    return *loaded;
}

void Session::load_commands() {
    State& state = *state_;
    state.guarded([&] {
        for (const std::filesystem::path& root : state.roots) {
            const std::filesystem::path directory = root / "Scripts" / "Game" / "Command";
            if (!std::filesystem::is_directory(directory)) continue;
            // Listed in the order NTFS gives, which ignores case.
            std::vector<std::string> names;
            for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(directory)) {
                if (entry.is_regular_file() && lower(entry.path().extension().string()) == ".script") names.push_back(entry.path().filename().string());
            }
            std::ranges::sort(names, [](const std::string& a, const std::string& b) { return std::pair(lower(a), a) < std::pair(lower(b), b); });
            for (const std::string& name : names) {
                try {
                    state.load("mod:Scripts/Game/Command/" + name);
                } catch (const content::Error& error) {
                    note(state.world, std::string("error ") + error.what());
                    continue;
                }
                state.name_commands();
                state.checkpoint();
            }
        }
    });
}

void Session::load_mission(std::string_view logical) {
    State& state = *state_;
    state.guarded([&] {
        const Load& loaded = state.load(logical);
        state.checkpoint();
        if (!loaded.module->errors().empty()) state.failed = true;
        const auto& instances = loaded.module->instances();
        const auto found = std::ranges::find_if(instances, [&](const script::Module::Instance& instance) { return !instance.error && instance.part.handle.type == state.mission_script; });
        if (found == instances.end()) {
            note(state.world, "mission " + std::string(logical) + " has no MissionScript object that constructed");
            state.failed = true;
            return;
        }
        state.mission = state.loads.size() - 1;
        state.mission_object = found->name;
        std::string unused;
        for (const std::string_view callback : mission_callbacks) {
            if (loaded.module->defines(found->name, callback)) unused += (unused.empty() ? "" : ", ") + std::string(callback);
        }
        if (!unused.empty()) note(state.world, "not called by this world: " + found->name + "::" + unused);
        state.world.tell_actions = std::ranges::any_of(std::initializer_list<std::string_view>{"OnPreAction", "OnPostAction", "OnAbortAction"},
                                                       [&](std::string_view method) { return loaded.module->defines(found->name, method); });
        // A campaign mission's spoken briefing, which the window plays over its loading screen.
        if (!state.freeplay) state.presented.push_back(Presented{.ms = state.world.now_ms, .call = "briefing", .arguments = {static_cast<std::int32_t>(state.mission_index)}});
        state.updates = true;
        if (loaded.module->defines(found->name, "Start") && !state.callback(*state.mission, found->name, "Start", {}, "")) {
            state.updates = false;
            note(state.world, "not called after its Start failed: " + found->name + "::Update, GetMissionState");
        }
    });
}

// The next mission is the one of Specs/campaign.xml with the least order above this one's, never
// the tutorial, which leads to the campaign's first, as its script's ScheduleMissionStart(1, true)
// does; a final mission and one without an order lead to none. A failure
// leads to none, as its summary (MissionFailed.xml) offers only to repeat the mission or leave for
// the main menu. What follows a special mission is not established: by order d01 leads to d02 and
// d02 to d03, and none leads to d01 (chosen, probe 54).
std::optional<content::CampaignMission> Session::next_mission() {
    State& state = *state_;
    const auto stop = [&](const std::string& why) {
        note(state.world, "campaign: " + why);
        return std::nullopt;
    };
    const std::string current = "mission " + std::to_string(state.mission_index);
    if (state.freeplay) return stop("the map is no campaign mission");
    if (!state.mission) return stop("no mission script is loaded");
    if (state.outcome == Outcome::running) return stop(current + " has not ended");
    if (state.outcome == Outcome::failed) return stop(current + " failed; its summary offers to repeat it or to leave for the main menu");
    const std::vector<content::CampaignMission> campaign = content::read_campaign(content::read_file(content::find_logical(state.roots, "mod:Specs/campaign.xml")));
    const auto here = std::ranges::find(campaign, state.mission_index, &content::CampaignMission::index);
    if (here == campaign.end()) return stop(current + " is not in Specs/campaign.xml");
    if (here->final) return stop(current + " is the campaign's last (final)");
    if (here->tutorial) {
        const std::optional<content::CampaignMission> first = content::first_mission(state.roots);
        if (!first) return stop("no mission follows " + current);
        note(state.world, "campaign: mission " + std::to_string(first->index) + " follows " + current + ", the tutorial");
        return first;
    }
    if (!here->order) return stop("no mission follows " + current);
    const content::CampaignMission* next = nullptr;
    for (const content::CampaignMission& mission : campaign) {
        if (mission.tutorial || !mission.order || *mission.order <= *here->order) continue;
        if (!next || *mission.order < *next->order) next = &mission;
    }
    if (!next) return stop("no mission follows " + current);
    note(state.world, "campaign: mission " + std::to_string(next->index) + " follows " + current + ", which scored " + std::to_string(*state.score));
    if (next->has_campaign) {
        note(state.world, "campaign: the part of the campaign before mission " + std::to_string(next->index) + " (Specs/campaign_params.xml) is not played");
    }
    return *next;
}

bool Session::tutorial() const { return state_->tutorial; }

const std::map<std::uint32_t, std::int32_t>& Session::progress() const { return state_->progress; }

const Freeplay* Session::freeplay_events() const { return state_->generator ? &*state_->generator : nullptr; }

void Session::start_freeplay(std::uint32_t seed) {
    State& state = *state_;
    if (!state.freeplay) throw std::runtime_error("freeplay events need a freeplay map; this is campaign mission " + std::to_string(state.mission_index));
    const auto read = [&](std::string_view logical) { return content::read_freeplay_parameters(content::read_file(content::find_logical(state.roots, logical))); };
    state.generator = make_freeplay(state.world, read("mod:Specs/fp_params_endless.xml"), read("mod:Specs/freeplayparameters.xml"));
    state.world.level.rand_state = seed;
    state.world.level.time_speed = freeplay_time_speed;
    const Freeplay& freeplay = *state.generator;
    std::string not_generated;
    for (const std::string& name : freeplay.not_generated) not_generated += (not_generated.empty() ? "" : ", ") + name;
    note(state.world, "freeplay events: seed " + std::to_string(seed) + ", " + std::to_string(freeplay.kinds.size()) + " kinds, " + std::to_string(freeplay.weight) +
                          " thousandths of an event per 10 minutes, the first from " + std::to_string(freeplay.next_ms) + " ms; not generated: " + (not_generated.empty() ? "none" : not_generated));
}

void Session::State::queue(Order order) {
    order.number = next_order++;
    const auto after = std::ranges::upper_bound(pending, order.due_ms, {}, &Order::due_ms);
    pending.insert(after, std::move(order));
}

void Session::State::run(const Order& order) {
    if (order.cancels != 0) {
        cancel(calls[order.cancels - 1]);
        return;
    }
    if (order.call != 0) {
        Call& call = calls[order.call - 1];
        if (!order.arrives && call.stage == Call::Stage::ordered) make_call(call);
        else if (order.arrives && call.stage == Call::Stage::travelling) arrive(call);
        return;
    }
    // The player's view and jump move the camera, except while a cutscene or a script's transition
    // holds it (chosen without evidence, probe 56).
    if (order.view || order.enters) {
        const std::string what = order.view ? "the player's view" : "the jump to the entry point";
        SceneCamera& camera = world.level.camera;
        if (world.level.cutscene || camera.end_ms >= 0) {
            note(world, what + " refused: " + (world.level.cutscene ? "a cutscene runs" : "a camera transition runs"));
        } else if (order.view) {
            camera.view = *order.view;
            note(world, "the player's view from " + text(camera.view.eye) + ", yaw " + number(camera.view.yaw) + ", pitch " + number(camera.view.pitch));
        } else {
            jump_to_entry();
        }
        return;
    }
    if (order.hud) {
        hud = *order.hud;
        note(world, "the HUD shows " + to_text(hud));
        return;
    }
    if (order.answer) {
        if (notice.empty()) {
            note(world, "the player's answer refused: nothing is asked");
            return;
        }
        note(world, std::string("the player answers ") + (*order.answer ? "yes" : "no") + " to " + game_text(notice));
        agreed = *order.answer;
        notice.clear();
        return;
    }
    // The player's selection replaces the one before; an object deleted since is skipped.
    if (order.selects) {
        note(world, "selection by the player: " + std::to_string(order.names.size()) + " objects");
        for (const Entity entity : std::vector<Entity>(world.selection)) deselect(world, entity, "the player selected again");
        for (const std::string& name : order.names) {
            const std::vector<Entity> found = objects_named(name);
            if (found.size() != 1) {
                note(world, "select '" + name + "' refused: " + std::to_string(found.size()) + " objects are named so");
                continue;
            }
            const Entity entity = found[0];
            if (const std::string refused = select_refusal(world, entity); !refused.empty()) note(world, "select " + label(world, entity) + " refused: " + refused);
            else game::select(world, entity, "the player");
        }
        // The first person selected answers, as Specs/audiocommands.xml's Select (chosen, probe 51).
        const auto person = std::ranges::find_if(world.selection, [&](Entity entity) { return kind(entity) == Kind::person; });
        if (person != world.selection.end()) acknowledge("Select", *person);
        return;
    }
    // An order without a named object goes to each object selected when it runs, in the order
    // selected, as the player's click on the selection would.
    if (order.to_selection) {
        const std::string what = !order.command.empty() ? order.command
                                 : order.homes          ? "home"
                                 : order.clears         ? "to cancel"
                                 : order.burns          ? "to burn"
                                 : order.toggles_lights ? "to switch blue lights"
                                                        : "to move";
        if (world.selection.empty()) note(world, "order " + what + " to the selection: nothing is selected");
        for (const Entity entity : std::vector<Entity>(world.selection)) {
            if (!alive(world, entity)) continue;
            Order one = order;
            one.to_selection = false;
            one.caller = entity;
            one.caller_label = label(world, entity);
            run(one);
        }
        return;
    }
    // A caller or target deleted between the issue and its tick drops the command (chosen
    // without evidence; probe 7).
    if (!alive(world, order.caller)) {
        note(world, "issue " + order.command + " to " + order.caller_label + ": deleted before the command ran");
        return;
    }
    if (!alive(world, order.target)) {
        note(world, "issue " + order.command + " to " + label(world, order.caller) + ": its target " + order.target_label + " was deleted before the command ran");
        return;
    }
    // Sent home, a vehicle drives to its exit and leaves; its crew outside stay where they are,
    // as the manual's return to base speaks of the vehicle alone (chosen, probe 31).
    if (order.homes) {
        if (kind(order.caller) != Kind::vehicle) {
            note(world, "send " + label(world, order.caller) + " home refused: it is not a vehicle");
            return;
        }
        note(world, "send " + label(world, order.caller) + " home");
        push(world, order.caller, Insert::newlist, Action{.type = Action::Type::move, .home = true});
        return;
    }
    if (order.clears) {
        note(world, "cancel the orders of " + label(world, order.caller));
        clear_actions(world, order.caller);
        return;
    }
    // The key switches each vehicle's lights by its own state, so a selection with some on and
    // some off swaps them (chosen without evidence, probe 51).
    if (order.toggles_lights) {
        if (kind(order.caller) != Kind::vehicle) {
            note(world, "switch the blue lights of " + label(world, order.caller) + " refused: it is not a vehicle");
            return;
        }
        switch_lights(world, order.caller, true, !lights_on(world, order.caller, true), "the player");
        return;
    }
    if (order.burns) {
        note(world, "burn " + label(world, order.caller) + " by the harness");
        if (!game::burn(world, order.caller, "the harness")) note(world, "burn " + label(world, order.caller) + ": nothing of it can burn");
        return;
    }
    if (order.command.empty()) {
        if (kind(order.caller) != Kind::person && kind(order.caller) != Kind::vehicle) {
            note(world, "order " + label(world, order.caller) + " to move refused: it cannot move");
            return;
        }
        note(world, "order " + label(world, order.caller) + " to move to " + text(*order.point));
        push(world, order.caller, Insert::newlist, Action{.type = Action::Type::move, .target = *order.point});
        return;
    }
    const auto found = by_name.find(lower(order.command));
    if (found == by_name.end()) {
        note(world, "issue " + order.command + " to " + label(world, order.caller) + ": no command of that name is loaded");
        failed = true;
        return;
    }
    const Command& command = commands[found->second];
    const Load& load = loads[command.load];
    const auto* held = world.registry.try_get<Commands>(order.caller);
    const bool holds = held && std::ranges::any_of(held->names, [&](const std::string& name) { return lower(name) == lower(command.name); });
    const std::string caller_text = label(world, order.caller);
    const std::string target_text = order.point ? "floor " + text(*order.point) : label(world, order.target);
    note(world, "issue " + command.name + " [load " + std::to_string(command.load + 1) + " " + load.logical + " from root " + std::to_string(load.root) + "] to " +
                    caller_text + " at " + target_text + (order.scripted ? " child " + std::to_string(order.child) + " from a script" : "") +
                    (holds ? "" : ", which it does not hold"));
    const Value caller_value = handle_of(order.caller);
    const Value target_value = handle_of(order.target);
    const std::vector<Value> arguments{caller_value, target_value, order.child};
    const std::string shown = caller_text + ", " + target_text + ", " + std::to_string(order.child);
    // The mission may stop a command, a script's as the player's: the tutorial's OnCheckCommand lets
    // through a crane that only its script orders. It hears of it just before and after it is given.
    const auto tell_mission = [&](const std::string& method) {
        if (!mission || !loads[*mission].module->defines(mission_object, method)) return true;
        const std::optional<Value> result = ask(method, {script::text(command.name), caller_value, target_value}, "'" + command.name + "', " + caller_text + ", " + target_text);
        const auto* yes = result ? std::get_if<bool>(&*result) : nullptr;
        return !yes || *yes;
    };
    const auto allowed = [&] {
        if (tell_mission("OnCheckCommand")) return true;
        note(world, "refused: the mission does not allow " + command.name);
        return false;
    };
    if (order.scripted) {
        if (!load.module->defines(command.name, "PushActions") || !allowed()) return;
        tell_mission("OnPreCommand");
        // An execute action runs it as a callback of its own, in the pass that starts actions.
        if (!world.journal) {
            callback(command.load, command.name, "PushActions", arguments, shown);
            tell_mission("OnPostCommand");
            return;
        }
        // Inside the callback that issues it, it is part of that callback: its actions start when
        // that one returns, and a failure in it fails that one. What the original does after an
        // error in the inner command was not observed.
        const std::string name = command.name + "::PushActions";
        note(world, "enter " + name + "(" + shown + ") [load " + std::to_string(command.load + 1) + "]");
        const Value result = runtime->call(*load.module, command.name, "PushActions", arguments);
        note(world, "return " + name + describe(result));
        tell_mission("OnPostCommand");
        return;
    }
    // A command takes a click only on a kind its constructor named a valid target (chosen without
    // evidence; probe 9).
    if (!(command.valid_targets & actor_flag(kind(order.target)))) {
        note(world, "refused: " + (order.target == floor ? std::string("the floor") : target_text) + " is not one of " + command.name + "'s valid targets");
        return;
    }

    // CheckPossible, then CheckTarget, then PushActions, each with the click (probe 9). Base
    // MoveTo's PushActions reads what its CheckTarget stored, so CheckTarget runs first.
    click = order.point ? *order.point : world.registry.get<Position>(order.target).value;
    const auto passes = [&](const char* method, std::vector<Value> values, const std::string& text) {
        if (!load.module->defines(command.name, method)) return true;
        const std::optional<Value> result = callback(command.load, command.name, method, std::move(values), text);
        if (!result) return false;
        if (const auto* yes = std::get_if<bool>(&*result)) return *yes;
        return std::holds_alternative<std::int32_t>(*result) && std::get<std::int32_t>(*result) != 0;
    };
    // A callback may delete the caller or the target; the command stops there.
    const auto still = [&] { return alive(world, order.caller) && alive(world, order.target); };
    if (passes("CheckPossible", {caller_value}, caller_text) && still() && passes("CheckTarget", arguments, shown) && still() && allowed() && still()) {
        tell_mission("OnPreCommand");
        // The unit answers the order it took (probe 51).
        if (still() && callback(command.load, command.name, "PushActions", arguments, shown)) {
            if (still()) tell_mission("OnPostCommand");
            if (alive(world, order.caller)) acknowledge(command.name, order.caller);
        }
    }
    click.reset();
}

// The order in which things take effect, and the only place it is decided. Simulated time moves
// in ticks of World::step_ms. At the end of each tick, at its time t:
//   0. The mission's Update runs, then its GetMissionState, which may end the mission
//      (update_mission): first in the tick, as on the original, where the timers of 0.5 s after
//      Start come after the tenth Update.
//      Routes asked for at the boundary before t are applied, entities in spawn order. The
//      simulation waits here for a job that has not finished, and never applies a route earlier
//      or later, so outcomes do not depend on worker count or thread timing. A route asked for
//      before the topology changed is discarded and asked for again, and waited for here.
//   1. Triggers report the persons and vehicles inside them (check_triggers), each to the
//      mission's OnTrigger as it is found: where they stood after the tick before, as the
//      original calls OnTrigger before the tick's movement.
//   2. Actions advance to t: each entity's current action progresses, and one that is done
//      finishes and the next starts, entities in spawn order. A move asks for its route when it
//      starts, and moves from the next boundary on.
//      Each mover that came to halt behind another in the pass then asks the mission's
//      OnCheckMoveCollision, in the pass's order (ask_contacts), and each shot that hit in the
//      pass is told to the mission's OnHit, in the order fired (tell_hits).
//      Vehicles that reached their exit on a return to base then leave the map, in the order
//      they reached it, each with the mission's OnMissionLeft for it and its occupants.
//      Armed persons then attack and civilians near them resort (gangster_step).
//      Then the mission hears of the actions that started, ended or were removed since it last
//      did, in the order they did (tell_actions).
//   3. Timers due by t fire, earliest due first, then in the order of their names, as the
//      original's do. A timer started while timers fire waits for the next tick.
//   3b. Fire steps once (fire_step): heat from the fires burning after the last step, water from
//      the sprays running after this tick's actions, persons and vehicles where they now stand.
//      Then the mission hears, in the step's order, of each object that started or stopped
//      burning and each vehicle whose material exploded. After the timers: on the original the
//      mission heard in the same tick of a fire its OnTimer lit (third probe run).
//      Then a countdown that has run out, and a camera transition that has reached its end, tell
//      the mission.
//   4. Commands stamped t run, in the order issued, each running its callbacks to the end; so
//      do the player's other orders: selections, calls, cancellations, returns to base, the
//      player's view and jumps to the entry point, and a called unit's arrival at its entry
//      point.
// A command a script issues waits for no step: its PushActions runs inside the call that issues
// it, or inside the execute action that carries it, as on the original.
// Actions a callback pushes start when it returns. A pass over entities covers those alive when
// it begins, skips any deleted during it, and leaves any spawned during it to the next pass.
// Nothing depends on container layout or hash order. Scripts, and everything but route jobs,
// run on the caller's thread. Triggers before actions and actions before timers is the
// original's order (inventory section 8, first probe run); routes before triggers and all of
// them before commands is chosen without evidence (probes 8 and 9).
void Session::State::run_commands() {
    while (!pending.empty() && pending.front().due_ms <= world.now_ms) {
        Order order = std::move(pending.front());
        pending.erase(pending.begin());
        if (resolve(order)) run(order);
    }
}

std::vector<Entity> Session::State::objects_named(std::string_view name) const {
    std::vector<Entity> matches;
    if (name.starts_with('#')) {
        for (const Entity entity : world.spawned) {
            const Identity& identity = world.registry.get<Identity>(entity);
            if (identity.kind != Kind::floor && "#" + std::to_string(identity.map_id) == name) matches.push_back(entity);
        }
    } else if (const auto named = world.names.find(lower(name)); named != world.names.end()) {
        std::ranges::copy_if(named->second, std::back_inserter(matches), [&](Entity entity) { return entity != floor; });
    }
    return matches;
}

bool Session::State::resolve(Order& order) {
    const auto look_up = [&](std::string& name, Entity& entity, std::string& shown) {
        if (name.empty()) return true;
        const std::vector<Entity> found = objects_named(name);
        if (found.size() != 1) {
            note(world, "order to '" + name + "' dropped: " + std::to_string(found.size()) + " objects are named so");
            return false;
        }
        entity = found[0];
        shown = label(world, entity);
        name.clear();
        return true;
    };
    return look_up(order.caller_name, order.caller, order.caller_label) && look_up(order.target_name, order.target, order.target_label);
}

void Session::State::tick() {
    const auto start = std::chrono::steady_clock::now();
    const std::chrono::nanoseconds physics_before = world.collision ? world.collision->cost().total : std::chrono::nanoseconds{};
    world.now_ms += world.step_ms;
    update_mission();
    if (outcome != Outcome::running) return;
    if (apply_routes(world) > 0) failed = true;
    // The calls of stays that have ended are forgotten.
    idle_cannons(world);
    std::erase_if(trigger_calls, [&](const auto& call) { return call.second.at_ms < world.now_ms - world.step_ms; });
    check_triggers(world, [this](const std::string& trigger, Entity entity) { on_trigger(trigger, entity); });
    advance(world);
    // Jolt's broad phase catches up with the bodies that moved, and falling objects fall: the
    // only place Jolt steps, so that its steps depend on the tick alone, whatever the frames.
    const std::vector<std::pair<Entity, Entity>> collisions = world.collision ? step_bodies(world) : std::vector<std::pair<Entity, Entity>>{};
    // A route job running in serial mode, on this thread, may have asked for an unload.
    checkpoint();
    ask_contacts();
    tell_hits();
    tell_harmed();
    tell_collisions(collisions);
    leave();
    gangster_step(world, [this](Entity person) { return person_types[static_cast<std::size_t>(person_type(person))].second == "PT_PSYCHOLOGIST"; });
    tell_actions();
    idle_doctors();
    finish_paths();
    const std::uint64_t started_before = world.next_timer;
    while (const std::optional<Timer> timer = fire_timer(world, started_before)) fire(*timer);
    const auto fire_start = std::chrono::steady_clock::now();
    const std::vector<FireEvent> events = fire_step(world);
    const std::chrono::nanoseconds fire_cost = std::chrono::steady_clock::now() - fire_start;
    world.fires.total += fire_cost;
    world.fires.worst = std::max(world.fires.worst, fire_cost);
    for (const FireEvent& event : events) {
        constexpr const char* callbacks[]{"OnStartBurning", "OnStopBurning", "OnExplode", "OnObjectFullburned"};
        tell(callbacks[static_cast<int>(event.what)], event.entity);
    }
    tell_harmed();
    smoke();
    if (world.level.countdown_end_ms >= 0 && world.now_ms >= world.level.countdown_end_ms) count_down();
    if (world.level.camera.end_ms >= 0 && world.now_ms > world.level.camera.end_ms) finish_transition();
    run_commands();
    if (generator) freeplay_step(world, *generator, events);
    tell_harmed();
    listen();
    if (!world.collision) return;
    // Measured only. A tick an unload ends early is not counted.
    const std::chrono::nanoseconds physics = world.collision->cost().total - physics_before;
    const std::chrono::nanoseconds rest = std::chrono::steady_clock::now() - start - physics;
    TickCosts& ticks = world.ticks;
    ++ticks.ticks;
    ticks.physics_total += physics;
    ticks.physics_worst = std::max(ticks.physics_worst, physics);
    ticks.rest_total += rest;
    ticks.rest_worst = std::max(ticks.rest_worst, rest);
}

namespace {
// The first tick boundary at or after the time asked for. When the original applies a click
// within its step is not known; this is chosen.
std::int64_t boundary(const World& world, std::optional<std::int64_t> at_ms) {
    const std::int64_t step = world.step_ms;
    const std::int64_t due = at_ms ? (*at_ms + step - 1) / step * step : world.now_ms;
    if (due < world.now_ms) throw std::invalid_argument("a command for " + number(static_cast<double>(*at_ms) / 1000) + " s cannot be issued at " + number(static_cast<double>(world.now_ms) / 1000) + " s");
    return due;
}
}

// An order to the object named so at a boundary: to the selection for "selection"; to the one
// object of that name; or, if none is named so yet, to whichever is when the order runs, as a
// called unit not yet arrived. Throws std::runtime_error if several are named so.
Session::State::Order Session::State::order_to(std::string_view name, std::int64_t due) {
    Order order{.due_ms = due, .number = 0, .command = {}, .caller = floor, .caller_label = "floor", .target = floor, .target_label = "floor"};
    if (lower(name) == "selection") {
        order.to_selection = true;
        return order;
    }
    const std::vector<Entity> found = objects_named(name);
    if (found.size() > 1) throw std::runtime_error(std::to_string(found.size()) + " objects are named '" + std::string(name) + "'");
    if (found.empty()) {
        order.caller_name = name;
        order.caller_label = "'" + std::string(name) + "'";
    } else {
        order.caller = found[0];
        order.caller_label = label(world, order.caller);
    }
    return order;
}

void Session::issue(std::string_view command, std::string_view caller_name, float x, float y, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    State::Order order = state.order_to(caller_name, boundary(state.world, at_ms));
    order.command = command;
    order.point = Vec3{x, y, state.ground(x, y)};
    state.queue(std::move(order));
}

void Session::issue(std::string_view command, std::string_view caller_name, std::string_view target_name, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    State::Order order = state.order_to(caller_name, boundary(state.world, at_ms));
    const State::Order target = state.order_to(target_name, order.due_ms);
    if (target.to_selection) throw std::runtime_error("a command cannot target the selection");
    order.command = command;
    order.target = target.caller;
    order.target_label = target.caller_label;
    order.target_name = target.caller_name;
    state.queue(std::move(order));
}

void Session::move(std::string_view object, float x, float y, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    State::Order order = state.order_to(object, boundary(state.world, at_ms));
    if (!order.to_selection && order.caller_name.empty() && state.kind(order.caller) != Kind::person && state.kind(order.caller) != Kind::vehicle) {
        throw std::runtime_error(order.caller_label + " cannot move");
    }
    order.point = Vec3{x, y, state.ground(x, y)};
    state.queue(std::move(order));
}

std::uint32_t Session::call(const Calling& calling, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    const std::int64_t due = boundary(state.world, at_ms);
    const auto number = static_cast<std::uint32_t>(state.calls.size() + 1);
    State::Call call{.number = number, .unit = calling.unit, .meets = !calling.to, .chosen = calling.crew, .id = {}};
    if (calling.to) call.target = {(*calling.to)[0], (*calling.to)[1], state.ground((*calling.to)[0], (*calling.to)[1])};
    state.calls.push_back(std::move(call));
    state.queue({.due_ms = due, .number = 0, .command = {}, .caller = state.floor, .caller_label = "floor", .target = state.floor, .target_label = "floor", .point = {},
                 .child = 0, .scripted = false, .selects = false, .to_selection = false, .names = {}, .call = number, .arrives = false});
    return number;
}

void Session::send_home(std::string_view object, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    State::Order order = state.order_to(object, boundary(state.world, at_ms));
    order.homes = true;
    state.queue(std::move(order));
}

void Session::toggle_blue_lights(std::string_view object, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    State::Order order = state.order_to(object, boundary(state.world, at_ms));
    order.toggles_lights = true;
    state.queue(std::move(order));
}

void Session::set_camera(const View& view, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    State::Order order{.due_ms = boundary(state.world, at_ms), .number = 0, .command = {}, .caller = state.floor, .caller_label = "floor", .target = state.floor,
                       .target_label = "floor"};
    order.view = view;
    state.queue(std::move(order));
}

void Session::jump_to_entry(std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    State::Order order{.due_ms = boundary(state.world, at_ms), .number = 0, .command = {}, .caller = state.floor, .caller_label = "floor", .target = state.floor,
                       .target_label = "floor"};
    order.enters = true;
    state.queue(std::move(order));
}

void Session::set_hud(const HudState& hud, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    State::Order order{.due_ms = boundary(state.world, at_ms), .number = 0, .command = {}, .caller = state.floor, .caller_label = "floor", .target = state.floor,
                       .target_label = "floor"};
    order.hud = hud;
    state.queue(std::move(order));
}

const std::string& Session::notice() const { return state_->notice; }

void Session::answer_notice(bool yes, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    State::Order order{.due_ms = boundary(state.world, at_ms), .number = 0, .command = {}, .caller = state.floor, .caller_label = "floor", .target = state.floor,
                       .target_label = "floor"};
    order.answer = yes;
    state.queue(std::move(order));
}

bool Session::sends_to(float x, float y) {
    State& state = *state_;
    if (!state.mission || !state.loads[*state.mission].module->defines(state.mission_object, "OnCheckSendToTarget")) return true;
    const script::Lent point(state.lent_vector({x, y, state.ground(x, y)}));
    const std::optional<Value> result = state.ask_quietly(*state.mission, state.mission_object, "OnCheckSendToTarget", {point.pointer()});
    const auto* yes = result ? std::get_if<bool>(&*result) : nullptr;
    return !yes || *yes;
}

void Session::burn(std::string_view object, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    State::Order order = state.order_to(object, boundary(state.world, at_ms));
    order.burns = true;
    state.queue(std::move(order));
}

void Session::cancel(std::string_view object, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    State::Order order = state.order_to(object, boundary(state.world, at_ms));
    order.clears = true;
    state.queue(std::move(order));
}

void Session::cancel_call(std::uint32_t call, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    if (call == 0 || call > state.calls.size()) throw std::invalid_argument("no call is numbered " + std::to_string(call));
    const std::int64_t due = boundary(state.world, at_ms);
    state.queue({.due_ms = due, .number = 0, .command = {}, .caller = state.floor, .caller_label = "floor", .target = state.floor, .target_label = "floor", .point = {},
                 .child = 0, .scripted = false, .selects = false, .to_selection = false, .names = {}, .call = 0, .arrives = false, .homes = false, .clears = false,
                 .cancels = call});
}

void Session::select(const std::vector<std::string>& objects, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    const std::int64_t due = boundary(state.world, at_ms);
    state.queue({.due_ms = due, .number = 0, .command = {}, .caller = state.floor, .caller_label = "floor", .target = state.floor, .target_label = "floor", .point = {},
                 .child = 0, .scripted = false, .selects = true, .to_selection = false, .names = objects});
}

void Session::run_until(std::int64_t ms) {
    State& state = *state_;
    if (state.outcome != Outcome::running) return;
    state.guarded([&] {
        state.run_commands();
        while (state.world.now_ms < ms && state.outcome == Outcome::running) state.tick();
    });
}

std::size_t Session::frame(std::chrono::nanoseconds elapsed, std::int64_t until_ms) {
    State& state = *state_;
    if (elapsed < std::chrono::nanoseconds::zero()) throw std::invalid_argument("a frame cannot take negative time");
    // Paused, commands wait too, so no script runs. Chosen without evidence (probe 8).
    if (state.paused || state.outcome != Outcome::running) return 0;
    std::size_t ticks = 0;
    state.guarded([&] {
        state.run_commands();
        const std::chrono::nanoseconds step = std::chrono::milliseconds(state.world.step_ms);
        const auto sped = [&](std::chrono::nanoseconds real) { return std::chrono::nanoseconds(std::llround(static_cast<double>((real * state.speed).count()) * state.script_speed)); };
        state.owed = std::min(state.owed + sped(std::min(elapsed, catch_up)), sped(catch_up));
        while (state.owed >= step && state.world.now_ms < until_ms && state.outcome == Outcome::running) {
            state.tick();
            state.owed -= step;
            ++ticks;
        }
    });
    return ticks;
}

std::chrono::nanoseconds Session::owed() const { return state_->owed; }
void Session::set_paused(bool paused) { state_->paused = paused; }
bool Session::paused() const { return state_->paused; }

void Session::set_speed(int speed) {
    if (speed < 1) throw std::invalid_argument("game speed " + std::to_string(speed) + " is not a positive whole number");
    state_->speed = speed;
}
int Session::speed() const { return state_->speed; }

Entity Session::find_object(std::string_view name) const {
    const std::vector<Entity> matches = state_->objects_named(name);
    if (matches.size() != 1) throw std::runtime_error(std::to_string(matches.size()) + " objects are named '" + std::string(name) + "'");
    return matches[0];
}

World& Session::world() { return state_->world; }
const std::vector<Load>& Session::loads() const { return state_->loads; }
const std::vector<Command>& Session::commands() const { return state_->commands; }
bool Session::freeplay() const { return state_->freeplay; }
std::vector<Offer> Session::offered(Entity unit) { return state_->offered(unit); }
bool Session::takes(std::size_t command, Entity unit, const std::variant<Entity, Vec3>& target) { return state_->taken(command, unit, target).has_value(); }
std::optional<std::size_t> Session::fitting(Entity unit, const std::variant<Entity, Vec3>& target, std::span<const Offer> offers) {
    State& state = *state_;
    std::optional<std::pair<std::int32_t, std::size_t>> best;
    for (const Offer& offer : offers) {
        if (!offer.possible || offer.equipment || (state.commands[offer.command].self_executes() && !(std::holds_alternative<Entity>(target) && std::get<Entity>(target) == unit))) continue;
        if (const std::optional<std::int32_t> priority = state.taken(offer.command, unit, target); priority && (!best || *priority > best->first)) best = {*priority, offer.command};
    }
    return best ? std::optional(best->second) : std::nullopt;
}
std::vector<std::pair<std::string, std::int32_t>> Session::offers() const {
    std::vector<std::pair<std::string, std::int32_t>> offered;
    for (const State::UnitFile& file : state_->units) {
        const content::UnitOffer* offer = file.vehicle ? state_->offer_of(file.unit) : nullptr;
        if (offer && !offer->hidden) offered.emplace_back(file.unit.id, offer->price);
    }
    return offered;
}
const content::UnitOffer* Session::offer(std::string_view unit, bool vehicle) const { return state_->unit_named(unit, vehicle).second; }
std::int32_t Session::deployed(std::string_view unit) const {
    const content::UnitOffer* found = offer(unit, true);
    return found ? state_->deployed(found->prototype) : 0;
}
std::optional<std::int32_t> Session::based(std::string_view unit) const {
    const content::UnitOffer* found = state_->freeplay ? offer(unit, true) : nullptr;
    const auto held = found ? state_->base.find(lower(found->prototype)) : state_->base.end();
    return held == state_->base.end() ? std::nullopt : std::optional(held->second);
}
Animation Session::animation(Entity person, float speed) const {
    const bool doctor = person_types[static_cast<std::size_t>(state_->person_type(person))].second == "PT_DOCTOR";
    return animation_of(state_->world, person, state_->prototype_of(state_->world.registry.get<Identity>(person).prototype).gender, speed, doctor ? "emcase" : "");
}
std::int32_t Session::gender(Entity person) const { return state_->prototype_of(state_->world.registry.get<Identity>(person).prototype).gender; }
const content::GameStrings& Session::strings() const { return state_->strings; }
const std::map<std::string, std::size_t>& Session::executed() const { return state_->executed; }
const std::vector<Presented>& Session::presented() const { return state_->presented; }
bool Session::failed() const { return state_->failed; }
Outcome Session::outcome() const { return state_->outcome; }
std::optional<std::int32_t> Session::score() const { return state_->score; }

std::string Session::State::target(const Handle& handle) const {
    if (handle.type == 0) return "null";
    if (!host.alive(handle)) return "stale";
    if (handle.type == command_script) return "command " + std::to_string(handle.index);
    if (handle.type == mission_script) return "mission " + std::to_string(handle.index);
    if (handle.type == virtual_object) return "area " + std::to_string(handle.index);
    if (handle.type == trigger_actor) return "trigger " + std::to_string(handle.index);
    if (handle.type == path_actor || handle.type == path_class) return "path " + std::to_string(handle.index);
    if (handle.type == path_list) return "path list '" + path_lists[handle.index] + "'";
    if (handle.type == actor_list) {
        const ActorQuery& query = actor_lists[handle.index];
        return query.types != 0 ? "actor list of types " + std::to_string(query.types) : "actor list '" + query.name + "'";
    }
    if (handle.type == fire_object_list) return "fire object list '" + fire_lists[handle.index] + "'";
    if (handle.type == fire_object) {
        const FireRef& ref = fire_refs[handle.index];
        if (ref.loose) return "map fire object " + std::to_string(ref.index);
        return "fire object " + std::to_string(ref.index) + " of spawn " + std::to_string(world.registry.get<Identity>(ref.entity).spawn);
    }
    if (handle.type == person_list || handle.type == object_list || handle.type == vehicle_list || handle.type == open_house_list) {
        std::string list = handle.type == person_list ? "person list [" : handle.type == object_list ? "object list [" : handle.type == vehicle_list ? "vehicle list [" : "open house list [";
        for (const Handle& member : (handle.type == person_list ? person_lists : object_lists)[handle.index]) list += (list.ends_with("[") ? "" : " ") + target(member);
        return list + "]";
    }
    return "spawn " + std::to_string(world.registry.get<Identity>(entity_of(handle)).spawn);
}

void Session::State::write(std::string& out, const Value& value) const {
    if (std::holds_alternative<std::monostate>(value)) out += "void";
    else if (const auto* x = std::get_if<bool>(&value)) out += *x ? "true" : "false";
    else if (const auto* x = std::get_if<std::int8_t>(&value)) out += "char " + std::to_string(*x);
    else if (const auto* x = std::get_if<std::int16_t>(&value)) out += "short " + std::to_string(*x);
    else if (const auto* x = std::get_if<std::uint16_t>(&value)) out += "ushort " + std::to_string(*x);
    else if (const auto* x = std::get_if<std::int32_t>(&value)) out += "int " + std::to_string(*x);
    else if (const auto* x = std::get_if<float>(&value)) out += "float " + bits(*x);
    else if (const auto* x = std::get_if<double>(&value)) out += "double " + bits(*x);
    else if (const auto* x = std::get_if<script::String>(&value)) out += x->chars ? "string '" + x->chars->text + "'" : "string null";
    else if (const auto* x = std::get_if<script::CharArray>(&value)) out += "chars " + std::to_string(x->chars->capacity) + " '" + x->chars->text + "'";
    else if (const auto* x = std::get_if<script::Object>(&value)) out += host.type_name(x->type) + " " + target(x->handle);
    else if (const auto* x = std::get_if<script::Pointer>(&value)) out += x->null ? "pointer null" : x->store.expired() ? "pointer dangling" : "pointer " + std::to_string(x->index);
    else {
        const auto* record = std::get_if<script::Record>(&value);
        const script::Store& store = record ? *record->store : *std::get<script::Array>(value).store;
        out += record ? "{" : "[";
        for (std::size_t i = 0; i < store.slots.size(); ++i) {
            if (i > 0) out += ", ";
            write(out, store.slots[i]);
        }
        if (store.base.handle.type != 0) out += "; base " + target(store.base.handle);
        out += record ? "}" : "]";
    }
}

std::string Session::capture() const {
    const State& state = *state_;
    const World& world = state.world;
    const Registry& registry = world.registry;
    constexpr const char* kinds[]{"floor", "object", "house", "open_house", "vehicle", "person"};
    std::string out = "time " + std::to_string(world.now_ms) + " step " + std::to_string(world.step_ms) + " speeds " + bits(world.person_speed) + " " + bits(world.vehicle_speed) + "\n";
    out += "next spawn " + std::to_string(world.next_spawn) + " id " + std::to_string(world.next_id) + " action " + std::to_string(world.next_action) + " timer " +
           std::to_string(world.next_timer) + "\n";
    out += "money " + std::to_string(world.money) + "\n";
    const auto spawn_of = [&](Entity entity) { return registry.valid(entity) ? std::to_string(registry.get<Identity>(entity).spawn) : std::string("deleted"); };
    for (const Entity entity : world.spawned) {
        const Identity& identity = registry.get<Identity>(entity);
        out += "entity " + std::to_string(identity.spawn) + " " + kinds[static_cast<int>(identity.kind)] + " #" + std::to_string(identity.map_id) + " '" + identity.name + "' '" +
               identity.prototype + "' at " + bits(registry.get<Position>(entity).value);
        if (identity.mover) out += " class " + std::to_string(static_cast<int>(*identity.mover));
        if (registry.all_of<Selectable>(entity)) out += " selectable";
        if (registry.all_of<Hidden>(entity)) out += " hidden";
        if (registry.all_of<Highlighted>(entity)) out += " highlighted";
        if (registry.all_of<Unplaced>(entity)) out += " unplaced";
        if (const auto* animated = registry.try_get<Animated>(entity)) out += " plays '" + animated->name + "'";
        if (const auto* traits = registry.try_get<Traits>(entity); traits && traits->role >= 0) out += " role " + std::to_string(traits->role);
        if (const auto* traits = registry.try_get<Traits>(entity); traits && traits->tool != Tool::none) out += " tool " + std::to_string(static_cast<int>(traits->tool));
        if (const auto* traits = registry.try_get<Traits>(entity)) {
            for (std::size_t i = 0; i < traits->resistance.size(); ++i) {
                if (traits->resistance_set & (1u << i)) out += " resistance " + std::to_string(i) + " " + bits(traits->resistance[i]);
            }
            if (traits->stabilised) out += " stabilised";
            if (traits->heal_reach) out += " looks for injured within " + bits(*traits->heal_reach);
            if (traits->house != -1) out += " in house #" + std::to_string(traits->house);
            if (traits->ignore_energy > 0) out += " ignores energy " + std::to_string(traits->ignore_energy);
        }
        if (const auto* flags = registry.try_get<Flags>(entity)) {
            out += " flags " + std::string(hex(flags->bits));
            if (flags->uncommandable) out += " not commandable";
        }
        if (const auto* faces = registry.try_get<Faces>(entity)) out += " facing " + bits(faces->value[0]) + " " + bits(faces->value[1]);
        if (const auto* inside = registry.try_get<Inside>(entity)) out += " inside " + spawn_of(inside->vehicle) + (inside->transport ? " transport" : inside->squad ? " squad" : " passenger");
        if (const auto* holding = registry.try_get<Holding>(entity)) out += (holding->arrested ? " leads " : " carries ") + spawn_of(holding->person);
        if (const auto* enclosing = registry.try_get<Enclosing>(entity)) out += " encloses " + spawn_of(enclosing->person);
        if (const auto* hose = registry.try_get<Hose>(entity)) out += " hose " + std::to_string(hose->id) + " to " + spawn_of(hose->other);
        if (const auto* blocking = registry.try_get<Blocking>(entity)) out += " lies on " + spawn_of(blocking->person);
        if (const auto* pulling = registry.try_get<Pulling>(entity)) out += " pulls " + spawn_of(pulling->object);
        if (const auto* train = registry.try_get<Train>(entity)) {
            for (const Waggon& waggon : train->waggons) out += " draws " + spawn_of(waggon.entity) + " gap " + bits(waggon.gap) + (waggon.reversed ? " reversed" : "");
        }
        if (const auto* coupled = registry.try_get<Coupled>(entity)) out += " waggon of " + spawn_of(coupled->train);
        if (const auto* emission = registry.try_get<Emission>(entity)) out += " effect from " + std::to_string(emission->started_ms) + (emission->stopped_ms >= 0 ? " to " + std::to_string(emission->stopped_ms) : "");
        if (const auto* doors = registry.try_get<OpenDoors>(entity)) {
            for (const std::int32_t door : doors->open) out += " door " + std::to_string(door) + " open";
            if (doors->ceiling) out += " ceiling off";
        }
        if (const auto* user_data = registry.try_get<UserData>(entity)) out += " user data " + std::to_string(user_data->value);
        if (const auto* speed = registry.try_get<OwnSpeed>(entity)) out += " own speed " + bits(speed->value);
        if (const auto* lights = registry.try_get<Lights>(entity)) out += std::string(lights->blue ? " blue lights" : "") + (lights->special ? " special lights" : "");
        if (const auto* escape = registry.try_get<EscapePath>(entity)) out += " escape path '" + world.navigation->paths[escape->path].name + "'" + (escape->fleeing ? " fleeing" : "");
        const auto* cabin = registry.try_get<Cabin>(entity);
        if (cabin && cabin->set) out += " seats " + std::to_string(cabin->passenger_seats) + " " + std::to_string(cabin->transport_seats);
        if (cabin && (cabin->destroyed || cabin->energy != cabin->max_energy || cabin->max_energy != Cabin{}.max_energy)) out += " energy " + bits(cabin->energy) + " max " + bits(cabin->max_energy) + (cabin->destroyed ? " destroyed" : "");
        if (cabin && (cabin->smoking || cabin->smoke_level_s != 0)) out += std::string(cabin->smoking ? " smoking" : " not smoking") + " smoke level " + bits(cabin->smoke_level_s);
        if (cabin && cabin->role) out += " vehicle role " + std::to_string(*cabin->role);
        if (const auto* commands = registry.try_get<Commands>(entity)) {
            out += " commands";
            for (const std::string& name : commands->names) out += " '" + name + "'";
            for (const std::string& name : commands->disabled) out += " disabled '" + name + "'";
        }
        out += "\n";
        // A person's injury, treatment and arrest, once anything differs from a whole, free person.
        if (const auto* traits = registry.try_get<Traits>(entity);
            traits && (traits->injured || traits->dead || traits->classified || traits->arrested || traits->life != world.max_life || traits->health != world.max_life)) {
            out += "  condition injured " + std::to_string(traits->injured) + " dead " + std::to_string(traits->dead) + " classified " + std::to_string(traits->classified) + " arrested " + std::to_string(traits->arrested) +
                   " life " + bits(traits->life) + " health " + bits(traits->health) + " drain " + bits(traits->drain) + " gain " + bits(traits->gain) + "\n";
        }
        if (const auto* armed = registry.try_get<Armed>(entity)) {
            out += "  armed reaction " + bits(armed->reaction_range) + " range " + bits(armed->shoot_range) + " spread " + bits(armed->spread) + " power " + bits(armed->shoot_power) +
                   " frequency " + std::to_string(armed->shoot_frequency_ms) + " sight " + bits(armed->sight_angle) + " flee " + bits(armed->civils_flee_range) + " behaviour " + std::to_string(armed->behaviour);
            if (armed->never_resort) out += " never resorts";
            if (armed->shoot_at_psychologist) out += " shoots psychologists";
            if (armed->primary) out += " primary " + spawn_of(*armed->primary);
            if (armed->aiming) out += " aiming";
            if (armed->resort_until_ms >= 0) out += " resorts until " + std::to_string(armed->resort_until_ms);
            out += "\n";
        }

        if (const auto* fire = registry.try_get<Fire>(entity)) {
            for (const FireObject& object : fire->objects) write_fire(out, "  fire " + std::to_string(object.id), object);
        }
        if (const auto* heat = registry.try_get<Heat>(entity); heat && heat->energy != 0) out += "  heat energy " + bits(heat->energy) + "\n";
        if (const auto* falling = registry.try_get<Falling>(entity)) {
            const std::array<float, 4>& turn = falling->rotation;
            out += "  falling turned " + bits(turn[0]) + " " + bits(turn[1]) + " " + bits(turn[2]) + " " + bits(turn[3]) + (falling->frozen ? " frozen\n" : falling->resting ? " resting\n" : "\n");
        }
        if (const auto* settings = registry.try_get<BodySettings>(entity)) {
            out += "  body friction " + (settings->friction ? bits(*settings->friction) : std::string("prototype")) + " response " + bits(settings->response) + " mode " +
                   std::to_string(static_cast<int>(settings->mode)) + "\n";
        }
        if (cabin && std::ranges::any_of(cabin->hoses, [](const std::optional<Entity>& person) { return person.has_value(); })) {
            out += "  connectors";
            for (const std::optional<Entity>& person : cabin->hoses) out += person ? " " + spawn_of(*person) : std::string(" free");
            out += "\n";
        }
        if (cabin && (!cabin->passengers.empty() || !cabin->transports.empty() || !cabin->squad.empty())) {
            out += "  occupants passengers";
            for (const Entity occupant : cabin->passengers) out += " " + spawn_of(occupant);
            out += " transports";
            for (const Entity occupant : cabin->transports) out += " " + spawn_of(occupant);
            if (!cabin->squad.empty()) out += " squad";
            for (const Entity occupant : cabin->squad) out += " " + spawn_of(occupant);
            out += "\n";
        }
        if (const auto* waiting = registry.try_get<Waiting>(entity)) {
            out += "  waiting behind " + (waiting->behind ? spawn_of(*waiting->behind) : std::string("none")) + " since " + std::to_string(waiting->since_ms) + " through";
            for (const Entity other : waiting->through) out += " " + spawn_of(other);
            out += "\n";
        }
        if (const auto* following = registry.try_get<PathFollow>(entity)) {
            out += "  path '" + world.navigation->paths[following->path].name + "'" + (following->reverse ? " reverse" : " forward") + " next " + std::to_string(following->next) + (following->speed > 0 ? " speed " + bits(following->speed) : "") + (following->within >= 0 ? " within " + std::to_string(following->within) : "") +
                   (following->tries > 0 ? " tried " + std::to_string(following->tries) + " at " + bits(following->tried) : "") + "\n";
        }
        if (const auto* actions = registry.try_get<Actions>(entity)) {
            for (const Action& action : actions->queue) {
                out += "  action " + std::to_string(action.id);
                switch (action.type) {
                case Action::Type::move:
                    out += " move to " + bits(action.target) + (action.flag ? " flag true" : " flag false");
                    if (action.door) out += " door " + std::to_string(static_cast<int>(*action.door)) + " of " + spawn_of(action.object);
                    if (action.straight) out += " straight";
                    if (action.home) out += " home";
                    break;
                case Action::Type::wait: out += " wait " + std::to_string(action.remaining_ms); break;
                case Action::Type::execute:
                    out += " execute '" + action.command + "' target " + spawn_of(action.object) + " child " + std::to_string(action.child) + (action.flag ? " flag true" : " flag false");
                    break;
                case Action::Type::delete_owner: out += " delete owner"; break;
                case Action::Type::enter: out += " enter " + spawn_of(action.object); break;
                case Action::Type::leave: out += " leave by " + spawn_of(action.object); break;
                case Action::Type::turn: out += action.to_point ? " turn to " + bits(action.target) : " turn toward " + spawn_of(action.object); break;
                case Action::Type::equip: out += " equip " + std::to_string(static_cast<int>(action.tool)) + " from " + spawn_of(action.object); break;
                case Action::Type::unequip: out += " unequip"; break;
                case Action::Type::heal: out += " heal " + spawn_of(action.object) + (action.flag ? " by itself" : ""); break;
                case Action::Type::lift: out += " lift " + spawn_of(action.object); break;
                case Action::Type::load: out += " load into " + spawn_of(action.object); break;
                case Action::Type::arrest: out += " arrest " + spawn_of(action.object) + (action.flag ? " fight true" : " fight false") + " " + std::to_string(action.remaining_ms); break;
                case Action::Type::use: out += " use " + std::to_string(static_cast<int>(action.tool)) + " on " + spawn_of(action.object) + " " + std::to_string(action.remaining_ms); break;
                case Action::Type::extinguish: out += " extinguish " + spawn_of(action.object) + " energy " + bits(action.energy); break;
                case Action::Type::cool: out += " cool " + spawn_of(action.object); break;
                case Action::Type::show_hide: out += action.flag ? " show" : " hide"; break;
                case Action::Type::put_in_base: out += " put in base"; break;
                case Action::Type::pick_up: out += " pick up " + spawn_of(action.object); break;
                case Action::Type::drop: out += " drop"; break;
                case Action::Type::unload: out += " unload person"; break;
                case Action::Type::check_connector: out += " check connector of " + spawn_of(action.object); break;
                case Action::Type::pull: out += " pull " + spawn_of(action.object); break;
                case Action::Type::stop_pull: out += " stop pulling"; break;
                case Action::Type::use_path:
                    out += " use path '" + action.object_label + "' speed " + bits(action.path_speed) + (action.path_reverse ? " reverse" : " forward") + " next " + std::to_string(action.path_next);
                    break;
                case Action::Type::nop: out += " nothing"; break;
                case Action::Type::interrupt_anim: out += " play '" + action.command + "' " + std::to_string(action.remaining_ms); break;
                case Action::Type::switch_anim: out += " switch to '" + action.command + "'"; break;
                case Action::Type::shoot: out += " shoot " + spawn_of(action.object) + " next " + std::to_string(action.remaining_ms); break;
                case Action::Type::fight: out += " fight " + spawn_of(action.object); break;
                case Action::Type::throw_stone: out += " throw a stone at " + spawn_of(action.object) + " " + std::to_string(action.remaining_ms); break;
                case Action::Type::appear: out += " appear " + bits(action.path_speed); break;
                case Action::Type::press: out += " press " + spawn_of(action.object) + " " + std::to_string(action.remaining_ms); break;
                case Action::Type::enter_house: out += " enter house " + spawn_of(action.object) + " to " + bits(action.target); break;
                case Action::Type::leave_house: out += " leave house " + spawn_of(action.object) + " to " + bits(action.target); break;
                case Action::Type::scout: out += " scout " + spawn_of(action.object) + " " + std::to_string(action.remaining_ms); break;
                case Action::Type::throw_tool: out += " throw at " + bits(action.target) + " " + std::to_string(action.remaining_ms); break;
                case Action::Type::aim: out += " aim"; break;
                case Action::Type::end_aim: out += " end aim"; break;
                case Action::Type::draw: out += action.flag ? " draw" : " put away"; break;
                case Action::Type::move_to_point: out += " move to point " + bits(action.target) + " frame " + spawn_of(action.object) + " speed " + bits(action.speed) + " to " + bits(action.path_speed) + " in " + std::to_string(action.remaining_ms); break;
                }
                if (action.quiet) out += " quiet";
                if (action.started) out += " started " + std::to_string(action.started_ms) + " from " + bits(action.from);
                if (action.route && !action.route->via.empty()) {
                    out += (action.route->by_street ? " street next " : " ground next ") + std::to_string(action.next);
                    for (const Vec3& point : action.route->via) out += " via " + bits(point);
                }
                out += "\n";
            }
        }
    }
    if (world.navigation) {
        for (std::size_t i = 0; i < world.navigation->areas.size(); ++i) {
            const std::int32_t terrain = (*world.terrains)[i];
            out += "area " + std::to_string(i) + " '" + world.navigation->areas[i].name + "' terrain " +
                   (terrain < 0 ? std::string("none") : "'" + world.navigation->rules[static_cast<std::size_t>(terrain)].name + "'") + "\n";
        }
    }
    for (const auto& [name, fire] : world.loose_fires) write_fire(out, "fire object " + std::to_string(fire.id) + " '" + name + "'", fire);
    for (std::size_t i = 0; i < world.triggers.size(); ++i) {
        out += "trigger " + std::to_string(i) + " '" + world.triggers[i].name + (world.triggers[i].active ? "' inside" : "' off inside");
        for (const Entity entity : world.triggers[i].inside) out += " " + spawn_of(entity);
        out += "\n";
    }
    std::vector<const Timer*> timers;
    for (const Timer& timer : world.timers) timers.push_back(&timer);
    std::ranges::sort(timers, {}, &Timer::order);
    for (const Timer* timer : timers) {
        out += "timer " + std::to_string(timer->order) + " '" + timer->name + "' " + (timer->held_ms >= 0 ? "held with " + std::to_string(timer->held_ms) : "due " + std::to_string(timer->due_ms)) + " period " + std::to_string(timer->period_ms) +
               (timer->repeat ? " interval\n" : " single\n");
    }
    // The level, where it differs from a level just loaded, and the action events the mission has
    // yet to hear of.
    const Level& level = world.level;
    for (const Objective& objective : level.objectives) {
        out += "objective '" + objective.name + "' '" + objective.text + "' '" + objective.done_text + (objective.accomplished ? "' accomplished" : "' open") +
               (objective.added ? "\n" : ", never added\n");
    }
    if (level.cutscene) out += "cutscene running\n";
    if (state.hud != HudState{}) out += "HUD shows " + to_text(state.hud) + "\n";
    if (!state.notice.empty()) out += "asks the player '" + state.notice + "'\n";
    if (state.agreed) out += "the player answered yes\n";
    if (state.comments_end_ms > world.now_ms) out += "comments until " + std::to_string(state.comments_end_ms) + "\n";
    // The camera, once anything of it differs from the map's start view.
    if (const SceneCamera& camera = level.camera; camera != SceneCamera{.view = world.start_view}) {
        constexpr const char* bars[]{"hidden", "shown", "closed"};
        out += "camera " + bits(camera.view) + "\n";
        if (camera.end_ms >= 0) {
            out += "camera transition " + std::to_string(camera.start_ms) + " until " + std::to_string(camera.end_ms) + (camera.start_smooth ? " smooth start" : "") +
                   (camera.stop_smooth ? " smooth stop" : "") + "\n";
            out += "camera transition origin " + bits(camera.from) + "\n";
            out += "camera transition goal " + bits(camera.to) + "\n";
        }
        out += "camera before cutscene " + bits(camera.before_cutscene) + "\n";
        out += "camera bars " + std::string(bars[static_cast<int>(camera.bars)]) + " since " + std::to_string(camera.bars_ms) + " over " + bits(camera.bars_s) + " black " +
               bits(camera.black_s) + "\n";
        out += std::string("camera player") + (camera.moves ? " moves" : "") + (camera.zooms ? " zooms" : "") + (camera.rotates ? " rotates" : "") +
               (camera.entry_point ? " entry point" : "") + "\n";
    }
    if (level.rain != Level{}.rain || !level.rain_visible) out += "rain " + bits(level.rain) + (level.rain_visible ? " shown\n" : " hidden\n");
    if (level.update_on_pause) out += "mission updates on pause\n";
    for (std::size_t i = 0; i < level.weather.size(); ++i) {
        if (level.weather[i] != 0 || level.weather_hidden[i]) out += "weather " + std::to_string(i) + " " + bits(level.weather[i]) + (level.weather_hidden[i] ? " hidden\n" : " shown\n");
    }
    if (!level.minimap.empty()) out += "minimap '" + level.minimap + "'\n";
    if (level.day_set_ms != 0 || level.time_speed != 0) out += "day clock " + bits(level.day_s) + " since " + std::to_string(level.day_set_ms) + " speed " + bits(level.time_speed) + "\n";
    for (const auto& [name, value] : level.counters) out += "counter '" + name + "' " + std::to_string(value) + "\n";
    if (level.countdown_end_ms >= 0) out += "countdown ends " + std::to_string(level.countdown_end_ms) + "\n";
    if (level.rand_state != 1) out += "rand state " + std::to_string(level.rand_state) + "\n";
    if (level.path_rand_state != 1) out += "path rand state " + std::to_string(level.path_rand_state) + "\n";
    for (std::size_t i = 0; i < level.waiting_points.size(); ++i) {
        const WaitingPoint& point = level.waiting_points[i];
        if (!point.active || point.taken_until_ms > 0) out += "waiting point " + std::to_string(i) + (point.active ? "" : " inactive") + " taken until " + std::to_string(point.taken_until_ms) + "\n";
    }
    for (const auto& [path, deletes] : level.path_deletes) out += "path " + std::to_string(path) + (deletes ? " deletes at end\n" : " keeps at end\n");
    for (std::size_t i = 0; i < level.injuries.size(); ++i) {
        if (level.injuries[i] != 0 || level.deaths[i] != 0) out += "harm role " + std::to_string(i) + " injuries " + std::to_string(level.injuries[i]) + " deaths " + std::to_string(level.deaths[i]) + "\n";
    }
    constexpr const char* happened[]{"started", "finished", "aborted"};
    for (const ActionEvent& event : world.action_events) {
        out += "action event " + std::string(happened[static_cast<int>(event.what)]) + " " + spawn_of(event.owner) + " action " + std::to_string(event.action.id) + " object #" +
               std::to_string(event.object_id) + "\n";
    }
    out += "selection";
    for (const Entity entity : world.selection) out += " " + spawn_of(entity);
    out += world.objects_selectable ? "\n" : " objects not selectable\n";
    for (const State::Order& order : state.pending) {
        if (order.view || order.enters) {
            out += "pending " + std::to_string(order.due_ms) + (order.view ? " view " + bits(*order.view) : std::string(" jump to the entry point")) + "\n";
            continue;
        }
        if (order.selects) {
            out += "pending " + std::to_string(order.due_ms) + " select";
            for (const std::string& name : order.names) out += " '" + name + "'";
            out += "\n";
            continue;
        }
        if (order.call != 0 || order.cancels != 0) {
            out += "pending " + std::to_string(order.due_ms) + (order.cancels != 0 ? " cancel of call " : order.arrives ? " arrival of call " : " call ") +
                   std::to_string(order.call + order.cancels) + "\n";
            continue;
        }
        // A caller or target not yet looked up is written by its name.
        const std::string caller = order.to_selection ? std::string("selection") : !order.caller_name.empty() ? "'" + order.caller_name + "'" : spawn_of(order.caller);
        const std::string target = !order.target_name.empty() ? "'" + order.target_name + "'" : spawn_of(order.target);
        if (order.homes || order.clears || order.burns || order.toggles_lights) {
            out += "pending " + std::to_string(order.due_ms) + (order.homes ? " home " : order.burns ? " burn " : order.toggles_lights ? " blue lights " : " cancel ") + caller + "\n";
            continue;
        }
        out += "pending " + std::to_string(order.due_ms) + " '" + order.command + "' caller " + caller;
        out += order.point ? " at " + bits(*order.point) : " target " + target;
        out += "\n";
    }
    constexpr const char* stages[]{"ordered", "refused", "travelling", "arrived", "cancelled"};
    for (const State::Call& call : state.calls) {
        out += "call " + std::to_string(call.number) + " '" + call.unit + "' " + stages[static_cast<int>(call.stage)] + " to " + bits(call.target) + " charged " +
               std::to_string(call.charged) + " arrives " + std::to_string(call.arrives_ms) + " vehicle " +
               (call.stage == State::Call::Stage::arrived ? spawn_of(call.vehicle) : std::string("none")) + "\n";
    }
    if (state.generator) out += capture_freeplay(world, *state.generator);
    for (std::size_t i = 0; i < state.commands.size(); ++i) {
        const Command& command = state.commands[i];
        out += "command " + std::to_string(i) + " '" + command.name + "' load " + std::to_string(command.load + 1) + " targets " + std::to_string(command.valid_targets) +
               " priority " + std::to_string(command.priority) + "\n";
    }
    if (state.mission) {
        constexpr const char* outcomes[]{"", " succeeded", " failed"};
        out += "mission load " + std::to_string(*state.mission + 1) + " '" + state.mission_object + "'" + outcomes[static_cast<int>(state.outcome)] +
               (state.score ? " score " + std::to_string(*state.score) : "") + "\n";
    }
    for (std::size_t i = 0; i < state.loads.size(); ++i) {
        out += "load " + std::to_string(i + 1) + " '" + state.loads[i].logical + "' root " + std::to_string(state.loads[i].root) + "\n";
        for (const auto& [name, value] : state.loads[i].module->variables()) {
            out += "  " + name + " = ";
            state.write(out, value);
            out += "\n";
        }
    }
    return out;
}

namespace {
template <typename To, typename From, std::size_t... i>
void move_each(To to, From from, std::index_sequence<i...>) {
    ((std::get<i>(to) = std::move(std::get<i>(from))), ...);
}
}

std::uint64_t Session::State::file_digest(std::string_view logical) const {
    std::filesystem::path file;
    try {
        file = content::find_logical(roots, logical);
    } catch (const content::Error&) {
        return 0;
    }
    const std::vector<std::byte> bytes = content::read_file(file);
    return digest({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
}

std::uint64_t Session::State::host_digest() const {
    std::string names;
    for (TypeId id = 1; host.type_name(id) != "?"; ++id) names += host.type_name(id) + "\n";
    return digest(names);
}

// A save is made between ticks, where only the world's and the session's own state is in flight.
std::optional<std::string> Session::State::save_refusal() const {
    if (running > 0 || unload_asked) return "a script is running, and a save holds no script's call stack";
    if (click) return "a command is being issued, which a save does not hold";
    return world_refusal(world);
}

std::string Session::State::save() {
    if (const std::optional<std::string> why = save_refusal()) throw std::runtime_error("the session cannot be saved now: " + *why);
    // Every variable of every load as it stands. A mission's SerializeTo and SerializeFrom are not
    // called: they choose among variables the image holds anyway, and mission 01's SerializeFrom
    // sets mLastPlankHintTime from System::GetTickCount, wall time, which a resumed run must not
    // depend on. Whether the original calls them when it saves and loads is probe 57's.
    script::Image image;
    if (runtime) {
        std::vector<const script::Module*> modules;
        for (const Load& load : loads) modules.push_back(load.module.get());
        try {
            image = runtime->image(modules);
        } catch (const content::Error& error) {
            throw std::runtime_error("the session cannot be saved now: " + std::string(error.what()));
        }
    }
    Archive a;
    // What the save was made from, which resume checks: the map and the script files by digest,
    // and the host's types, whose identifiers script values hold. The roots are for messages.
    std::string map = map_name;
    std::uint64_t map_sum = file_digest(map_name), host_sum = host_digest();
    std::vector<std::string> root_names;
    for (const std::filesystem::path& root : roots) {
        const std::u8string name = root.generic_u8string();
        root_names.emplace_back(reinterpret_cast<const char*>(name.data()), name.size());
    }
    std::vector<std::tuple<std::string, std::uint64_t, std::uint64_t>> saved_loads;
    for (const Load& load : loads) saved_loads.emplace_back(load.logical, load.root, file_digest(load.logical));
    fields(a, map, map_sum, host_sum, root_names, saved_loads);
    io_world(a, world);
    std::optional<CollisionState> collision;
    if (world.collision) collision = world.collision->state();
    io(a, collision);
    std::apply([&](auto&... member) { fields(a, member...); }, saved_fields());
    std::map<std::string, Marks> marks;
    for (const auto& [logical, read] : prototypes) marks.emplace(logical, Marks{read.told_commands, read.told_class, read.told_boxes, read.told_physics, read.told_fire, read.shape});
    io(a, marks);
    io(a, image);
    return seal(a.take());
}

Session::State::Decoded Session::State::decode(std::string_view bytes, std::string_view name) {
    Archive a(unseal(bytes, name), std::string(name));
    Decoded decoded;
    fields(a, decoded.map, decoded.map_digest, decoded.host_digest, decoded.roots, decoded.loads);
    State& saved = *decoded.state;
    World& world = saved.world;
    io_world(a, world);
    io(a, decoded.collision);
    const std::size_t entities = a.entities.size();
    std::apply([&](auto&... member) { fields(a, member...); }, saved.saved_fields());
    io(a, decoded.marks);
    io(a, decoded.image);
    a.finish();

    // What refers to what else the save holds.
    const Registry& registry = world.registry;
    const std::uint64_t slots = registry.storage<Entity>()->size();
    for (std::size_t i = entities; i < a.entities.size(); ++i) {
        if ((static_cast<std::uint64_t>(a.entities[i]) & 0xffffffffu) >= slots && a.entities[i] != Entity{}) a.fail("entity identifier " + std::to_string(static_cast<std::uint64_t>(a.entities[i])) + " names no slot");
    }
    if (decoded.image.modules.size() != decoded.loads.size()) a.fail("it holds the variables of " + std::to_string(decoded.image.modules.size()) + " files and loads " + std::to_string(decoded.loads.size()));
    for (const script::Image::Store& store : decoded.image.stores) {
        if (store.module && *store.module >= decoded.loads.size()) a.fail("a script variable holds a class of load " + std::to_string(*store.module) + " of " + std::to_string(decoded.loads.size()));
    }
    if (saved.mission && *saved.mission >= decoded.loads.size()) a.fail("the mission is load " + std::to_string(*saved.mission) + " of " + std::to_string(decoded.loads.size()));
    for (const Command& command : saved.commands) {
        if (command.load >= decoded.loads.size()) a.fail("command " + command.name + " is of load " + std::to_string(command.load) + " of " + std::to_string(decoded.loads.size()));
    }
    for (const auto& [command, index] : saved.by_name) {
        if (index >= saved.commands.size()) a.fail("command name " + command + " names command " + std::to_string(index) + " of " + std::to_string(saved.commands.size()));
    }
    const std::size_t shapes = decoded.collision ? decoded.collision->shapes.size() : 0;
    const auto shape = [&](const std::optional<std::uint32_t>& index, const std::string& what) {
        if (index && *index >= shapes) a.fail(what + " has shape " + std::to_string(*index) + " of " + std::to_string(shapes));
    };
    shape(saved.person_shape, "persons' bodies");
    shape(saved.vehicle_shape, "vehicles' bodies");
    for (const auto& [logical, marks] : decoded.marks) shape(marks.shape, "prototype " + logical);
    // Each body is an entity's and each entity's body is in the collision world, the ground apart.
    std::map<std::uint32_t, const CollisionState::Body*> bodies;
    if (decoded.collision) {
        for (const CollisionState::Body& body : decoded.collision->bodies) {
            bodies.emplace(body.id, &body);
            const auto entity = static_cast<Entity>(body.entity);
            if (!registry.valid(entity) || !registry.all_of<Body>(entity) || registry.get<Body>(entity).id != body.id) a.fail("body " + std::to_string(body.id) + " is no entity's");
        }
    }
    for (const Entity entity : world.spawned) {
        const Body* body = registry.try_get<Body>(entity);
        if (!body) continue;
        const auto found = bodies.find(body->id);
        if (found == bodies.end() || found->second->shape != body->shape) a.fail("entity " + std::to_string(static_cast<std::uint64_t>(entity)) + " has a body the collision world does not");
    }
    for (const FireRef& ref : saved.fire_refs) {
        const Fire* fire = ref.loose ? nullptr : registry.valid(ref.entity) ? registry.try_get<Fire>(ref.entity) : nullptr;
        if ((ref.loose && ref.index >= world.loose_fires.size()) || (fire && ref.index >= fire->objects.size())) a.fail("a fire object named by scripts is not there");
    }
    return decoded;
}

void Session::State::restore(Decoded&& decoded, std::string_view name) {
    const auto fail = [&](const std::string& what) { return content::Error("save " + std::string(name) + ": " + what); };
    if (decoded.map_digest != file_digest(map_name)) throw fail("the map " + map_name + " differs from the one it was made on");
    if (decoded.host_digest != host_digest()) throw fail("it was made by a build whose scripts see other types");
    for (const auto& [logical, root, sum] : decoded.loads) {
        Load* loaded = nullptr;
        guarded([&] { loaded = &load(logical); });
        if (loaded->root != root || file_digest(logical) != sum) throw fail(logical + " differs from the file it was made with");
    }
    if (runtime) {
        std::vector<script::Module*> modules;
        for (Load& load : loads) modules.push_back(load.module.get());
        try {
            runtime->restore(modules, decoded.image);
        } catch (const content::Error& error) {
            throw fail("its script variables: " + std::string(error.what()));
        }
    }
    State& saved = *decoded.state;
    if (saved.world.triggers.size() != world.triggers.size()) throw fail("it holds " + std::to_string(saved.world.triggers.size()) + " triggers and the map " + std::to_string(world.triggers.size()));
    adopt(world, std::move(saved.world));
    if (decoded.collision.has_value() != (world.collision != nullptr)) throw fail(decoded.collision ? "it holds bodies and the map has no collision world" : "it holds no bodies and the map has a collision world");
    if (decoded.collision) {
        try {
            world.collision->restore(*decoded.collision);
        } catch (const std::runtime_error& error) {
            throw fail(error.what());
        }
    }
    auto to = saved_fields();
    move_each(to, saved.saved_fields(), std::make_index_sequence<std::tuple_size_v<decltype(to)>>{});
    fire_ref_index.clear();
    for (std::size_t i = 0; i < fire_refs.size(); ++i) fire_ref_index.emplace(std::tuple(static_cast<std::uint64_t>(fire_refs[i].entity), fire_refs[i].index, fire_refs[i].loose), static_cast<std::uint32_t>(i));
    for (const auto& [logical, marks] : decoded.marks) {
        Prototype& read = prototype_of(logical);
        read.told_commands = marks.commands;
        read.told_class = marks.class_;
        read.told_boxes = marks.boxes;
        read.told_physics = marks.physics;
        read.told_fire = marks.fire;
        read.shape = marks.shape;
    }
    std::erase_if(prototypes, [&](const auto& entry) { return !decoded.marks.contains(entry.first); });
    // A route the job had found when the save was made, as a job already done.
    for (const Entity entity : world.spawned) {
        if (auto* actions = world.registry.try_get<Actions>(entity)) {
            for (Action& action : actions->queue) {
                if (action.requested) action.requested->job = world.jobs->submit([] {});
            }
        }
    }
    world.trace.clear();
    presented.clear();
}

std::string Session::save() { return state_->save(); }

std::unique_ptr<Session> Session::resume(std::vector<std::filesystem::path> roots, const content::E4mMap& map, std::string_view map_name, std::string_view bytes,
                                         std::string_view name, jobs::Scheduler* jobs) {
    State::Decoded decoded = State::decode(bytes, name);
    if (decoded.map != map_name) throw content::Error("save " + std::string(name) + " was made on " + decoded.map + ", not " + std::string(map_name));
    auto session = std::make_unique<Session>(std::move(roots), map, map_name, jobs);
    session->state_->restore(std::move(decoded), name);
    return session;
}

void Session::check_save(std::string_view bytes, std::string_view name) { State::decode(bytes, name); }

std::string Session::saved_map(std::string_view bytes, std::string_view name) {
    Archive a(unseal(bytes, name), std::string(name));
    std::string map;
    io(a, map);
    return map;
}

std::uint64_t digest(std::string_view bytes) {
    std::uint64_t hash = 0xcbf29ce484222325u;
    for (const char c : bytes) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 0x100000001b3u;
    }
    return hash;
}

namespace {
// A capture line's words, a quoted name kept whole with any spaces in it.
std::vector<std::string_view> words(std::string_view line) {
    std::vector<std::string_view> out;
    for (std::size_t i = 0; i < line.size();) {
        if (line[i] == ' ') {
            ++i;
            continue;
        }
        std::size_t end = i;
        if (line[i] == '\'') end = std::min(line.find('\'', i + 1), line.size() - 1) + 1;
        end = std::min(line.find(' ', end), line.size());
        out.push_back(line.substr(i, end - i));
        i = end;
    }
    return out;
}

// The value of a float or double written as its bits, and what follows them, such as ',' or '}'.
std::optional<double> written(std::string_view word, std::string_view& rest) {
    std::size_t digits = 0;
    while (digits < word.size() && std::isxdigit(static_cast<unsigned char>(word[digits]))) ++digits;
    rest = word.substr(digits);
    if (digits == 8) {
        std::uint32_t value = 0;
        std::from_chars(word.data(), word.data() + 8, value, 16);
        return std::bit_cast<float>(value);
    }
    if (digits == 16) {
        std::uint64_t value = 0;
        std::from_chars(word.data(), word.data() + 16, value, 16);
        return std::bit_cast<double>(value);
    }
    return std::nullopt;
}

std::string compare_line(std::string_view a, std::string_view b) {
    const std::string differ = "'" + std::string(a) + "' against '" + std::string(b) + "'";
    const std::vector<std::string_view> x = words(a), y = words(b);
    if (x.size() != y.size()) return differ;
    int floats = 0;  // How many of the next words are floats written as bits.
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (floats > 0) {
            --floats;
            std::string_view x_rest, y_rest;
            const std::optional<double> u = written(x[i], x_rest), v = written(y[i], y_rest);
            if (u && v && x_rest == y_rest) {
                if (x[i] != y[i] && !(std::abs(*u - *v) <= position_tolerance)) return differ + ": " + number(*u) + " and " + number(*v) + " differ by more than " + number(position_tolerance);
                continue;
            }
        }
        if (x[i] != y[i]) return differ;
        std::string_view word = x[i];
        while (!word.empty() && (word.front() == '{' || word.front() == '[')) word.remove_prefix(1);
        if (word == "at" || word == "to" || word == "from" || word == "via") floats = 3;
        else if (word == "speeds" || word == "facing") floats = 2;
        else if (word == "float" || word == "double" || word == "life" || word == "health" || word == "drain" || word == "gain" || word == "energy" || word == "max" ||
                 word == "temperature") floats = 1;
    }
    return {};
}
}

std::string compare_captures(std::string_view expected, std::string_view actual) {
    for (std::size_t line = 1; !expected.empty() || !actual.empty(); ++line) {
        const std::size_t a = std::min(expected.find('\n'), expected.size()), b = std::min(actual.find('\n'), actual.size());
        if (const std::string why = compare_line(expected.substr(0, a), actual.substr(0, b)); !why.empty()) return "line " + std::to_string(line) + ": " + why;
        expected.remove_prefix(std::min(a + 1, expected.size()));
        actual.remove_prefix(std::min(b + 1, actual.size()));
    }
    return {};
}
}
