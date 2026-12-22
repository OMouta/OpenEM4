#pragma once
#include "content/units.hpp"
#include "game/world.hpp"
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// Freeplay events (T09 item 2), started at the tick boundary by a session the harness asks for
// them. T09's freeplay block in plan/TASKS.md gives the evidence: the parameter files time and
// weigh each event class Em4.exe names, Lang/en/events.xml says what ends each, and
// freeplayparameters.xml scores it. Of the 31 events of Data's endless file this world carries
// nine: six that injure a person, a random fire, a dropped cigarette and the earthquake. The
// others need what this world does not carry (weather, towing, the crimes' choreography) and are
// not generated. Every rule the files do not give is marked with its probe (probe 55).
namespace game {
// What an event does on the map.
enum class EventShape : std::uint8_t {
    casualty,     // Injures one bystander: a fall, shock, circulatory collapse, food poisoning, heart attack or stroke.
    fire,         // Sets an object or house burning (EFPRandomFire).
    dropped_fire, // Sets burning an object near a bystander (EFPEventCigarette).
    earthquake,   // Sets houses burning and injures bystanders (EFPEarthquake).
};

// An event this world generates, as the parameter file names it, with how often it comes: its
// AverageFrequency, "average number of events per 10 minutes", times GlobalEventFrequencyFactor,
// in thousandths, so that the draws are whole numbers. Its points are Score<name> of
// freeplayparameters.xml, the name without EFPEvent or EFP, and Score<name>NoHouses where the
// file gives one, for an incident in which no house burned.
struct EventKind {
    std::string name;
    EventShape shape = EventShape::casualty;
    std::int64_t weight = 0;
    std::int64_t points = 0, points_no_houses = 0;
    std::uint32_t started = 0, solved = 0, failed = 0, unplaced = 0;
};

// An event on the map: the objects it set burning or that caught from them, and the persons it
// injured that are still to be carried off.
struct Incident {
    std::uint32_t number = 0;  // From 1, in the order started.
    std::size_t kind = 0;      // Into Freeplay::kinds.
    std::int64_t started_ms = 0;
    std::vector<Entity> burning, casualties;
    bool houses = false;  // Whether a house burned in it.
};

struct Freeplay {
    std::vector<EventKind> kinds;  // In the parameter file's order.
    std::vector<std::string> not_generated;  // The file's other events, enabled or not.
    std::int64_t weight = 0;  // Of all kinds.
    std::int64_t gap_ms = 0;  // MinDurationBetweenEvents.
    std::int64_t boost = 1;   // InitialEventFrequencyBoost, on the first event's draws.
    // EFPEventCigarette's MaxDropDistance, in map units.
    float drop_reach = 0;
    // EFPEarthquake's AverageNumberOfBurningHouses and AverageNumberOfInjuredPersons, in thousandths.
    std::int64_t quake_houses = 0, quake_persons = 0;
    std::int64_t next_ms = 0;  // The earliest the next event may start.
    bool first = true;         // No event has been drawn yet.
    std::uint32_t next_number = 1;
    std::vector<Incident> incidents;  // Running, in the order started.
    std::int64_t points = 0;
    // The subsidy, Earnings, paid each noon of the day clock, as the original paid it in the third
    // probe run (inventory section 8), and MaxBudget, taken for what it fills the money up to at most
    // (chosen).
    std::int64_t earnings = 0, max_budget = 0;
};

// The events a parameter file enables, timed from now. scores is freeplayparameters.xml.
Freeplay make_freeplay(const World& world, const content::FreeplayParameters& parameters, const content::FreeplayParameters& scores);

// A tick's freeplay step, at the end of the tick boundary: incidents take in what caught fire from
// them this tick (fires, the fire step's events), end, a new event may start, and at noon the
// subsidy is paid.
void freeplay_step(World& world, Freeplay& freeplay, std::span<const FireEvent> fires);

// A person leaving the map in a vehicle that returned to base: a casualty alive is carried off.
void carried_off(World& world, Freeplay& freeplay, Entity person);

// The capture's lines for freeplay: the generator's state, each kind's counts and each incident.
std::string capture_freeplay(const World& world, const Freeplay& freeplay);
}
