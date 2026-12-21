#include "game/freeplay.hpp"
#include "game/gangster.hpp"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>
#include <utility>

namespace game {
namespace {
// The events of Data's parameter files this world carries, and what each does on the map. The
// files give each one's frequency, worth and a few values; what an event does is its class's
// name, its supervisor line and its objective in Lang/en/events.xml ("Treat casualties and bring
// back to base!", "Extinguish all fires!").
constexpr std::pair<std::string_view, EventShape> carried[]{
    {"EFPEventFall", EventShape::casualty},
    {"EFPEventShock", EventShape::casualty},
    {"EFPEventCirculatoryCollapse", EventShape::casualty},
    {"EFPEventFoodPoisoning", EventShape::casualty},
    {"EFPEventHeartAttack", EventShape::casualty},
    {"EFPEventStroke", EventShape::casualty},
    {"EFPRandomFire", EventShape::fire},
    {"EFPEventCigarette", EventShape::dropped_fire},
    {"EFPEarthquake", EventShape::earthquake},
};

std::int64_t thousandths(double value) { return std::llround(value * 1000); }

// The scripts' Math::rand, on the level's state: freeplay draws from the generator the scripts
// draw from, which the harness seeds (Session::start_freeplay).
std::uint32_t rand15(World& world) { return static_cast<std::uint32_t>(next_rand(world)); }
std::uint32_t rand30(World& world) {
    const std::uint32_t high = rand15(world);
    return high << 15 | rand15(world);
}
std::size_t below(World& world, std::size_t count) { return rand30(world) % count; }

bool house(const World& world, Entity entity) {
    const Kind kind = world.registry.get<Identity>(entity).kind;
    return kind == Kind::house || kind == Kind::open_house;
}

// A person an event may befall: a civilian the map leaves with the editor's name for none,
// "Unnamed", or no name, alive and unhurt, free, on the map and doing nothing it was ordered to.
// The map names the persons Em4.exe's events look up (ccarp_, house_person,
// person_suicide_window, drowning), so those are left to their own events (chosen without
// evidence, probe 55).
bool bystander(const World& world, Entity entity) {
    const Identity& identity = world.registry.get<Identity>(entity);
    if (identity.kind != Kind::person || (!identity.name.empty() && identity.name != "Unnamed")) return false;
    const Traits* traits = world.registry.try_get<Traits>(entity);
    if (!traits || traits->role != 1 || traits->injured || traits->dead || traits->arrested) return false;
    return !world.registry.any_of<Inside, Held, Holding, Hidden, Unplaced, Actions>(entity);
}

// An object or house with a fire object that can burn and none burning.
bool kindling(const World& world, Entity entity) {
    const Kind kind = world.registry.get<Identity>(entity).kind;
    if (kind != Kind::object && kind != Kind::house && kind != Kind::open_house) return false;
    return active_fires(world, entity) > 0 && !burns(world, entity);
}

std::vector<Entity> bystanders(const World& world) {
    std::vector<Entity> found;
    for (const Entity entity : world.spawned) {
        if (bystander(world, entity)) found.push_back(entity);
    }
    return found;
}

// count of the candidates, drawn without repeats, in the order drawn.
std::vector<Entity> draw(World& world, std::vector<Entity> candidates, std::size_t count) {
    count = std::min(count, candidates.size());
    for (std::size_t i = 0; i < count; ++i) std::swap(candidates[i], candidates[i + below(world, candidates.size() - i)]);
    candidates.resize(count);
    return candidates;
}

// The earthquake's number of houses or persons: its average, "50% spreading", so from half of it
// to one and a half times it, evenly in thousandths, rounded (chosen without evidence, probe 55).
std::size_t spread_count(World& world, std::int64_t average) {
    const std::int64_t factor = 500 + static_cast<std::int64_t>(below(world, 1001));
    return static_cast<std::size_t>((average * factor + 500'000) / 1'000'000);
}

std::string names(const World& world, const std::vector<Entity>& entities) {
    std::string out;
    for (const Entity entity : entities) out += (out.empty() ? "" : ", ") + label(world, entity);
    return out;
}

// A person an event injures stops where it is: path following takes no account of injury.
void fell(World& world, Entity person, std::string_view why) {
    if (const PathFollow* following = world.registry.try_get<PathFollow>(person)) {
        note(world, "freeplay: " + label(world, person) + " leaves path '" + world.navigation->paths[following->path].name + "'");
        world.registry.remove<PathFollow>(person);
    }
    injure(world, person, why);
}

// Starts an event of the kind on the map, or returns false if the map has no place for it.
bool place(World& world, Freeplay& freeplay, std::size_t index) {
    EventKind& kind = freeplay.kinds[index];
    Incident incident{freeplay.next_number, index, world.now_ms, {}, {}};
    switch (kind.shape) {
    case EventShape::casualty: {
        const std::vector<Entity> people = bystanders(world);
        if (people.empty()) return false;
        incident.casualties = {people[below(world, people.size())]};
        break;
    }
    case EventShape::fire: {
        std::vector<Entity> objects;
        for (const Entity entity : world.spawned) {
            if (kindling(world, entity)) objects.push_back(entity);
        }
        if (objects.empty()) return false;
        incident.burning = {objects[below(world, objects.size())]};
        break;
    }
    case EventShape::dropped_fire: {
        // An object within MaxDropDistance of a bystander, from its position, in x and y. Who
        // dropped it is not part of the event (chosen without evidence, probe 55).
        const std::vector<Entity> people = bystanders(world);
        const double reach = static_cast<double>(freeplay.drop_reach) * freeplay.drop_reach;
        std::vector<Entity> objects;
        for (const Entity entity : world.spawned) {
            if (!kindling(world, entity)) continue;
            const Vec3 at = world.registry.get<Position>(entity).value;
            const bool within = std::ranges::any_of(people, [&](Entity person) {
                const Vec3 from = world.registry.get<Position>(person).value;
                const double dx = static_cast<double>(at[0]) - from[0], dy = static_cast<double>(at[1]) - from[1];
                return dx * dx + dy * dy <= reach;
            });
            if (within) objects.push_back(entity);
        }
        if (objects.empty()) return false;
        incident.burning = {objects[below(world, objects.size())]};
        break;
    }
    case EventShape::earthquake: {
        std::vector<Entity> houses;
        for (const Entity entity : world.spawned) {
            if (house(world, entity) && kindling(world, entity)) houses.push_back(entity);
        }
        const std::size_t house_count = spread_count(world, freeplay.quake_houses);
        const std::size_t person_count = spread_count(world, freeplay.quake_persons);
        incident.burning = draw(world, std::move(houses), house_count);
        incident.casualties = draw(world, bystanders(world), person_count);
        if (incident.burning.empty() && incident.casualties.empty()) return false;
        break;
    }
    }
    ++freeplay.next_number;
    ++kind.started;
    std::string at = names(world, incident.burning);
    if (!incident.casualties.empty()) at += (at.empty() ? "" : "; ") + names(world, incident.casualties);
    note(world, "freeplay: incident " + std::to_string(incident.number) + " " + kind.name + " at " + at);
    for (const Entity object : incident.burning) burn(world, object, kind.name);
    for (const Entity person : incident.casualties) fell(world, person, kind.name);
    freeplay.incidents.push_back(std::move(incident));
    return true;
}

// The next event comes with the parameters' frequency: at each tick from the earliest it may
// start, with the chance its kinds' frequencies give a tick, the first event's multiplied by the
// boost; its kind by their weights. The chance is in 2^30ths, drawn from two of the generator's
// numbers. The next waits MinDurationBetweenEvents from this one, also when this one found no
// place. The files do not say how the original draws; this is chosen (probe 55).
void generate(World& world, Freeplay& freeplay) {
    if (freeplay.weight <= 0 || world.now_ms < freeplay.next_ms) return;
    constexpr std::int64_t certain = std::int64_t{1} << 30;
    constexpr std::int64_t ten_minutes_ms = 600'000;
    const std::int64_t per_tick = freeplay.weight * world.step_ms;  // Thousandths of events by 10 minutes in ms.
    std::int64_t chance = per_tick >= ten_minutes_ms * 1000 ? certain : per_tick * certain / (ten_minutes_ms * 1000);
    if (freeplay.first) chance = std::min(certain, chance * freeplay.boost);
    if (static_cast<std::int64_t>(rand30(world)) >= chance) return;
    freeplay.first = false;
    freeplay.next_ms = world.now_ms + freeplay.gap_ms;
    const std::uint64_t pick = (static_cast<std::uint64_t>(rand30(world)) << 30 | rand30(world)) % static_cast<std::uint64_t>(freeplay.weight);
    std::int64_t passed = 0;
    for (std::size_t index = 0; index < freeplay.kinds.size(); ++index) {
        passed += freeplay.kinds[index].weight;
        if (static_cast<std::int64_t>(pick) >= passed) continue;
        if (!place(world, freeplay, index)) {
            ++freeplay.kinds[index].unplaced;
            note(world, "freeplay: " + freeplay.kinds[index].name + " finds no place");
        }
        return;
    }
}
}

Freeplay make_freeplay(const World& world, const content::FreeplayParameters& parameters) {
    using content::value_named;
    Freeplay freeplay;
    const double factor = value_named(parameters.values, "GlobalEventFrequencyFactor").value_or(1);
    freeplay.gap_ms = thousandths(value_named(parameters.values, "MinDurationBetweenEvents").value_or(0));
    freeplay.next_ms = world.now_ms + thousandths(value_named(parameters.values, "InitialEventWaitDuration").value_or(0));
    freeplay.boost = std::clamp<std::int64_t>(std::llround(value_named(parameters.values, "InitialEventFrequencyBoost").value_or(1)), 1, std::int64_t{1} << 30);
    for (const content::FreeplayEvent& event : parameters.events) {
        const auto* found = std::ranges::find(carried, std::string_view(event.name), &std::pair<std::string_view, EventShape>::first);
        const bool enabled = value_named(event.values, "Enabled").value_or(0) != 0;
        if (found == std::end(carried) || !enabled) {
            freeplay.not_generated.push_back(event.name + (enabled ? "" : " (disabled)"));
            continue;
        }
        EventKind kind{event.name, found->second, std::max<std::int64_t>(0, thousandths(value_named(event.values, "AverageFrequency").value_or(0) * factor))};
        // In meters, as the file says; a meter is taken for range_unit map units, as the scripts'
        // ranges are (chosen without evidence, probe 55).
        if (kind.shape == EventShape::dropped_fire) freeplay.drop_reach = static_cast<float>(value_named(event.values, "MaxDropDistance").value_or(0)) * range_unit;
        if (kind.shape == EventShape::earthquake) {
            freeplay.quake_houses = thousandths(value_named(event.values, "AverageNumberOfBurningHouses").value_or(0));
            freeplay.quake_persons = thousandths(value_named(event.values, "AverageNumberOfInjuredPersons").value_or(0));
        }
        freeplay.weight += kind.weight;
        freeplay.kinds.push_back(std::move(kind));
    }
    return freeplay;
}

void freeplay_step(World& world, Freeplay& freeplay) { generate(world, freeplay); }

std::string capture_freeplay(const World& world, const Freeplay& freeplay) {
    const auto spawn = [&](Entity entity) { return world.registry.valid(entity) ? std::to_string(world.registry.get<Identity>(entity).spawn) : std::string("deleted"); };
    std::string out = "freeplay next " + std::to_string(freeplay.next_ms) + (freeplay.first ? " first" : "") + " incident " + std::to_string(freeplay.next_number) + "\n";
    for (const EventKind& kind : freeplay.kinds) {
        if (kind.started + kind.unplaced == 0) continue;
        out += "freeplay kind " + kind.name + " started " + std::to_string(kind.started) + " unplaced " + std::to_string(kind.unplaced) + "\n";
    }
    for (const Incident& incident : freeplay.incidents) {
        out += "incident " + std::to_string(incident.number) + " " + freeplay.kinds[incident.kind].name + " from " + std::to_string(incident.started_ms) + " burning";
        for (const Entity object : incident.burning) out += " " + spawn(object);
        out += " casualties";
        for (const Entity person : incident.casualties) out += " " + spawn(person);
        out += "\n";
    }
    return out;
}
}
