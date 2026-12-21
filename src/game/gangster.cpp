#include "game/gangster.hpp"
#include <algorithm>
#include <cstdio>
#include <iterator>
#include <string_view>
#include <vector>

// gangster.hpp states the rules. Distances are in double, one operation a statement, as fire's.
namespace game {
namespace {
bool named(std::int32_t behaviour, std::string_view name) {
    return behaviour >= 0 && behaviour < static_cast<std::int32_t>(std::size(behaviour_names)) && behaviour_names[behaviour] == name;
}

bool attacks(std::int32_t behaviour) {
    return named(behaviour, "BEHAVIOUR_GANGSTER_ATTACKSQUAD") || named(behaviour, "BEHAVIOUR_GANGSTER_ATTACKSQUAD_SMART") || named(behaviour, "BEHAVIOUR_GANGSTER_ATTACKALL");
}

double distance2_xy(Vec3 a, Vec3 b) {
    const double x = static_cast<double>(a[0]) - b[0];
    const double y = static_cast<double>(a[1]) - b[1];
    const double xx = x * x;
    const double yy = y * y;
    return xx + yy;
}

// Whether b stands within range, in the scripts' unit, of a in x and y.
bool within(const World& world, Entity a, Entity b, float range) {
    const double reach = static_cast<double>(range) * range_unit;
    const double reach2 = reach * reach;
    return distance2_xy(world.registry.get<Position>(a).value, world.registry.get<Position>(b).value) <= reach2;
}

const Armed defaults{};

const Armed& armed_or_defaults(const World& world, Entity person) {
    const Armed* armed = world.registry.try_get<Armed>(person);
    return armed ? *armed : defaults;
}

void resort(World& world, Entity person) {
    if (armed_or_defaults(world, person).never_resort) return;
    const std::int64_t until = world.now_ms + resort_ms;
    if (armed_or_defaults(world, person).resort_until_ms >= until) return;
    if (!resorting(world, person)) note(world, "resort " + label(world, person));
    arm(world, person).resort_until_ms = until;
}

std::string amount(double value) {
    char text[32];
    std::snprintf(text, sizeof text, "%.2f", value);
    return text;
}
}

bool behaviour_supported(std::int32_t behaviour) {
    return attacks(behaviour) || named(behaviour, "BEHAVIOUR_GANGSTER_CIVILARMED") || named(behaviour, "BEHAVIOUR_GANGSTER_CIVILUNARMED");
}

Armed armed_of(const content::E4mGangster& block) {
    Armed armed;
    armed.reaction_range = block.reaction_range;
    armed.shoot_range = block.shoot_range;
    armed.spread = block.spread;
    armed.shoot_power = block.shoot_power;
    armed.shoot_frequency_ms = static_cast<std::int32_t>(block.shoot_frequency_ms);
    armed.sight_angle = block.sight_angle;
    armed.map_behaviour = block.behaviour;
    armed.civils_flee_range = block.civils_flee_range;
    return armed;
}

std::optional<std::int32_t> behaviour_of_map_index(std::uint32_t index) {
    constexpr std::string_view items[]{"ATTACKALL",   "ATTACKSQUAD", "GUARDHOSTAGE", "GUARDPASSAGE",        "CIVILARMED",
                                       "CIVILUNARMED", "THROWSTONES", "FISTFIGHT",    "ATTACKSQUAD_SMART", "THROWMOLOTOV"};
    if (index >= std::size(items)) return std::nullopt;
    for (std::size_t i = 0; i < std::size(behaviour_names); ++i) {
        if (behaviour_names[i] == "BEHAVIOUR_GANGSTER_" + std::string(items[index])) return static_cast<std::int32_t>(i);
    }
    return std::nullopt;
}

Armed& arm(World& world, Entity person) {
    touch(world, person);
    changed(world);
    return world.registry.get_or_emplace<Armed>(person);
}

std::string shoot_refusal(const World& world, Entity shooter) {
    const Traits* traits = world.registry.try_get<Traits>(shooter);
    if (!traits) return "it is not a person";
    if (traits->dead) return "it is dead";
    if (traits->injured) return "it is injured";
    if (traits->arrested) return "it is arrested";
    if (traits->tool != Tool::pistol && traits->tool != Tool::rifle) return std::string("it holds ") + tool_names[static_cast<int>(traits->tool)];
    if (const Held* held = world.registry.try_get<Held>(shooter)) return "it is held by " + label(world, held->by);
    if (const Inside* inside = world.registry.try_get<Inside>(shooter)) return "it is inside " + label(world, inside->vehicle);
    if (world.registry.all_of<Hidden>(shooter)) return "it is hidden";
    return {};
}

std::string target_refusal(const World& world, Entity target, std::string_view shown) {
    if (!alive(world, target)) return "its target " + std::string(shown) + " was deleted";
    const Traits* traits = world.registry.try_get<Traits>(target);
    if (!traits) return label(world, target) + " is not a person";
    if (traits->dead) return label(world, target) + " is dead";
    if (traits->injured) return label(world, target) + " is injured";
    if (const Inside* inside = world.registry.try_get<Inside>(target)) return label(world, target) + " is inside " + label(world, inside->vehicle);
    if (world.registry.all_of<Hidden>(target)) return label(world, target) + " is hidden";
    return {};
}

bool start_shooting(World& world, Entity shooter, Action& action) {
    std::string refused = shoot_refusal(world, shooter);
    if (refused.empty() && action.object == shooter) refused = "it is its own target";
    if (refused.empty()) refused = target_refusal(world, action.object, action.object_label);
    if (!refused.empty()) {
        note(world, "fail " + label(world, shooter) + " action " + std::to_string(action.id) + " shoot: " + refused);
        return false;
    }
    // The countdown to the next shot.
    action.remaining_ms = 0;
    return true;
}

bool shooting_done(World& world, Entity shooter, Action& action) {
    std::string refused = shoot_refusal(world, shooter);
    if (refused.empty()) refused = target_refusal(world, action.object, action.object_label);
    if (!refused.empty()) {
        note(world, "stop shooting " + label(world, shooter) + ": " + refused);
        return true;
    }
    action.remaining_ms -= world.step_ms;
    if (action.remaining_ms > 0) return false;
    const Armed& armed = armed_or_defaults(world, shooter);
    action.remaining_ms = armed.shoot_frequency_ms;
    const Entity target = action.object;
    const Traits& traits = world.registry.get<Traits>(target);
    const float resistance = (traits.resistance_set >> injure_shot) & 1 ? traits.resistance[injure_shot] : 0.0f;
    const double damage = static_cast<double>(armed.shoot_power) - resistance;
    note(world, "shot " + label(world, shooter) + " at " + label(world, target) + " for " + amount(damage > 0 ? damage : 0));
    world.hits.push_back({shooter, target, world.registry.get<Position>(target).value});
    hurt(world, target, damage > 0 ? static_cast<float>(damage) : 0.0f, std::string(injure_reasons[injure_shot]) + " by " + label(world, shooter), Injury::shot);
    resort(world, target);
    return false;
}

void handle_weapon(World& world, Entity person, const Action& action) {
    const std::string how = "action " + std::to_string(action.id);
    Traits* traits = world.registry.try_get<Traits>(person);
    if (!traits) {
        note(world, "fail " + label(world, person) + " " + how + ": it is not a person");
        return;
    }
    const Tool tool = traits->tool;
    switch (action.type) {
    case Action::Type::aim:
        if (tool != Tool::rifle) note(world, "aim " + label(world, person) + " failed: it holds no rifle");
        else if (armed_or_defaults(world, person).aiming) note(world, "aim " + label(world, person) + ": it aims already");
        else {
            arm(world, person).aiming = true;
            note(world, "aim " + label(world, person) + " (" + how + ")");
        }
        break;
    case Action::Type::end_aim:
        if (!armed_or_defaults(world, person).aiming) note(world, "end aiming " + label(world, person) + ": it does not aim");
        else {
            arm(world, person).aiming = false;
            note(world, "end aiming " + label(world, person) + " (" + how + ")");
        }
        break;
    case Action::Type::draw:
        if (action.flag && tool == Tool::none) set_tool(world, person, Tool::pistol, how);
        else if (!action.flag && tool == Tool::pistol) set_tool(world, person, Tool::none, how);
        else note(world, std::string(action.flag ? "draw a pistol" : "put the pistol away") + " " + label(world, person) + " failed: it holds " + tool_names[static_cast<int>(tool)]);
        break;
    default: break;
    }
}

bool resorting(const World& world, Entity person) {
    const Armed* armed = world.registry.try_get<Armed>(person);
    return armed && world.now_ms < armed->resort_until_ms;
}

void gangster_step(World& world, const std::function<bool(Entity)>& psychologist) {
    // Nothing here spawns or deletes, so the passes run over the list itself.
    const std::vector<Entity>& pass = world.spawned;
    std::vector<Entity> attackers;
    for (const Entity entity : pass) {
        const Armed* armed = world.registry.try_get<Armed>(entity);
        if (armed && alive(world, entity) && attacks(armed->behaviour) && shoot_refusal(world, entity).empty()) attackers.push_back(entity);
    }
    if (attackers.empty()) return;
    bool pushed = false;
    for (const Entity entity : attackers) {
        if (world.registry.all_of<Actions>(entity)) continue;
        const Armed* armed = &world.registry.get<Armed>(entity);
        const bool all = named(armed->behaviour, "BEHAVIOUR_GANGSTER_ATTACKALL");
        const auto can_attack = [&](Entity target) {
            if (target == entity || !alive(world, target) || !target_refusal(world, target, "").empty() || !within(world, entity, target, armed->shoot_range)) return false;
            return !psychologist(target) || armed->shoot_at_psychologist;
        };
        std::optional<Entity> chosen;
        if (armed->primary && can_attack(*armed->primary)) chosen = armed->primary;
        const bool primary = chosen.has_value();
        double nearest = 0;
        for (std::size_t i = 0; !primary && i < pass.size(); ++i) {
            const Entity other = pass[i];
            const Traits* traits = world.registry.try_get<Traits>(other);
            if (!traits || !(traits->role == 2 || (all && traits->role == 1)) || !can_attack(other)) continue;
            const double d2 = distance2_xy(world.registry.get<Position>(entity).value, world.registry.get<Position>(other).value);
            if (!chosen || d2 < nearest) {
                chosen = other;
                nearest = d2;
            }
        }
        if (!chosen) continue;
        note(world, "attack " + label(world, entity) + ": " + label(world, *chosen));
        push(world, entity, Insert::append, Action{.type = Action::Type::shoot, .object = *chosen, .object_label = label(world, *chosen)});
        pushed = true;
    }
    for (const Entity entity : pass) {
        if (!alive(world, entity)) continue;
        const Traits* traits = world.registry.try_get<Traits>(entity);
        if (!traits || traits->role != 1 || traits->injured || world.registry.any_of<Inside, Held>(entity)) continue;
        const bool near = std::ranges::any_of(attackers, [&](Entity attacker) {
            const float range = world.registry.get<Armed>(attacker).civils_flee_range;
            return attacker != entity && range > 0 && within(world, attacker, entity, range);
        });
        if (near) resort(world, entity);
    }
    if (pushed) settle(world);
}
}
