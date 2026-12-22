#pragma once
#include "content/files.hpp"
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace content {
// What a unit is in the missions one block of its file names. Each root's Units directory holds a
// unit.xml per unit, under Vehicles, Personnel and Equipment, then a group and a folder; the
// original reads Data's and the mod's (the EngineProbe trace), and LA Mod gives its prices.
struct UnitOffer {
    // Mission indexes as Specs/campaign.xml numbers them: 1 to 20, 21 the tutorial, 23 to 25 the
    // Deluxe missions, 26 on LA Mod's. 22 is in every freeplay block that offers the unit in
    // freeplay and in no campaign list, so it is read as freeplay.
    std::vector<std::uint32_t> missions;
    std::string prototype;  // A vehicle's prototype; a person's at upgrade level 0, without the alternative.
    std::int32_t price = 0;
    std::int32_t space = 0, loadspace = 0;  // A vehicle's passenger and transport seats.
    std::int32_t speed = 0;  // In km/h, 0 where none is given.
    // The personnel units a vehicle carries, by ID, each with its defaultcount, 0 where none is given.
    std::vector<std::pair<std::string, std::int32_t>> crew;
    std::vector<std::string> equipment;  // The equipment units it carries, by ID.
    // Its sendmode is 2, which the LF, a plane, alone has: read as sent to a target only, not to
    // the meeting point.
    bool to_target_only = false;
    bool hidden = false;  // Left out of the vehicle browser: the FMB and RL, which other vehicles bring.
};

// A unit: its ID, and the blocks of its campaign and freeplay sections. Not read: count.
struct Unit {
    std::string id;
    std::vector<UnitOffer> campaign, freeplay;
    // Every prototype its blocks name, at any level and with the female alternatives, each once,
    // in file order: what makes a person one of the unit's kind (T08 item 3 (c)).
    std::vector<std::string> listed;
};

// Throws Error for a root other than <unit> without an id, or a value that is not a whole number.
Unit read_unit(std::span<const std::byte> data);

// An entry of Specs/portraits.xml: what the HUD shows for a person or vehicle of a prototype, or
// for a piece of equipment under its own name, which has no unit and whose big is a whole path.
struct Portrait {
    std::string unit;  // The ID of the unit whose folder holds its pictures, in any case.
    std::string text;  // The game string of its name, after ID_PORTRAIT_.
    std::string big;   // What the names of its pictures have between "big_" or "icon_" and the rest, as "fem_up"; empty for a vehicle's.
};
// By prototype in lower case. The first of two entries for one prototype counts.
std::map<std::string, Portrait> read_portraits(std::span<const std::byte> data);

// A mission of Specs/campaign.xml: its index, map and budget, its script, the video before it, if
// any, and where it stands in the campaign: its place in order, if given, whether it ends the
// campaign (final), is the tutorial, and has a part of the campaign before it (hasCampaign,
// Specs/campaign_params.xml).
struct CampaignMission {
    std::uint32_t index = 0;
    std::string map;
    std::int32_t budget = 0;
    std::string script;
    std::string video;
    std::optional<std::int32_t> order;
    bool final = false, tutorial = false, has_campaign = false;
};
std::vector<CampaignMission> read_campaign(std::span<const std::byte> data);
// The mission the roots' campaign starts with: the one of least order, never the tutorial, as
// game::Session::next_mission goes on from it. None if the campaign has no such mission.
std::optional<CampaignMission> first_mission(Roots roots);
// What a new campaign opens: its tutorial, which asks the player whether to train and leads to the
// first mission, or the first mission of a campaign without one.
std::optional<CampaignMission> opening_mission(Roots roots);

// Specs/freeplaybase.xml: how many of each vehicle prototype the freeplay base holds.
std::vector<std::pair<std::string, std::int32_t>> read_freeplay_base(std::span<const std::byte> data);

// A freeplay parameter file's StartBudget. Throws Error if it has none.
std::int32_t read_start_budget(std::span<const std::byte> data);

// A freeplay parameter file, Specs/fp_params_*.xml or Specs/freeplayparameters.xml: the value of
// each element under the root, and each event under <events> with the values of its elements, all
// in file order. Values that are not numbers are left out (starttime's "7:30", an event's
// SupervisorStart), and so are Rating, IndividualScore, Timezones, Cleanup and Climate.
using NamedValues = std::vector<std::pair<std::string, double>>;
struct FreeplayEvent {
    std::string name;  // The element's, which is the name of the event's class in Em4.exe: EFPRandomFire.
    NamedValues values;
};
struct FreeplayParameters {
    NamedValues values;
    std::vector<FreeplayEvent> events;
};
// Throws Error for a root other than <freeplayparameters>.
FreeplayParameters read_freeplay_parameters(std::span<const std::byte> data);
// The first value of that name, or none.
std::optional<double> value_named(const NamedValues& values, std::string_view name);
}
