#pragma once
#include "content/e4m.hpp"
#include "game/world.hpp"
#include <functional>
#include <string>

// Armed persons: shooting, the gangsters' behaviours, resorting, aiming and drawing a pistol.
// T08's gangster block in plan/TASKS.md and the third probe run in inventory section 8 give the
// evidence. No installed file says how often a shot hits, what a shot does beyond the shoot power
// or what makes a person resort, and the run showed none of it; each is the simplest choice,
// marked in the comments below.
namespace game {
// Map units in one unit of the scripts' and the map's ranges: d01's machine gunner sets
// SetShootRange(MG_SHOOTER_ACTION_RANGE / 50.f) for a range of 500 map units.
inline constexpr float range_unit = 50;
// How long a person resorts after what made it resort (chosen without evidence, probe 49).
inline constexpr std::int64_t resort_ms = 5000;

// The scripts' BEHAVIOUR_ names, whose values are their index here. The gangsters' ten come first,
// in the order of the traits dialog's box ("Attack All", "Attack Action Force", "Guard Hostage",
// "Guard Passage", "Civil armed", "Civil unarmed", "Throw stones", "Fistfight", "Attack squad
// smart", "Throw molotov"), which the map's behaviour index counts: in the third probe run
// SetBehaviour took 0 to 9 and GetBehaviour gave them back, 6 threw stones, 7 fought with its fists,
// 4 and 5 did nothing, and 0 to 3 and 8 shot. The other values are this host's own.
inline constexpr const char* behaviour_names[]{
    "BEHAVIOUR_GANGSTER_ATTACKALL",   "BEHAVIOUR_GANGSTER_ATTACKSQUAD",   "BEHAVIOUR_GANGSTER_GUARDHOSTAGE",     "BEHAVIOUR_GANGSTER_GUARDPASSAGE",
    "BEHAVIOUR_GANGSTER_CIVILARMED",  "BEHAVIOUR_GANGSTER_CIVILUNARMED",  "BEHAVIOUR_GANGSTER_THROWSTONES",      "BEHAVIOUR_GANGSTER_FISTFIGHT",
    "BEHAVIOUR_GANGSTER_ATTACKSQUAD_SMART", "BEHAVIOUR_GANGSTER_THROWMOLOTOV", "BEHAVIOUR_ANIMAL_ATTACKINGWOLF", "BEHAVIOUR_ANIMAL_COW",
    "BEHAVIOUR_ANIMAL_DEER",          "BEHAVIOUR_ANIMAL_HORSE",           "BEHAVIOUR_ANIMAL_POLARBEAR",          "BEHAVIOUR_ANIMAL_SHEEP",
    "BEHAVIOUR_ANIMAL_WOLF",          "BEHAVIOUR_CIVILIAN_GAZER",         "BEHAVIOUR_CIVILIAN_HOSTAGE",          "BEHAVIOUR_CIVILIAN_NORMAL",
    "BEHAVIOUR_CIVILIAN_PANIC",       "BEHAVIOUR_SQUAD_FIREFIGHTER",      "BEHAVIOUR_SQUAD_POLICE",              "BEHAVIOUR_SQUAD_RESCUE",
    "BEHAVIOUR_SQUAD_THW"};
enum Behaviour : std::int32_t { attack_all, attack_squad, guard_hostage, guard_passage, civil_armed, civil_unarmed, throw_stones, fist_fight, attack_squad_smart, throw_molotov, gangster_behaviours };
// Whether this host carries out a behaviour: the gangsters' ten. Setting another fails. Throwing
// molotovs does nothing, as in the third probe run.
bool behaviour_supported(std::int32_t behaviour);
// A person's behaviour: what a script set, else what the map's gangster box gives; for a gangster
// with neither attack_squad, as for one a script made in the third probe run. None for others.
std::optional<std::int32_t> behaviour_of(const World& world, Entity person);

// A gangster's settings as the map gives them.
Armed armed_of(const content::E4mGangster& block);
// A person's Armed, given the defaults first if it has none; touched for the callback running.
Armed& arm(World& world, Entity person);

// Why a person cannot attack now, or nothing: it must be alive, uninjured, not arrested, held by
// no one and outside any vehicle; and to shoot, hold a pistol or a rifle.
std::string attack_refusal(const World& world, Entity attacker);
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
// A fight with the fists, within twice fight_reach of its object: each tick the object loses 0 to 4
// health, and one with nothing to do fights back. It ends when either can fight no more or they are
// apart. In the third probe run a gangster and a policeman lost 2 a tick each until, 490 ticks on,
// the policeman was injured.
inline constexpr double fight_reach = 50;
bool start_fight(World& world, Entity fighter, Action& action);
bool fight_done(World& world, Entity fighter, Action& action);

// Whether a person resorts now: it was shot at, or is a civilian within an attacking gangster's
// civils flee range, within resort_ms (chosen without evidence, probe 49). Only IsResorting reads
// it.
bool resorting(const World& world, Entity person);

// One step of the gangsters, after the tick's actions (session.cpp states where), in spawn order.
// Every fifth tick one that attacks (behaviour_of), has no action and could attack picks its
// primary target if that can be attacked and is in reach, else the nearest such person (ties in
// spawn order): one of the squad, or with ATTACKALL also a civilian; a psychologist only if it
// shoots at psychologists (the choice of target is chosen, probe 49).
// - A shooter reaches its shoot range and shoots, after drawing a pistol if it holds no weapon. The
//   sight angle is not read, and guards and the smart form attack as the others (chosen).
// - A stone thrower reaches its reaction range. It turns, throws for 68 ticks and waits 139; the
//   target loses 10 health when the stone is thrown.
// - A fist fighter goes to where its target stands, from its reaction range, and fights it once
//   within fight_reach.
// Stones, fists, the draw and the fifth tick are as in the third probe run, where the shots of
// gangsters that scripts had made all came to nothing, for a reason not found. Then each civilian
// within the civils flee range of an attacking gangster resorts (chosen, probe 49).
void gangster_step(World& world, const std::function<bool(Entity)>& psychologist);
}
