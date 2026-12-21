#pragma once
#include "content/e4m.hpp"
#include "game/world.hpp"
#include <functional>
#include <string>

// Armed persons: shooting, the gangsters' behaviours, resorting, aiming and drawing a pistol.
// T08's gangster block in plan/TASKS.md gives the evidence. No installed file says how often a
// shot hits, what a shot does beyond the shoot power, when a gangster opens fire or what makes a
// person resort; each of those is the simplest choice, marked in the comments below, and
// inventory section 8 asks it of the original (probe 49).
namespace game {
// Map units in one unit of the scripts' and the map's ranges: d01's machine gunner sets
// SetShootRange(MG_SHOOTER_ACTION_RANGE / 50.f) for a range of 500 map units.
inline constexpr float range_unit = 50;
// How long a person resorts after what made it resort (chosen without evidence, probe 49).
inline constexpr std::int64_t resort_ms = 5000;

// The scripts' BEHAVIOUR_ names. Their values are this host's own, the index here, as the
// scripts use them only as names and no file ties them to the map's behaviour index.
inline constexpr const char* behaviour_names[]{
    "BEHAVIOUR_ANIMAL_ATTACKINGWOLF", "BEHAVIOUR_ANIMAL_COW",          "BEHAVIOUR_ANIMAL_DEER",         "BEHAVIOUR_ANIMAL_HORSE",
    "BEHAVIOUR_ANIMAL_POLARBEAR",     "BEHAVIOUR_ANIMAL_SHEEP",        "BEHAVIOUR_ANIMAL_WOLF",         "BEHAVIOUR_CIVILIAN_GAZER",
    "BEHAVIOUR_CIVILIAN_HOSTAGE",     "BEHAVIOUR_CIVILIAN_NORMAL",     "BEHAVIOUR_CIVILIAN_PANIC",      "BEHAVIOUR_GANGSTER_ATTACKALL",
    "BEHAVIOUR_GANGSTER_ATTACKSQUAD", "BEHAVIOUR_GANGSTER_ATTACKSQUAD_SMART", "BEHAVIOUR_GANGSTER_CIVILARMED", "BEHAVIOUR_GANGSTER_CIVILUNARMED",
    "BEHAVIOUR_GANGSTER_FISTFIGHT",   "BEHAVIOUR_GANGSTER_GUARDHOSTAGE", "BEHAVIOUR_GANGSTER_GUARDPASSAGE", "BEHAVIOUR_GANGSTER_THROWMOLOTOV",
    "BEHAVIOUR_GANGSTER_THROWSTONES", "BEHAVIOUR_SQUAD_FIREFIGHTER",   "BEHAVIOUR_SQUAD_POLICE",        "BEHAVIOUR_SQUAD_RESCUE",
    "BEHAVIOUR_SQUAD_THW"};
// Whether this host carries out a behaviour: the gangsters' attacking ones and their two civil
// ones, which attack no one. Setting another fails.
bool behaviour_supported(std::int32_t behaviour);

// A gangster's settings as the map gives them.
Armed armed_of(const content::E4mGangster& block);
// The BEHAVIOUR_ value of the map's behaviour index, the place of the box's item, or none past
// the ten items. Em4.exe holds the box's ten labels together, as it holds the
// BEHAVIOUR_GANGSTER_ names, both in one order; the index counts them from the end of it: 0
// "Attack All", 1 "Attack Action Force", 2 "Guard Hostage", 3 "Guard Passage", 4 "Civil armed",
// 5 "Civil unarmed", 6 "Throw stones", 7 "Fistfight", 8 "Attack squad smart", 9 "Throw
// molotov". Mission 10 bears out 5: its factory owner, index 5, is taken for
// BEHAVIOUR_GANGSTER_CIVILUNARMED before any script sets it. Counting from the start would make
// it "Civil armed". The rest is the strings' order alone (chosen, probe 49).
std::optional<std::int32_t> behaviour_of_map_index(std::uint32_t index);
// A person's Armed, given the defaults first if it has none; touched for the callback running.
Armed& arm(World& world, Entity person);

// Why a person cannot shoot now, or nothing: it must hold a pistol or a rifle, be alive,
// uninjured, not arrested, held by no one and outside any vehicle.
std::string shoot_refusal(const World& world, Entity shooter);
// Why a person cannot be shot at, or nothing: it must be alive, uninjured, a person, and outside
// any vehicle.
std::string target_refusal(const World& world, Entity target, std::string_view shown);

// Shooting. A shoot action starts if neither refusal above holds, traced otherwise, and ends at
// once. Its first shot falls at the next tick, then one every shoot frequency, until either
// refusal holds, traced. Every shot hits (spread is not read) and takes the shoot power, less
// the INJUREREASON_SHOT resistance a script gave the target, from its health (hurt), whatever the
// distance; the target then resorts unless it never resorts, and the shot is recorded for the
// mission's OnHit (World::hits). All chosen without evidence (probe 49).
bool start_shooting(World& world, Entity shooter, Action& action);
bool shooting_done(World& world, Entity shooter, Action& action);
// Ends an aim, end_aim or draw action: aim sets a rifleman aiming and end_aim stops it; draw with
// flag set gives a person holding nothing a pistol, and with flag unset puts its pistol away.
// Anything else is traced and changes nothing.
void handle_weapon(World& world, Entity person, const Action& action);

// Whether a person resorts now: it was shot at, or is a civilian within an attacking gangster's
// civils flee range, within resort_ms (chosen without evidence, probe 49). Only IsResorting reads
// it.
bool resorting(const World& world, Entity person);

// One step of the armed persons, after the tick's actions (session.cpp states where), in spawn
// order. A person whose script behaviour is BEHAVIOUR_GANGSTER_ATTACKSQUAD, _ATTACKSQUAD_SMART or
// _ATTACKALL, that has no action and could shoot, shoots at its primary target if that can be
// shot at and stands within its shoot range, else at the nearest such person within it (ties in
// spawn order): one of the squad, or with ATTACKALL also a civilian; a psychologist only if it
// shoots at psychologists. Reaction range, sight angle and the map's behaviour index are not
// read, and the smart form attacks as the other. Then each civilian within the civils flee range
// of an attacking gangster that could shoot resorts. Started actions are settled. All chosen
// without evidence (probe 49).
void gangster_step(World& world, const std::function<bool(Entity)>& psychologist);
}
