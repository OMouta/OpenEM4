#include "game/world.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <utility>

// Fire: the fire objects of objects and maps, the heat they give, water, and what heat does to
// persons and vehicles. world.hpp states the rules (fire_step); T08 item 4 in plan/TASKS.md gives
// the evidence and the choices. Arithmetic is in double, one operation a statement, so that every
// platform rounds the same, as T07's movement.
namespace game {
namespace {
// A burning fire object as it stood before the step.
struct Source {
    Vec3 at{};
    double temperature = 0, outer = 0;
    const FireObject* self = nullptr;  // So that a fire object does not feel itself.
};

std::string amount(double value) {
    char text[32];
    std::snprintf(text, sizeof text, "%.2f", value);
    return text;
}

std::string share(double fuel) { return amount(fuel * 100) + "%"; }

// Where a fire object of an entity stands: the entity's position and the offset turned at load,
// turned again about z by as much as the entity has turned since, if it has a facing that differs
// from the one its fire objects were placed at. Facings are unit vectors, so the turn's cosine
// and sine are their dot and cross products.
Vec3 place_of(const World& world, Entity entity, const FireObject& fire) {
    const Vec3 at = world.registry.get<Position>(entity).value;
    std::array<double, 3> offset{fire.offset[0], fire.offset[1], fire.offset[2]};
    const Faces* faces = world.registry.try_get<Faces>(entity);
    const Facing placed = world.registry.get<Fire>(entity).facing;
    if (faces && faces->value != placed) {
        const double c1 = placed[0], s1 = placed[1], c2 = faces->value[0], s2 = faces->value[1];
        const double cc = c2 * c1;
        const double ss = s2 * s1;
        const double cosine = cc + ss;
        const double sc = s2 * c1;
        const double cs = c2 * s1;
        const double sine = sc - cs;
        const double xc = offset[0] * cosine;
        const double ys = offset[1] * sine;
        const double xs = offset[0] * sine;
        const double yc = offset[1] * cosine;
        offset[0] = xc - ys;
        offset[1] = xs + yc;
    }
    Vec3 out{};
    for (std::size_t i = 0; i < 3; ++i) {
        const double sum = static_cast<double>(at[i]) + offset[i];
        out[i] = static_cast<float>(sum);
    }
    return out;
}

double distance2(Vec3 a, Vec3 b) {
    const double dx = static_cast<double>(a[0]) - b[0];
    const double dy = static_cast<double>(a[1]) - b[1];
    const double xx = dx * dx;
    const double yy = dy * dy;
    return xx + yy;
}

// The heat a source gives a second to something at a point that reaches inner round it.
double heat_at(const Source& source, Vec3 point, double inner) {
    const double flat2 = distance2(source.at, point);
    const double dz = static_cast<double>(source.at[2]) - point[2];
    const double zz = dz * dz;
    const double d2 = flat2 + zz;
    const double d = std::sqrt(d2);
    const double gap = d - inner;
    if (gap <= 0) return source.temperature;
    if (gap >= source.outer) return 0;
    const double left = source.outer - gap;
    const double share = left / source.outer;
    const double fall = share * share;
    return source.temperature * fall;
}

// The burning fire objects of a step and the box in x and y outside which none gives heat, so that
// the many fire objects far from any fire are passed over at once.
struct Field {
    std::vector<Source> sources;
    double low_x = 0, low_y = 0, high_x = 0, high_y = 0;
    void add(const Source& source) {
        const double low_x_here = source.at[0] - source.outer, low_y_here = source.at[1] - source.outer;
        const double high_x_here = source.at[0] + source.outer, high_y_here = source.at[1] + source.outer;
        if (sources.empty() || low_x_here < low_x) low_x = low_x_here;
        if (sources.empty() || low_y_here < low_y) low_y = low_y_here;
        if (sources.empty() || high_x_here > high_x) high_x = high_x_here;
        if (sources.empty() || high_y_here > high_y) high_y = high_y_here;
        sources.push_back(source);
    }
};

// What something at a point that reaches inner round it feels from the sources, each counted where
// it reaches resistance.
double feel(const Field& field, Vec3 point, double inner, double resistance, const FireObject* self) {
    double sum = 0;
    const double west = point[0] + inner, east = point[0] - inner, south = point[1] + inner, north = point[1] - inner;
    if (west < field.low_x || east > field.high_x || south < field.low_y || north > field.high_y) return sum;
    for (const Source& source : field.sources) {
        if (source.self == self) continue;
        const double heat = heat_at(source, point, inner);
        if (heat <= 0 || heat < resistance) continue;
        sum += heat;
    }
    return sum;
}

// The reach of a person's water, or 0 for a person holding no extinguisher and no hose joined to
// a hydrant; a vehicle's cannon reaches World::cannon_reach unless the vehicle is destroyed.
float reach_of(const World& world, Entity person) {
    if (const Cabin* cabin = world.registry.try_get<Cabin>(person)) return cabin->destroyed ? 0 : world.cannon_reach;
    const Traits* traits = world.registry.try_get<Traits>(person);
    if (!traits) return 0;
    if (traits->tool == Tool::extinguisher) return world.extinguisher_reach;
    if (traits->tool == Tool::hose && world.registry.all_of<Hose>(person)) return world.hose_reach;
    return 0;
}

// The water a cool action puts on its object a second: what the person's tool extinguishes with
// in Data's Extinguish, 12.5 for the extinguisher and 20 for the hose; a vehicle's what Data's
// Extinguish gives its type, 25 for the TLF and LPF, 30 for the fire boat and 70 for others
// (chosen, probe 35).
float cool_water(const World& world, Entity person) {
    if (const Cabin* cabin = world.registry.try_get<Cabin>(person)) return cannon_water(cabin->type);
    return world.registry.get<Traits>(person).tool == Tool::extinguisher ? 12.5f : 20.0f;
}

// Names a fire object in the trace, built only when a line is written.
struct Who {
    const World& world;
    Entity entity{};
    const std::string* loose = nullptr;  // A loose fire's name, for one of the map's own.
    std::string operator()(const FireObject& fire) const {
        const std::string material = world.materials[static_cast<std::size_t>(fire.material)].name;
        if (loose) return "fire object " + std::to_string(fire.id) + " '" + *loose + "' (" + material + ")";
        return label(world, entity) + " fire " + std::to_string(fire.id) + " (" + material + ")";
    }
};

// A tick of a fire object that does not burn: water, heat or cooling, then ignition.
void warm(World& world, FireObject& fire, double received, double water, double dt, const Who& who) {
    const content::Material& material = world.materials[static_cast<std::size_t>(fire.material)];
    double energy = fire.energy;
    if (water > 0) {
        const double cooling = static_cast<double>(material.cooling) + water;
        const double lost = cooling * dt;
        energy -= lost;
    } else {
        const double net = received - static_cast<double>(material.cooling);
        const double gained = net * dt;
        energy += gained;
    }
    fire.energy = energy > 0 ? static_cast<float>(energy) : 0.0f;
    if (fire.energy < material.combustion) return;
    if (material.explode) {
        fire.out = true;
        fire.energy = 0;
        note(world, "explode " + who(fire) + " at combustion " + amount(material.combustion) + ": the blast, force " + amount(material.blast_force) + " over " +
                        amount(material.blast_radius) + ", is not simulated");
        return;
    }
    fire.burning = true;
    const double start = material.burn_time > 0 ? static_cast<double>(material.combustion) / material.burn_time : 0;
    fire.temperature = start < material.max_temperature ? static_cast<float>(start) : material.max_temperature;
    note(world, "ignite " + who(fire) + ": heat");
}

// A tick of a burning fire object: water or charging, then the time it burns.
void blaze(World& world, FireObject& fire, double water, double dt, const Who& who) {
    const content::Material& material = world.materials[static_cast<std::size_t>(fire.material)];
    double temperature = fire.temperature;
    if (material.charge_time <= 0) {
        temperature = material.max_temperature;
    } else if (water > 0) {
        const double lost = water * dt;
        temperature -= lost;
        if (temperature <= 0) {
            fire.burning = false;
            fire.temperature = 0;
            fire.energy = 0;
            note(world, "extinguish " + who(fire) + " by water, with " + share(fire.fuel) + " left to burn");
            return;
        }
    } else {
        const double rate = static_cast<double>(material.max_temperature) / static_cast<double>(material.charge_time);
        const double gained = rate * dt;
        temperature += gained;
    }
    fire.temperature = temperature < material.max_temperature ? static_cast<float>(temperature) : material.max_temperature;
    const double whole = static_cast<double>(material.max_temperature) * material.burn_time;
    if (whole > 0) {
        const double burnt = fire.temperature * dt;
        fire.fuel -= burnt / whole;
        // A material's burn time is a whole number of ticks, which the sum of the steps may miss
        // by its rounding.
        if (fire.fuel > 1e-9) return;
    }
    fire.fuel = 0;
    fire.burning = false;
    fire.out = true;
    fire.temperature = 0;
    fire.energy = 0;
    note(world, "burn out " + who(fire));
}

bool can_burn(const FireObject& fire) { return fire.material >= 0 && !fire.out && fire.active; }

// A fire object a script changes, first kept for the undo of a load that fails.
FireObject& editable(World& world, const FireRef& ref) {
    changed(world);
    world.fire_idle = false;
    if (ref.loose) {
        touch_loose_fires(world);
        return world.loose_fires[ref.index].second;
    }
    touch(world, ref.entity);
    return world.registry.get<Fire>(ref.entity).objects[ref.index];
}

Who who_of(const World& world, const FireRef& ref) {
    return ref.loose ? Who{world, Entity{}, &world.loose_fires[ref.index].first} : Who{world, ref.entity, nullptr};
}

// A fire object in a trace, also one without a material.
std::string named(const World& world, const FireRef& ref) {
    const FireObject& fire = fire_at(world, ref);
    if (fire.material >= 0) return who_of(world, ref)(fire);
    if (ref.loose) return "fire object " + std::to_string(fire.id) + " '" + world.loose_fires[ref.index].first + "' (no material)";
    return label(world, ref.entity) + " fire " + std::to_string(fire.id) + " (no material)";
}

void put_out(World& world, FireObject& fire) {
    fire.burning = false;
    fire.temperature = 0;
    fire.energy = 0;
}

// A script put out a fire of an object, which the mission does not hear of as a stop.
void hear_no_stop(World& world, Entity entity) {
    if (Fire* fire = world.registry.try_get<Fire>(entity); fire && std::ranges::none_of(fire->objects, &FireObject::burning)) fire->reported = false;
}
}

std::int32_t material_index(const World& world, std::string_view name) {
    const auto found = world.material_names.find(lower(name));
    return found == world.material_names.end() ? -1 : found->second;
}

Fire make_fire(const World& world, const std::vector<content::FireChild>& children, const std::array<float, 9>& rotation) {
    Fire fire;
    for (const content::FireChild& child : children) {
        FireObject object;
        object.id = child.id;
        object.material = material_index(world, child.material);
        object.inner = child.inner_radius;
        object.outer = child.outer_radius;
        object.inhouse = child.inhouse;
        // Rows applied to columns, as the renderer places a model.
        for (std::size_t row = 0; row < 3; ++row) {
            double sum = 0;
            for (std::size_t k = 0; k < 3; ++k) {
                const double product = static_cast<double>(rotation[row * 3 + k]) * child.position[k];
                sum += product;
            }
            object.offset[row] = static_cast<float>(sum);
        }
        fire.objects.push_back(object);
    }
    fire.facing = facing_of(rotation);
    return fire;
}

void ignite(World& world, Entity entity, std::size_t index, std::string_view how) {
    touch(world, entity);
    changed(world);
    Fire& fire = world.registry.get<Fire>(entity);
    FireObject& object = fire.objects[index];
    object.burning = true;
    object.temperature = 0;
    world.fire_idle = false;
    note(world, "ignite " + Who{world, entity, nullptr}(object) + ": " + std::string(how));
}

bool burn(World& world, Entity entity, std::string_view how) {
    Fire* fire = world.registry.try_get<Fire>(entity);
    if (!fire) return false;
    bool any = false;
    for (std::size_t i = 0; i < fire->objects.size(); ++i) {
        const FireObject& object = fire->objects[i];
        if (!can_burn(object) || object.burning) continue;
        ignite(world, entity, i, how);
        any = true;
    }
    return any;
}

void stop_burning(World& world, Entity entity, std::string_view how) {
    if (!world.registry.all_of<Fire>(entity)) return;
    touch(world, entity);
    changed(world);
    world.fire_idle = false;
    Fire* fire = &world.registry.get<Fire>(entity);
    for (FireObject& object : fire->objects) {
        if (!object.burning) continue;
        object.burning = false;
        object.temperature = 0;
        object.energy = 0;
        note(world, "extinguish " + Who{world, entity, nullptr}(object) + ": " + std::string(how));
    }
    hear_no_stop(world, entity);
}

bool burns(const World& world, Entity entity) {
    const Fire* fire = world.registry.try_get<Fire>(entity);
    return fire && std::ranges::any_of(fire->objects, &FireObject::burning);
}

std::int32_t burnt_state(const World& world, Entity entity) {
    const Fire* fire = world.registry.try_get<Fire>(entity);
    if (!fire) return unburned;
    bool any = false, all = true, half = false;
    for (const FireObject& object : fire->objects) {
        if (object.material < 0) continue;
        any = true;
        all = all && object.out;
        half = half || object.out || object.fuel < 0.5;
    }
    if (any && all) return full_burned;
    return half ? half_burned : unburned;
}

std::size_t active_fires(const World& world, Entity entity) {
    const Fire* fire = world.registry.try_get<Fire>(entity);
    return fire ? static_cast<std::size_t>(std::ranges::count_if(fire->objects, can_burn)) : 0;
}

bool burns_inside(const World& world, Entity entity, bool inside) {
    const Fire* fire = world.registry.try_get<Fire>(entity);
    return fire && std::ranges::any_of(fire->objects, [&](const FireObject& object) { return object.burning && object.inhouse == inside; });
}

bool fire_alive(const World& world, const FireRef& ref) {
    if (ref.loose) return ref.index < world.loose_fires.size();
    if (!alive(world, ref.entity)) return false;
    const Fire* fire = world.registry.try_get<Fire>(ref.entity);
    return fire && ref.index < fire->objects.size();
}

const FireObject& fire_at(const World& world, const FireRef& ref) {
    if (ref.loose) return world.loose_fires[ref.index].second;
    return world.registry.get<Fire>(ref.entity).objects[ref.index];
}

Vec3 fire_place(const World& world, const FireRef& ref) {
    if (ref.loose) return world.loose_fires[ref.index].second.offset;
    return place_of(world, ref.entity, fire_at(world, ref));
}

void touch_loose_fires(World& world) {
    if (world.journal && !world.journal->loose_fires) world.journal->loose_fires = world.loose_fires;
}

bool light(World& world, const FireRef& ref, std::string_view how) {
    const FireObject& fire = fire_at(world, ref);
    std::string why;
    if (fire.material < 0) why = "it has no material";
    else if (!fire.active) why = "it is switched off";
    else if (fire.out) why = "it has burnt out";
    else if (fire.burning) why = "it burns already";
    if (!why.empty()) {
        note(world, std::string(how) + " " + named(world, ref) + ": " + why);
        return false;
    }
    FireObject& lit = editable(world, ref);
    lit.burning = true;
    lit.temperature = 0;
    note(world, "ignite " + who_of(world, ref)(lit) + ": " + std::string(how));
    return true;
}

void set_fire_active(World& world, const FireRef& ref, bool active) {
    FireObject& fire = editable(world, ref);
    const std::string name = named(world, ref);
    if (fire.active == active) {
        note(world, "switch " + name + (active ? " on: it is on" : " off: it is off"));
        return;
    }
    fire.active = active;
    if (active) {
        fire.burning = std::exchange(fire.resumes, false);
        // The mission is not told of a fire that burns again, as on the original.
        if (fire.burning && !ref.loose) world.registry.get<Fire>(ref.entity).reported = true;
        note(world, "switch " + name + " on" + (fire.burning ? ", which burns again" : ""));
        return;
    }
    fire.resumes = fire.burning;
    put_out(world, fire);
    if (!ref.loose) hear_no_stop(world, ref.entity);
    note(world, "switch " + name + " off" + (fire.resumes ? ", which puts it out" : ""));
}

void set_fire_temperature(World& world, const FireRef& ref, float temperature) {
    const FireObject& fire = fire_at(world, ref);
    if (!fire.burning) {
        note(world, "temperature of " + named(world, ref) + " not set to " + amount(temperature) + ": it does not burn");
        return;
    }
    const float maximum = world.materials[static_cast<std::size_t>(fire.material)].max_temperature;
    FireObject& set = editable(world, ref);
    set.temperature = temperature < maximum ? temperature : maximum;
    note(world, "temperature of " + who_of(world, ref)(set) + " set to " + amount(set.temperature) + (temperature > maximum ? ", its material's maximum" : ""));
}

void set_fire_fuel(World& world, const FireRef& ref, double fuel) {
    editable(world, ref).fuel = fuel > 0 ? fuel : 0;
    note(world, named(world, ref) + " has " + share(fire_at(world, ref).fuel) + " left to burn");
}

void set_fire_material(World& world, const FireRef& ref, std::int32_t material) {
    const std::string name = named(world, ref);
    editable(world, ref).material = material;
    note(world, name + " is now of " + world.materials[static_cast<std::size_t>(material)].name);
}

void restart_fire(World& world, const FireRef& ref) {
    FireObject& fire = editable(world, ref);
    put_out(world, fire);
    fire.out = false;
    fire.fuel = 1;
    fire.resumes = false;
    note(world, "restart " + named(world, ref));
}

void destroy_vehicle(World& world, Entity vehicle, std::string_view why) {
    if (world.registry.get<Cabin>(vehicle).destroyed) {
        note(world, "destroy " + label(world, vehicle) + " (" + std::string(why) + "): it is destroyed already");
        return;
    }
    touch(world, vehicle);
    changed(world);
    Cabin& cabin = world.registry.get<Cabin>(vehicle);
    cabin.destroyed = true;
    cabin.energy = 0;
    if (Heat* heat = world.registry.try_get<Heat>(vehicle)) heat->energy = 0;
    note(world, "destroy " + label(world, vehicle) + ": " + std::string(why));
}

void set_energy(World& world, Entity vehicle, float energy, std::string_view why) {
    touch(world, vehicle);
    changed(world);
    Cabin& cabin = world.registry.get<Cabin>(vehicle);
    const float before = cabin.energy;
    cabin.energy = energy < cabin.max_energy ? energy : cabin.max_energy;
    if (cabin.energy < 0) cabin.energy = 0;
    note(world, "energy of " + label(world, vehicle) + " " + amount(before) + " to " + amount(cabin.energy) + " (" + std::string(why) + ")" +
                    (cabin.destroyed ? ": it is destroyed and stays so" : ""));
    if (cabin.energy <= 0 && !cabin.destroyed) destroy_vehicle(world, vehicle, "no energy is left");
}

void explode(World& world, Entity entity, std::string_view how) {
    note(world, "explode " + label(world, entity) + " (" + std::string(how) + "): the blast is not simulated");
    if (world.registry.get<Identity>(entity).kind == Kind::vehicle && world.registry.all_of<Cabin>(entity)) {
        destroy_vehicle(world, entity, "it exploded");
        return;
    }
    const Fire* fire = world.registry.try_get<Fire>(entity);
    bool any = false;
    for (std::size_t i = 0; fire && i < fire->objects.size(); ++i) {
        const FireObject& object = fire->objects[i];
        if (!can_burn(object) || !world.materials[static_cast<std::size_t>(object.material)].explode) continue;
        FireObject& blown = editable(world, {entity, static_cast<std::uint32_t>(i), false});
        put_out(world, blown);
        blown.out = true;
        note(world, "explode " + Who{world, entity, nullptr}(blown) + ": it is out");
        any = true;
        fire = world.registry.try_get<Fire>(entity);
    }
    if (!any) note(world, "explode " + label(world, entity) + ": nothing of it explodes");
}

void injure(World& world, Entity person, std::string_view why, Injury injury) {
    const Traits& traits = world.registry.get<Traits>(person);
    if (traits.dead || traits.injured) {
        note(world, "injure " + label(world, person) + " (" + std::string(why) + "): it is " + (traits.dead ? "dead" : "injured") + " already");
        return;
    }
    touch(world, person);
    changed(world);
    Traits& hurt_now = world.registry.get<Traits>(person);
    hurt_now.injured = true;
    hurt_now.injury = injury;
    hurt_now.health = 0;
    if (hurt_now.drain <= 0) hurt_now.drain = world.injury_drain;
    if (hurt_now.gain <= 0) hurt_now.gain = treat_gain;
    // The original classifies one shot at once, and any other when it is treated.
    if (injury == Injury::shot) hurt_now.classified = true;
    count_harm(world, person, false);
    note(world, "injure " + label(world, person) + " (" + std::string(why) + "), losing " + amount(hurt_now.drain) + " life a second");
}

void hurt(World& world, Entity person, float health, std::string_view why, Injury injury) {
    const Traits& traits = world.registry.get<Traits>(person);
    if (traits.dead || traits.injured) {
        note(world, "hurt " + label(world, person) + " by " + amount(health) + " (" + std::string(why) + "): it is " + (traits.dead ? "dead" : "injured") + " already");
        return;
    }
    touch(world, person);
    changed(world);
    Traits& hurt_now = world.registry.get<Traits>(person);
    const double left = static_cast<double>(hurt_now.health) - health;
    hurt_now.health = left > 0 ? static_cast<float>(left) : 0.0f;
    note(world, "hurt " + label(world, person) + " by " + amount(health) + " (" + std::string(why) + "): health " + amount(hurt_now.health));
    if (hurt_now.health <= 0) injure(world, person, "no health is left", injury);
}

void kill(World& world, Entity person, std::string_view why) {
    if (world.registry.get<Traits>(person).dead) {
        note(world, "kill " + label(world, person) + " (" + std::string(why) + "): it is dead already");
        return;
    }
    touch(world, person);
    changed(world);
    Traits& traits = world.registry.get<Traits>(person);
    if (!traits.injured) count_harm(world, person, false);
    traits.dead = true;
    traits.injured = true;
    traits.life = 0;
    traits.health = 0;
    count_harm(world, person, true);
    note(world, "die " + label(world, person) + " (" + std::string(why) + ")");
}

Vec3 fire_point(const World& world, Entity target, bool flame, Vec3 near) {
    const Vec3 at = world.registry.get<Position>(target).value;
    const Fire* fire = world.registry.try_get<Fire>(target);
    if (!fire || fire->objects.empty()) return at;
    const FireObject* chosen = nullptr;
    double best = 0;
    for (const bool only_burning : {true, false}) {
        for (const FireObject& object : fire->objects) {
            if (only_burning && !object.burning) continue;
            const double d2 = distance2(place_of(world, target, object), near);
            if (chosen && d2 >= best) continue;
            chosen = &object;
            best = d2;
        }
        if (chosen) break;
    }
    const Vec3 flame_at = place_of(world, target, *chosen);
    if (flame) return flame_at;
    const double half_way = (static_cast<double>(chosen->inner) + chosen->outer) / 2;
    const double cap = static_cast<double>(world.hose_reach) * 0.75;
    const double distance = std::min(half_way, cap);
    double dx = static_cast<double>(near[0]) - flame_at[0];
    double dy = static_cast<double>(near[1]) - flame_at[1];
    const double xx = dx * dx;
    const double yy = dy * dy;
    const double length = std::sqrt(xx + yy);
    if (length > 0) {
        dx /= length;
        dy /= length;
    } else {
        dx = 1;
        dy = 0;
    }
    const double x = flame_at[0] + dx * distance;
    const double y = flame_at[1] + dy * distance;
    return {static_cast<float>(x), static_cast<float>(y), at[2]};
}

float cannon_water(std::int32_t type) {
    switch (type) {
    case 8:
    case 11: return 25;
    case 10: return 30;
    default: return 70;
    }
}

bool within_cannon(const World& world, Entity vehicle, Entity target) {
    const Vec3 at = world.registry.get<Position>(vehicle).value;
    const double reach2 = static_cast<double>(world.cannon_reach) * world.cannon_reach;
    const Fire* fire = world.registry.try_get<Fire>(target);
    if (!fire || fire->objects.empty()) return distance2(world.registry.get<Position>(target).value, at) <= reach2;
    return std::ranges::any_of(fire->objects, [&](const FireObject& object) { return object.material >= 0 && distance2(place_of(world, target, object), at) <= reach2; });
}

bool hydrant(const World& world, Entity entity) {
    const Identity& identity = world.registry.get<Identity>(entity);
    return identity.kind == Kind::object && lower(identity.prototype).find("hydrant") != std::string::npos;
}

std::optional<std::size_t> used_connector(const World& world, Entity vehicle, Entity person) {
    const Cabin* cabin = world.registry.try_get<Cabin>(vehicle);
    if (!cabin) return std::nullopt;
    for (std::size_t i = 0; i < cabin->hoses.size(); ++i) {
        if (cabin->hoses[i] == person) return i;
    }
    return std::nullopt;
}

bool connector_free(const World& world, Entity vehicle) {
    const Cabin* cabin = world.registry.try_get<Cabin>(vehicle);
    if (!cabin || !cabin->connectors) return false;
    for (std::size_t i = 0; i < cabin->connectors->size(); ++i) {
        if (i >= cabin->hoses.size() || !cabin->hoses[i]) return true;
    }
    return false;
}

void connect_hose(World& world, Entity person, Entity hydrant, std::string_view how) {
    touch(world, person);
    touch(world, hydrant);
    changed(world);
    const std::uint32_t id = world.next_hose++;
    world.registry.emplace_or_replace<Hose>(person, id, hydrant);
    std::string where;
    if (Cabin* cabin = world.registry.try_get<Cabin>(hydrant)) {
        // The free connector nearest the person.
        const Vec3 at = world.registry.get<Position>(person).value;
        cabin->hoses.resize(cabin->connectors->size());
        std::optional<std::size_t> chosen;
        double best = 0;
        for (std::size_t i = 0; i < cabin->hoses.size(); ++i) {
            if (cabin->hoses[i]) continue;
            const double d2 = distance2(connector_point(world, hydrant, i), at);
            if (chosen && d2 >= best) continue;
            chosen = i;
            best = d2;
        }
        cabin->hoses[*chosen] = person;
        where = " connector " + std::to_string(*chosen);
    } else {
        world.registry.emplace_or_replace<Hose>(hydrant, id, person);
    }
    note(world, "hose " + std::to_string(id) + " joins " + label(world, person) + " to " + label(world, hydrant) + where + " (" + std::string(how) + ")");
}

void disconnect_hose(World& world, Entity entity, std::string_view why) {
    // A vehicle's connectors: each person joined to it is taken off.
    if (const Cabin* cabin = world.registry.try_get<Cabin>(entity)) {
        std::vector<Entity> joined;
        for (const std::optional<Entity>& person : cabin->hoses) {
            if (person) joined.push_back(*person);
        }
        for (const Entity person : joined) disconnect_hose(world, person, why);
        return;
    }
    const Hose* hose = world.registry.try_get<Hose>(entity);
    if (!hose) return;
    const Hose taken = *hose;
    touch(world, entity);
    if (world.registry.valid(taken.other)) touch(world, taken.other);
    changed(world);
    world.registry.remove<Hose>(entity);
    if (world.registry.valid(taken.other)) {
        if (Cabin* cabin = world.registry.try_get<Cabin>(taken.other)) {
            for (std::optional<Entity>& person : cabin->hoses) {
                if (person == entity) person.reset();
            }
        } else {
            world.registry.remove<Hose>(taken.other);
        }
    }
    note(world, "hose " + std::to_string(taken.id) + " off " + label(world, entity) + ": " + std::string(why));
}

// A person sprays its object's fire objects that lie within its tool's reach of where it stands,
// in x and y. An extinguish starts while one of them burns and is done when none does; a cool
// starts while the object does not burn and one of them can still burn, and is done when the
// object burns. Either needs an extinguisher, or a hose joined to a hydrant, and is done when the
// person no longer has it or the object is deleted (all chosen without evidence, probe 35).
std::string spray_refusal(const World& world, Entity person, const Action& action) {
    const std::string who = label(world, person);
    if (!alive(world, action.object)) return "its object " + action.object_label + " was deleted";
    const float reach = reach_of(world, person);
    if (reach <= 0) {
        if (world.registry.all_of<Cabin>(person)) return who + " is destroyed";
        const Traits* traits = world.registry.try_get<Traits>(person);
        if (traits && traits->tool == Tool::hose) return who + "'s hose is joined to no hydrant";
        return who + " holds no extinguisher or hose";
    }
    const Entity target = action.object;
    const Fire* fire = world.registry.try_get<Fire>(target);
    const Vec3 at = world.registry.get<Position>(person).value;
    const double reach2 = static_cast<double>(reach) * reach;
    bool burning = false, burnable = false;
    for (std::size_t i = 0; fire && i < fire->objects.size(); ++i) {
        const FireObject& object = fire->objects[i];
        if (distance2(place_of(world, target, object), at) > reach2) continue;
        burning = burning || object.burning;
        burnable = burnable || can_burn(object);
    }
    const std::string within = " within " + amount(reach) + " of " + who;
    if (action.type == Action::Type::extinguish) return burning ? std::string() : "nothing of " + label(world, target) + within + " burns";
    if (burns(world, target)) return label(world, target) + " burns";
    return burnable ? std::string() : "nothing of " + label(world, target) + within + " can burn";
}

bool spray_done(World& world, Entity person, const Action& action) {
    const std::string why = spray_refusal(world, person, action);
    if (why.empty()) return false;
    note(world, "stop " + label(world, person) + " action " + std::to_string(action.id) + ": " + why);
    return true;
}

void idle_cannons(World& world) {
    if (world.fire_idle) return;
    std::vector<Entity> burning;
    bool looked = false;
    for (const auto [vehicle, cabin, commands] : world.registry.view<Cabin, Commands>().each()) {
        if (cabin.destroyed || world.registry.any_of<Removed, Actions, PathFollow>(vehicle)) continue;
        if (!std::ranges::any_of(commands.names, [](const std::string& name) { return lower(name) == "extinguish"; })) continue;
        if (!looked) std::ranges::copy_if(world.spawned, std::back_inserter(burning), [&](Entity entity) { return burns(world, entity); });
        looked = true;
        const Vec3 at = world.registry.get<Position>(vehicle).value;
        std::optional<Entity> nearest;
        double best = static_cast<double>(world.cannon_reach) * world.cannon_reach;
        for (const Entity entity : burning) {
            for (const FireObject& object : world.registry.get<Fire>(entity).objects) {
                const double d2 = distance2(place_of(world, entity, object), at);
                if (!object.burning || d2 > best || (nearest && d2 == best)) continue;
                nearest = entity;
                best = d2;
            }
        }
        if (nearest) push(world, vehicle, Insert::append, Action{.type = Action::Type::extinguish, .object = *nearest, .object_label = label(world, *nearest), .energy = cannon_water(cabin.type)});
    }
}

std::vector<FireEvent> fire_step(World& world) {
    std::vector<FireEvent> events;
    if (world.fire_idle) {
        ++world.fires.idle;
        return events;
    }
    ++world.fires.steps;
    const double dt = static_cast<double>(world.step_ms) / 1000;

    Field field;
    const auto add_source = [&](Vec3 at, const FireObject& object) {
        if (object.burning && object.temperature > 0) field.add({at, object.temperature, object.outer, &object});
    };
    std::size_t burning = 0;
    for (const Entity entity : world.spawned) {
        if (const Fire* fire = world.registry.try_get<Fire>(entity)) {
            for (const FireObject& object : fire->objects) {
                add_source(place_of(world, entity, object), object);
                burning += object.burning;
            }
        }
    }
    for (const auto& [name, object] : world.loose_fires) {
        add_source(object.offset, object);
        burning += object.burning;
    }
    world.fires.most_burning = std::max(world.fires.most_burning, burning);

    // Water from every person spraying, by object and fire object.
    std::map<Entity, std::vector<double>> water;
    for (const Entity entity : world.spawned) {
        const auto* actions = world.registry.try_get<Actions>(entity);
        if (!actions) continue;
        const Action& action = actions->queue.front();
        if (!action.started || (action.type != Action::Type::extinguish && action.type != Action::Type::cool) || !spray_refusal(world, entity, action).empty()) continue;
        const Fire& fire = world.registry.get<Fire>(action.object);
        const double reach = reach_of(world, entity);
        const double reach2 = reach * reach;
        const Vec3 at = world.registry.get<Position>(entity).value;
        const double amount_each = action.type == Action::Type::extinguish ? action.energy : cool_water(world, entity);
        std::vector<double>& sprayed = water[action.object];
        sprayed.resize(fire.objects.size(), 0);
        for (std::size_t i = 0; i < fire.objects.size(); ++i) {
            if (distance2(place_of(world, action.object, fire.objects[i]), at) <= reach2) sprayed[i] += amount_each;
        }
    }

    bool active = !field.sources.empty() || !water.empty();
    const auto update = [&](FireObject& object, Vec3 at, double sprayed, const Who& who) {
        if (!can_burn(object)) return;
        if (object.burning) {
            blaze(world, object, sprayed, dt, who);
        } else {
            const content::Material& material = world.materials[static_cast<std::size_t>(object.material)];
            const double received = sprayed > 0 ? 0 : feel(field, at, object.inner, material.resistance, &object);
            warm(world, object, received, sprayed, dt, who);
        }
        const bool cooling = object.energy > 0 && world.materials[static_cast<std::size_t>(object.material)].cooling > 0;
        active = active || object.burning || cooling;
    };
    for (const Entity entity : world.spawned) {
        if (Fire* fire = world.registry.try_get<Fire>(entity)) {
            const auto sprayed = water.find(entity);
            for (std::size_t i = 0; i < fire->objects.size(); ++i) {
                FireObject& object = fire->objects[i];
                if (!can_burn(object)) continue;
                const double on = sprayed == water.end() ? 0 : sprayed->second[i];
                update(object, place_of(world, entity, object), on, Who{world, entity, nullptr});
            }
            const bool now = std::ranges::any_of(fire->objects, &FireObject::burning);
            if (now != fire->reported) {
                fire->reported = now;
                events.push_back({entity, now ? FireEvent::What::starts : FireEvent::What::stops});
            }
            const bool full = burnt_state(world, entity) == full_burned;
            if (full && !fire->fullburned) events.push_back({entity, FireEvent::What::fullburned});
            fire->fullburned = full;
        }
        Heat* heat = world.registry.try_get<Heat>(entity);
        if (!heat || field.sources.empty() || world.registry.all_of<Inside>(entity)) {
            // Without sources a vehicle still cools.
            if (heat && heat->energy > 0 && world.registry.get<Identity>(entity).kind == Kind::vehicle) {
                const content::Material& material = world.materials[static_cast<std::size_t>(heat->material)];
                const double lost = static_cast<double>(material.cooling) * dt;
                const double left = static_cast<double>(heat->energy) - lost;
                heat->energy = left > 0 ? static_cast<float>(left) : 0.0f;
                active = active || (heat->energy > 0 && material.cooling > 0);
            }
            continue;
        }
        const content::Material& material = world.materials[static_cast<std::size_t>(heat->material)];
        Cabin* cabin = world.registry.try_get<Cabin>(entity);
        if (!cabin || cabin->destroyed) continue;
        const double received = feel(field, world.registry.get<Position>(entity).value, 0, material.resistance, nullptr);
        const double net = received - static_cast<double>(material.cooling);
        const double gained = net * dt;
        const double energy = heat->energy + gained;
        heat->energy = energy > 0 ? static_cast<float>(energy) : 0.0f;
        active = active || heat->energy > 0;
        if (heat->energy < material.combustion) continue;
        destroy_vehicle(world, entity, "its material " + material.name + " reached combustion " + amount(material.combustion) + (material.explode ? "; the explosion is not simulated" : ""));
        if (material.explode) events.push_back({entity, FireEvent::What::explodes});
    }
    for (auto& [name, object] : world.loose_fires) {
        if (object.material < 0) continue;
        update(object, object.offset, 0, Who{world, Entity{}, &name});
    }
    world.fire_idle = !active;
    return events;
}
}
