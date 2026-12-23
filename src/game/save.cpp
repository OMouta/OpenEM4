#include "game/save.hpp"
#include "content/files.hpp"
#include "game/session.hpp"
#include <entt/entity/snapshot.hpp>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace game {
template <>
struct EnumLast<Kind> {
    static constexpr Kind value = Kind::person;
};
template <>
struct EnumLast<DoorKind> {
    static constexpr DoorKind value = DoorKind::surface;
};
template <>
struct EnumLast<Tool> {
    static constexpr Tool value = Tool::dummy_rifle;
};
template <>
struct EnumLast<Action::Type> {
    static constexpr Action::Type value = Action::last_type;
};
template <>
struct EnumLast<Injury> {
    static constexpr Injury value = Injury::collapse;
};
template <>
struct EnumLast<CollisionMode> {
    static constexpr CollisionMode value = CollisionMode::no_world;
};
template <>
struct EnumLast<SceneCamera::Bars> {
    static constexpr SceneCamera::Bars value = SceneCamera::Bars::closed;
};
template <>
struct EnumLast<ActionEvent::What> {
    static constexpr ActionEvent::What value = ActionEvent::What::aborted;
};
template <>
struct EnumLast<CollisionState::Motion> {
    static constexpr CollisionState::Motion value = CollisionState::Motion::falling;
};
template <>
struct EnumLast<EventShape> {
    static constexpr EventShape value = EventShape::earthquake;
};
template <>
struct EnumLast<content::MoverClass> {
    static constexpr content::MoverClass value = content::MoverClass::traffic;
};
template <>
struct EnumLast<content::VehicleKind> {
    static constexpr content::VehicleKind value = content::VehicleKind::air;
};

void Archive::bytes(void* data, std::size_t size) {
    if (!reading_) {
        out_.append(static_cast<const char*>(data), size);
        return;
    }
    if (size > in_.size() - at_) fail("it ends inside a value of " + std::to_string(size) + " bytes");
    std::memcpy(data, in_.data() + at_, size);
    at_ += size;
}

std::size_t Archive::count(std::size_t value, std::size_t min_size) {
    if (!reading_ && value > std::numeric_limits<std::uint32_t>::max()) throw std::length_error("a save holds at most 2^32 - 1 items in one list");
    auto raw = static_cast<std::uint32_t>(value);
    bytes(&raw, sizeof raw);
    if (reading_ && raw > (in_.size() - at_) / min_size) {
        at_ -= sizeof raw;
        fail(std::to_string(raw) + " items cannot fit in the " + std::to_string(in_.size() - at_ - sizeof raw) + " bytes left");
    }
    return raw;
}

void Archive::fail(const std::string& what) const { throw content::Error("save " + name_ + " offset " + std::to_string(at_) + ": " + what); }

void Archive::finish() const {
    if (reading_ && at_ != in_.size()) fail(std::to_string(in_.size() - at_) + " bytes follow what it holds");
}

std::size_t Archive::left() const { return in_.size() - at_; }

void io(Archive& a, std::string& text) {
    const std::size_t length = a.count(text.size(), 1);
    if (a.reading()) text.resize(length);
    a.bytes(text.data(), length);
}

void io(Archive& a, std::chrono::nanoseconds& time) {
    std::int64_t count = time.count();
    io(a, count);
    time = std::chrono::nanoseconds(count);
}

// Each type's fields in order, bound by name, so that a field added to one of them fails to
// compile here until the save holds it or says why it does not.

void io(Archive& a, Door& door) {
    auto& [action, position, out] = door;
    fields(a, action, position, out);
}

void io(Archive& a, Route& route) {
    auto& [from, to, offset, length, via, failure, took, by_street, backing, terrains, onto] = route;
    fields(a, from, to, offset, length, via, failure, took, by_street, backing, terrains, onto);
}

// The route a job found, which the session waited for before saving (world_refusal). The job is
// made again, done, when the save is resumed (Session::resume).
void io(Archive& a, RouteRequest& request) {
    [[maybe_unused]] auto& [generation, topology, job, route] = request;
    fields(a, generation, topology);
    if (a.reading()) route = std::make_shared<Route>();
    io(a, *route);
}

void io(Archive& a, Action& action) {
    auto& [id, type, target, flag, remaining_ms, command, object, object_label, child, door, tool, energy, to_point, straight, home, speed, pace, rounded, applied, quiet, started, started_ms, from,
           requested, route, next, path, path_speed, path_next, path_reverse] = action;
    fields(a, id, type, target, flag, remaining_ms, command, object, object_label, child, door, tool, energy, to_point, straight, home, speed, pace, rounded, applied, quiet, started, started_ms, from,
           requested, route, next, path, path_speed, path_next, path_reverse);
}

void io(Archive& a, Identity& identity) {
    auto& [spawn, kind, map_id, name, prototype, mover, placed] = identity;
    fields(a, spawn, kind, map_id, name, prototype, mover, placed);
}

void io(Archive& a, Position& position) { io(a, position.value); }

void io(Archive& a, Commands& commands) {
    auto& [names, disabled] = commands;
    fields(a, names, disabled);
}

void io(Archive& a, Actions& actions) { io(a, actions.queue); }

void io(Archive& a, Body& body) {
    auto& [id, shape] = body;
    fields(a, id, shape);
}

void io(Archive& a, Faces& faces) { io(a, faces.value); }

void io(Archive& a, Waiting& waiting) {
    auto& [behind, since_ms, asked_ms, through] = waiting;
    fields(a, behind, since_ms, asked_ms, through);
}

void io(Archive& a, Cabin& cabin) {
    auto& [passenger_seats, transport_seats, set, gate, type, doors, passengers, transports, connectors, hoses, energy, max_energy, destroyed, smoking, smoke_level_s,
           smoke_level, squad, role, top_speed] = cabin;
    fields(a, passenger_seats, transport_seats, set, gate, type, doors, passengers, transports, connectors, hoses, energy, max_energy, destroyed, smoking, smoke_level_s,
           smoke_level, squad, role, top_speed);
}

void io(Archive& a, Inside& inside) {
    auto& [vehicle, transport, squad] = inside;
    fields(a, vehicle, transport, squad);
}

void io(Archive& a, Falling& falling) {
    auto& [frozen, rotation, resting] = falling;
    fields(a, frozen, rotation, resting);
}

void io(Archive& a, BodySettings& settings) {
    auto& [friction, response, mode] = settings;
    fields(a, friction, response, mode);
}

void io(Archive& a, Traits& traits) {
    auto& [role, tool, runs, injured, dead, classified, injury, stabilised, busy_ms, heal_reach, arrested, life, health, drain, gain, resistance, resistance_set, house, ignore_energy] = traits;
    fields(a, role, tool, runs, injured, dead, classified, injury, stabilised, busy_ms, heal_reach, arrested, life, health, drain, gain, resistance, resistance_set, house, ignore_energy);
}

void io(Archive& a, Armed& armed) {
    auto& [reaction_range, shoot_range, spread, shoot_power, sight_angle, civils_flee_range, shoot_frequency_ms, behaviour, never_resort,
           shoot_at_psychologist, primary, aiming, resort_until_ms] = armed;
    fields(a, reaction_range, shoot_range, spread, shoot_power, sight_angle, civils_flee_range, shoot_frequency_ms, behaviour, never_resort,
           shoot_at_psychologist, primary, aiming, resort_until_ms);
}

void io(Archive& a, Flags& flags) {
    auto& [bits, uncommandable] = flags;
    fields(a, bits, uncommandable);
}

void io(Archive& a, Holding& holding) {
    auto& [person, arrested] = holding;
    fields(a, person, arrested);
}

void io(Archive& a, Held& held) {
    auto& [by, arrested] = held;
    fields(a, by, arrested);
}

void io(Archive& a, Enclosing& enclosing) { io(a, enclosing.person); }
void io(Archive& a, Blocking& blocking) { io(a, blocking.person); }
void io(Archive& a, Pulling& pulling) {
    auto& [object, length] = pulling;
    fields(a, object, length);
}
void io(Archive& a, Pulled& pulled) { io(a, pulled.by); }

void io(Archive& a, EscapePath& escape) {
    auto& [path, fleeing] = escape;
    fields(a, path, fleeing);
}

void io(Archive& a, FireObject& fire) {
    auto& [id, material, offset, inner, outer, energy, temperature, fuel, burning, out, active, resumes, inhouse] = fire;
    fields(a, id, material, offset, inner, outer, energy, temperature, fuel, burning, out, active, resumes, inhouse);
}

void io(Archive& a, Fire& fire) {
    auto& [objects, reported, fullburned, facing] = fire;
    fields(a, objects, reported, fullburned, facing);
}

void io(Archive& a, FireRef& ref) {
    auto& [entity, index, loose] = ref;
    fields(a, entity, index, loose);
}

void io(Archive& a, Heat& heat) {
    auto& [material, energy] = heat;
    fields(a, material, energy);
}

void io(Archive& a, Hose& hose) {
    auto& [id, other] = hose;
    fields(a, id, other);
}

void io(Archive& a, PathFollow& path) {
    auto& [index, reverse, next, speed, within, tried, tries] = path;
    fields(a, index, reverse, next, speed, within, tried, tries);
}

void io(Archive& a, Waggon& waggon) {
    auto& [entity, gap, reversed] = waggon;
    fields(a, entity, gap, reversed);
}

void io(Archive& a, Train& train) { io(a, train.waggons); }
void io(Archive& a, Coupled& coupled) { io(a, coupled.train); }

void io(Archive& a, Emission& emission) {
    auto& [started_ms, stopped_ms] = emission;
    fields(a, started_ms, stopped_ms);
}

void io(Archive& a, OpenDoors& doors) { fields(a, doors.open, doors.ceiling); }
void io(Archive& a, UserData& data) { io(a, data.value); }
void io(Archive& a, OwnSpeed& speed) { io(a, speed.value); }
void io(Archive& a, Animated& animated) { io(a, animated.name); }

void io(Archive& a, Lights& lights) {
    auto& [blue, special] = lights;
    fields(a, blue, special);
}

void io(Archive& a, Trigger& trigger) {
    auto& [name, outline, inside, kinds, target, bottom, top, active] = trigger;
    fields(a, name, outline, inside, kinds, target, bottom, top, active);
}

void io(Archive& a, ActionEvent& event) {
    auto& [owner, what, action, object_id] = event;
    fields(a, owner, what, action, object_id);
}

void io(Archive& a, Objective& objective) {
    auto& [name, text, done_text, accomplished, added] = objective;
    fields(a, name, text, done_text, accomplished, added);
}

void io(Archive& a, View& view) {
    auto& [eye, yaw, pitch, roll] = view;
    fields(a, eye, yaw, pitch, roll);
}

void io(Archive& a, SceneCamera& camera) {
    auto& [view, from, to, start_ms, end_ms, start_smooth, stop_smooth, before_cutscene, bars, bars_ms, bars_s, black_s, moves, zooms, rotates, entry_point] = camera;
    fields(a, view, from, to, start_ms, end_ms, start_smooth, stop_smooth, before_cutscene, bars, bars_ms, bars_s, black_s, moves, zooms, rotates, entry_point);
}

void io(Archive& a, WaitingPoint& point) {
    auto& [name, at, way, size, type, active, probability, duration_s, variance_s, taken_until_ms] = point;
    fields(a, name, at, way, size, type, active, probability, duration_s, variance_s, taken_until_ms);
}

void io(Archive& a, Level& level) {
    auto& [objectives, cutscene, camera, rain, rain_visible, update_on_pause, weather, weather_hidden, day_s, day_set_ms, time_speed, counters, countdown_end_ms,
           rand_state, path_rand_state, waiting_points, path_deletes, injuries, deaths, minimap] = level;
    fields(a, objectives, cutscene, camera, rain, rain_visible, update_on_pause, weather, weather_hidden, day_s, day_set_ms, time_speed, counters, countdown_end_ms,
           rand_state, path_rand_state, waiting_points, path_deletes, injuries, deaths, minimap);
}

void io(Archive& a, Timer& timer) {
    auto& [name, due_ms, period_ms, repeat, order, held_ms] = timer;
    fields(a, name, due_ms, period_ms, repeat, order, held_ms);
}

void io(Archive& a, Saved& saved) {
    auto& [identity, position, commands, actions, cabin, inside, selectable, hidden, faces, traits, armed, flags, holding, held, fire, heat, hose, highlighted, unplaced,
           blocking, pulling, pulled, escape, path, falling, body_settings, train, coupled, emission, doors, user_data, own_speed, lights, animated] = saved;
    fields(a, identity, position, commands, actions, cabin, inside, selectable, hidden, faces, traits, armed, flags, holding, held, fire, heat, hose, highlighted, unplaced,
           blocking, pulling, pulled, escape, path, falling, body_settings, train, coupled, emission, doors, user_data, own_speed, lights, animated);
}

void io(Archive& a, World::Hit& hit) {
    auto& [shooter, target, point] = hit;
    fields(a, shooter, target, point);
}

void io(Archive& a, BodyShape& shape) {
    auto& [boxes, radius, height, material] = shape;
    fields(a, boxes, radius, height, material);
}

void io(Archive& a, CollisionState::Body& body) {
    auto& [id, entity, shape, motion, position, rotation, friction] = body;
    fields(a, id, entity, shape, motion, position, rotation, friction);
}

void io(Archive& a, CollisionState& collision) {
    auto& [shapes, ground, bodies, sequences, freed, touching, jolt] = collision;
    fields(a, shapes, ground, bodies, sequences, freed, touching, jolt);
    if (!a.reading()) return;
    // Identifiers as Collision gives them: an index given out once, with its last sequence
    // number, and not free; shapes that exist.
    std::vector<bool> taken(sequences.size());
    const auto take = [&](std::uint32_t id, const char* what) {
        const std::uint32_t index = id & 0x7fffff;
        if (index >= sequences.size() || taken[index] || sequences[index] != ((id >> 23) & 0xff) || (id & 0x80000000u) != 0) a.fail(std::string(what) + " has identifier " + std::to_string(id) + ", which was not given out");
        taken[index] = true;
    };
    if (ground) take(*ground, "the ground");
    for (const std::uint32_t index : freed) {
        if (index >= sequences.size() || taken[index]) a.fail("freed body index " + std::to_string(index) + " is not one given out, or is taken");
        taken[index] = true;
    }
    for (const CollisionState::Body& body : bodies) {
        take(body.id, "a body");
        if (body.shape >= shapes.size()) a.fail("a body has shape " + std::to_string(body.shape) + " of " + std::to_string(shapes.size()));
    }
}

void io(Archive& a, EventKind& kind) {
    auto& [name, shape, weight, points, points_no_houses, started, solved, failed, unplaced] = kind;
    fields(a, name, shape, weight, points, points_no_houses, started, solved, failed, unplaced);
}

void io(Archive& a, Incident& incident) {
    auto& [number, kind, started_ms, burning, casualties, houses] = incident;
    fields(a, number, kind, started_ms, burning, casualties, houses);
}

void io(Archive& a, Freeplay& freeplay) {
    auto& [kinds, not_generated, weight, gap_ms, boost, drop_reach, quake_houses, quake_persons, next_ms, first, next_number, incidents, points, earnings, max_budget] = freeplay;
    fields(a, kinds, not_generated, weight, gap_ms, boost, drop_reach, quake_houses, quake_persons, next_ms, first, next_number, incidents, points, earnings, max_budget);
    if (!a.reading()) return;
    for (const Incident& incident : incidents) {
        if (incident.kind >= kinds.size()) a.fail("a freeplay incident has kind " + std::to_string(incident.kind) + " of " + std::to_string(kinds.size()));
    }
}

void io(Archive& a, script::Handle& handle) {
    auto& [type, index, generation] = handle;
    fields(a, type, index, generation);
}

void io(Archive& a, script::Object& object) {
    auto& [type, handle] = object;
    fields(a, type, handle);
}

void io(Archive& a, script::Location& where) {
    auto& [line, column] = where;
    fields(a, line, column);
}

void io(Archive& a, script::Image::Text& text) { io(a, text.chars); }
void io(Archive& a, script::Image::Characters& characters) { io(a, characters.chars); }
void io(Archive& a, script::Image::Fields& record) { io(a, record.store); }
void io(Archive& a, script::Image::Elements& array) { io(a, array.store); }

void io(Archive& a, script::Image::Target& target) {
    auto& [store, index, null] = target;
    fields(a, store, index, null);
}

void io(Archive& a, script::Image::Store& store) {
    auto& [slots, host, module, layout, base, constant, counted] = store;
    fields(a, slots, host, module, layout, base, constant, counted);
}

void io(Archive& a, script::Image::Chars& chars) {
    auto& [text, capacity, constant, counted] = chars;
    fields(a, text, capacity, constant, counted);
    if (a.reading() && (text.size() >= capacity || text.find('\0') != std::string::npos)) a.fail("a script string does not fit its " + std::to_string(capacity) + " bytes");
}

void io(Archive& a, script::Image::Place& place) {
    auto& [store, slot] = place;
    fields(a, store, slot);
}

void io(Archive& a, script::Image::Module& module) {
    auto& [globals, failed, instances, statics] = module;
    fields(a, globals, failed, instances, statics);
    if (!a.reading()) return;
    const auto ordered = [&](const auto& entries, auto key) {
        for (std::size_t i = 1; i < entries.size(); ++i) {
            if (!(key(entries[i - 1]) < key(entries[i]))) a.fail("a script file's variables out of order or repeated");
        }
    };
    ordered(globals, [](const auto& entry) { return entry.first; });
    ordered(failed, [](const auto& entry) { return entry.first; });
    ordered(statics, [](const auto& entry) { return std::pair(entry.first.line, entry.first.column); });
}

void io(Archive& a, script::Image& image) {
    auto& [stores, chars, modules] = image;
    fields(a, stores, chars, modules);
    if (!a.reading()) return;
    const auto store_at = [&](std::uint32_t index) -> const script::Image::Store& {
        if (index >= stores.size()) a.fail("a script variable names store " + std::to_string(index) + " of " + std::to_string(stores.size()));
        return stores[index];
    };
    const auto place = [&](const script::Image::Place& at) {
        if (at.slot >= store_at(at.store).slots.size()) a.fail("a script variable is slot " + std::to_string(at.slot) + " of " + std::to_string(store_at(at.store).slots.size()));
    };
    for (const script::Image::Store& store : stores) {
        for (const script::Image::Value& value : store.slots) {
            if (const auto* text = std::get_if<script::Image::Text>(&value); text && text->chars && *text->chars >= chars.size()) a.fail("a script string names characters past the image's");
            if (const auto* array = std::get_if<script::Image::Characters>(&value); array && array->chars >= chars.size()) a.fail("a script char array names characters past the image's");
            if (const auto* record = std::get_if<script::Image::Fields>(&value)) store_at(record->store);
            if (const auto* array = std::get_if<script::Image::Elements>(&value)) store_at(array->store);
            if (const auto* target = std::get_if<script::Image::Target>(&value); target && target->store) store_at(*target->store);
        }
    }
    for (const script::Image::Module& module : modules) {
        for (const auto& [name, at] : module.globals) place(at);
        for (const auto& [where, at] : module.statics) place(at);
        for (const std::optional<std::uint32_t>& instance : module.instances) {
            if (instance) store_at(*instance);
        }
    }
}
}

namespace content {
void io(game::Archive& a, RouterBox& box) {
    auto& [centre, rotation, half, round] = box;
    game::fields(a, centre, rotation, half, round);
}

void io(game::Archive& a, PhysicsMaterial& material) {
    auto& [mass, friction, bounce] = material;
    game::fields(a, mass, friction, bounce);
}

void io(game::Archive& a, E4mEntryExit& point) {
    auto& [exit, kind, position, direction, length, vehicle_type] = point;
    game::fields(a, exit, kind, position, direction, length, vehicle_type);
}
}

namespace game {
namespace {
// The entity storage as EnTT's snapshot writes it: its size, the number of identifiers in use,
// then every identifier ever made, in its order. Reading checks the counts and that each slot
// comes once and lies within the size, before EnTT sees them.
struct EntitiesOut {
    Archive& a;
    void operator()(std::uint64_t value) { io(a, value); }
    void operator()(Entity entity) {
        auto value = static_cast<std::uint64_t>(entity);
        io(a, value);
    }
};

struct EntitiesIn {
    Archive& a;
    std::uint64_t size = 0;
    int counts = 0;
    std::vector<bool> seen;
    void operator()(std::uint64_t& value) {
        io(a, value);
        if (counts++ == 0) {
            if (value > a.left() / sizeof(std::uint64_t)) a.fail(std::to_string(value) + " entities cannot fit in the " + std::to_string(a.left()) + " bytes left");
            size = value;
            seen.resize(static_cast<std::size_t>(size));
        } else if (value > size) {
            a.fail(std::to_string(value) + " entities in use of " + std::to_string(size));
        }
    }
    void operator()(Entity& entity) {
        std::uint64_t value = 0;
        io(a, value);
        const std::uint64_t slot = value & 0xffffffffu, version = value >> 32;
        if (slot >= size || seen[static_cast<std::size_t>(slot)] || version == 0xffffffffu) a.fail("entity identifier " + std::to_string(value) + " is outside the storage or repeated");
        seen[static_cast<std::size_t>(slot)] = true;
        entity = static_cast<Entity>(value);
    }
};

std::uint64_t slots_of(const Registry& registry) { return registry.storage<Entity>()->size(); }
}

// Of the world's fields a save holds those that change as the world runs. Not saved: names, made
// again from spawned; gates, start_view, camera_locations, placed_facings, navigation, materials
// and material_names, which the map and the specs give; collision, saved apart
// (Session::save); routes, ticks and fires, for measuring only; journal, empty when a save is
// made; trace, which starts empty when a save is resumed; jobs, router and execute, which the
// session sets.
void io_world(Archive& a, World& world) {
    [[maybe_unused]] auto& [registry, generation, spawned, names, next_spawn, next_id, triggers, contacts, hits, harmed, selection, objects_selectable, money, gates, start_view,
                            camera_locations, placed_facings, leaving, campaign_travel_ms, now_ms, step_ms, person_speed, vehicle_speed, path_speed_unit, navigation,
                            terrains, collision, contact_gap, stand_ms, door_clearance, enter_reach, max_life, trigger_shapes, materials, material_names,
                            loose_fires, fire_idle, next_hose, extinguisher_reach, hose_reach, cannon_reach, injury_drain, routes, ticks, fires, timers, next_action,
                            next_timer, level, tell_actions, action_events, no_terrains, path_events, journal, trace, jobs, topology, router, execute] = world;
    const std::size_t entities_before = a.entities.size();
    if (!a.reading()) {
        EntitiesOut out{a};
        entt::basic_snapshot<Registry>{registry}.get<Entity>(out);
    } else {
        registry = Registry{};
        EntitiesIn in{a};
        entt::basic_snapshot_loader<Registry>{registry}.get<Entity>(in);
    }
    // Each entity in use, in spawn order, with its components: those an undo keeps (Saved) and
    // the three it does not, which stay with the entity through a callback.
    const std::size_t count = a.count(spawned.size(), sizeof(std::uint64_t));
    if (a.reading()) spawned.clear();
    for (std::size_t i = 0; i < count; ++i) {
        // Read as a number: the checks below are this identifier's.
        auto raw = a.reading() ? std::uint64_t{0} : static_cast<std::uint64_t>(spawned[i]);
        io(a, raw);
        const auto entity = static_cast<Entity>(raw);
        Saved saved = a.reading() ? Saved{} : keep(registry, entity);
        io(a, saved);
        std::optional<Waiting> waiting;
        std::optional<Enclosing> enclosing;
        std::optional<Body> body;
        if (!a.reading()) {
            if (const auto* found = registry.try_get<Waiting>(entity)) waiting = *found;
            if (const auto* found = registry.try_get<Enclosing>(entity)) enclosing = *found;
            if (const auto* found = registry.try_get<Body>(entity)) body = *found;
        }
        fields(a, waiting, enclosing, body);
        if (!a.reading()) continue;
        if (!registry.valid(entity) || registry.all_of<Identity>(entity)) a.fail("entity " + std::to_string(static_cast<std::uint64_t>(entity)) + " is not in use or comes twice");
        if (!spawned.empty() && registry.get<Identity>(spawned.back()).spawn >= saved.identity.spawn) a.fail("entities out of spawn order");
        put_back(registry, entity, std::move(saved));
        if (waiting) registry.emplace<Waiting>(entity, std::move(*waiting));
        if (enclosing) registry.emplace<Enclosing>(entity, *enclosing);
        if (body) registry.emplace<Body>(entity, *body);
        spawned.push_back(entity);
    }
    fields(a, generation, next_spawn, next_id, triggers, contacts, hits, harmed, selection, objects_selectable, money, leaving, campaign_travel_ms, now_ms, step_ms, person_speed,
           vehicle_speed, path_speed_unit, terrains, contact_gap, stand_ms, door_clearance, enter_reach, max_life, trigger_shapes, loose_fires, fire_idle,
           next_hose, extinguisher_reach, hose_reach, cannon_reach, injury_drain, timers, next_action, next_timer, level, tell_actions, action_events, path_events,
           topology);
    if (!a.reading()) return;

    if (registry.storage<Entity>().free_list() != spawned.size()) a.fail(std::to_string(spawned.size()) + " entities hold components, " + std::to_string(registry.storage<Entity>().free_list()) + " are in use");
    if (!spawned.empty() && registry.get<Identity>(spawned.back()).spawn >= next_spawn) a.fail("an entity's spawn number is not below the next one");
    names.clear();
    for (const Entity entity : spawned) names[lower(registry.get<Identity>(entity).name)].push_back(entity);
    // Every identifier names a slot the storage has; those the world keeps linked both ways name
    // entities in use.
    const std::uint64_t slots = slots_of(registry);
    for (std::size_t i = entities_before; i < a.entities.size(); ++i) {
        if ((static_cast<std::uint64_t>(a.entities[i]) & 0xffffffffu) >= slots && a.entities[i] != Entity{}) a.fail("entity identifier " + std::to_string(static_cast<std::uint64_t>(a.entities[i])) + " names no slot");
    }
    const auto live = [&](Entity entity, const char* what) {
        if (!registry.valid(entity)) a.fail(std::string(what) + " names entity " + std::to_string(static_cast<std::uint64_t>(entity)) + ", which is not in use");
    };
    for (const Entity entity : spawned) {
        if (const Inside* inside = registry.try_get<Inside>(entity)) live(inside->vehicle, "an occupant");
        if (const Cabin* cabin = registry.try_get<Cabin>(entity)) {
            for (const auto* list : {&cabin->passengers, &cabin->transports, &cabin->squad}) {
                for (const Entity occupant : *list) live(occupant, "a vehicle's occupants");
            }
        }
        if (const Holding* holding = registry.try_get<Holding>(entity)) live(holding->person, "a holder");
        if (const Held* held = registry.try_get<Held>(entity)) live(held->by, "a person held");
        if (const Pulling* pulling = registry.try_get<Pulling>(entity)) live(pulling->object, "a puller");
        if (const Pulled* pulled = registry.try_get<Pulled>(entity)) live(pulled->by, "an object pulled");
        if (const Hose* hose = registry.try_get<Hose>(entity)) live(hose->other, "a hose");
        if (const Coupled* coupled = registry.try_get<Coupled>(entity)) live(coupled->train, "a waggon");
        if (const Train* train = registry.try_get<Train>(entity)) {
            for (const Waggon& waggon : train->waggons) live(waggon.entity, "a train");
        }
    }
    for (const Entity entity : selection) live(entity, "the selection");
}

void adopt(World& live, World&& saved) {
    saved.gates = std::move(live.gates);
    saved.start_view = live.start_view;
    saved.camera_locations = std::move(live.camera_locations);
    saved.placed_facings = std::move(live.placed_facings);
    saved.navigation = std::move(live.navigation);
    saved.collision = std::move(live.collision);
    saved.materials = std::move(live.materials);
    saved.material_names = std::move(live.material_names);
    saved.jobs = live.jobs;
    saved.router = std::move(live.router);
    saved.execute = std::move(live.execute);
    live = std::move(saved);
}

namespace {
// The components a save holds, by EnTT's type hash.
template <typename... T>
std::vector<entt::id_type> hashes() {
    return {entt::type_hash<T>::value()...};
}
}

std::optional<std::string> world_refusal(const World& world) {
    if (world.journal) return "a callback's changes are being recorded";
    static const std::vector<entt::id_type> saved =
        hashes<Entity, Identity, Position, Commands, Actions, Body, Faces, Waiting, Cabin, Inside, Selectable, Hidden, Highlighted, Unplaced, Falling, BodySettings, Traits,
               Armed, Flags, Holding, Held, Enclosing, Blocking, Pulling, Pulled, EscapePath, Fire, Heat, Hose, PathFollow, Train, Coupled, Emission, OpenDoors, UserData,
               OwnSpeed, Lights, Animated>();
    for (auto&& [id, storage] : world.registry.storage()) {
        if (storage.empty()) continue;
        if (id == entt::type_hash<Removed>::value()) return "an object deleted by a callback that has not returned";
        if (!std::ranges::contains(saved, id)) return "a component a save does not hold, " + std::string(storage.info().name());
    }
    if (world.registry.storage<Entity>()->free_list() != world.spawned.size()) return "entities in use that the world does not list";
    // A route asked for is saved as the job found it: the jobs are waited for here.
    for (const Entity entity : world.spawned) {
        const auto* actions = world.registry.try_get<Actions>(entity);
        if (!actions) continue;
        for (const Action& action : actions->queue) {
            if (!action.requested) continue;
            try {
                world.jobs->wait(action.requested->job);
            } catch (const std::exception& error) {
                return "a route job that failed (" + std::string(error.what()) + "), until the next tick applies it";
            }
        }
    }
    return std::nullopt;
}

namespace {
constexpr std::string_view magic = "OPENEM4S";
constexpr std::size_t header_size = 8 + 4 + 8 + 8;
}

std::string seal(std::string_view payload) {
    Archive a;
    std::string start(magic);
    a.bytes(start.data(), start.size());
    std::uint32_t version = save_version;
    std::uint64_t size = payload.size(), sum = digest(payload);
    fields(a, version, size, sum);
    std::string out = a.take();
    out += payload;
    return out;
}

std::string_view unseal(std::string_view bytes, std::string_view name) {
    const auto fail = [&](const std::string& what) { return content::Error("save " + std::string(name) + ": " + what); };
    if (bytes.size() < header_size || bytes.substr(0, magic.size()) != magic) throw fail("not an OpenEM4 save");
    std::uint32_t version = 0;
    std::uint64_t size = 0, sum = 0;
    std::memcpy(&version, bytes.data() + 8, sizeof version);
    std::memcpy(&size, bytes.data() + 12, sizeof size);
    std::memcpy(&sum, bytes.data() + 20, sizeof sum);
    if (version != save_version) throw fail("version " + std::to_string(version) + ", which this build does not read; it reads version " + std::to_string(save_version));
    const std::string_view payload = bytes.substr(header_size);
    if (size != payload.size()) throw fail("its header gives " + std::to_string(size) + " bytes after it and " + std::to_string(payload.size()) + " follow");
    if (sum != digest(payload)) throw fail("its bytes do not match its digest: it is damaged");
    return payload;
}

namespace {
std::string text(const std::filesystem::path& path) {
    const std::u8string name = path.u8string();
    return {reinterpret_cast<const char*>(name.data()), name.size()};
}

std::string file_bytes(const std::filesystem::path& file) {
    const std::vector<std::byte> bytes = content::reading(text(file), [&] { return content::read_file(file); });
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
}

void write_save(const std::filesystem::path& file, std::string_view bytes) {
    unseal(bytes, text(file));
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    if (error) throw content::Error("Cannot create " + text(file.parent_path()) + ": " + error.message());
    std::filesystem::path temporary = file;
    temporary += ".new";
    const auto fail = [&](const std::string& what) {
        std::filesystem::remove(temporary, error);
        return content::Error(what);
    };
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        out.close();
        if (!out) throw fail("Cannot write " + text(temporary));
    }
    std::string written;
    try {
        written = file_bytes(temporary);
    } catch (const content::Error& unread) {
        throw fail(unread.what());
    }
    if (written != bytes) throw fail(text(temporary) + " does not read back as written");
    std::filesystem::rename(temporary, file, error);
    if (error) throw fail("Cannot replace " + text(file) + ": " + error.message());
}

std::string read_save(const std::filesystem::path& file) {
    std::string bytes = file_bytes(file);
    unseal(bytes, text(file));
    return bytes;
}
}
