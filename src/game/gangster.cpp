#include "game/gangster.hpp"
#include <algorithm>
#include <cstdio>
#include <iterator>
#include <string_view>
#include <vector>

// gangster.hpp states the rules. Distances are in double, one operation a statement, as fire's.
namespace game {
namespace {
bool shoots(std::int32_t behaviour) {
    return behaviour == attack_all || behaviour == attack_squad || behaviour == attack_squad_smart || behaviour == guard_hostage || behaviour == guard_passage;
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

bool behaviour_supported(std::int32_t behaviour) { return behaviour >= 0 && behaviour < gangster_behaviours; }

std::optional<std::int32_t> behaviour_of(const World& world, Entity person) {
    if (const Armed* armed = world.registry.try_get<Armed>(person); armed && armed->behaviour >= 0) return armed->behaviour;
    const Traits* traits = world.registry.try_get<Traits>(person);
    constexpr std::int32_t gangster = 3;
    if (traits && traits->role == gangster) return attack_squad;
    return std::nullopt;
}

Armed armed_of(const content::E4mGangster& block) {
    Armed armed;
    armed.reaction_range = block.reaction_range;
    armed.shoot_range = block.shoot_range;
    armed.spread = block.spread;
    armed.shoot_power = block.shoot_power;
    armed.shoot_frequency_ms = static_cast<std::int32_t>(block.shoot_frequency_ms);
    armed.sight_angle = block.sight_angle;
    armed.behaviour = static_cast<std::int32_t>(std::min<std::uint32_t>(block.behaviour, 0x7fffffff));
    armed.civils_flee_range = block.civils_flee_range;
    return armed;
}

Armed& arm(World& world, Entity person) {
    touch(world, person);
    changed(world);
    return world.registry.get_or_emplace<Armed>(person);
}

std::string attack_refusal(const World& world, Entity attacker) {
    const Traits* traits = world.registry.try_get<Traits>(attacker);
    if (!traits) return "it is not a person";
    if (traits->dead) return "it is dead";
    if (traits->injured) return "it is injured";
    if (traits->arrested) return "it is arrested";
    if (const Held* held = world.registry.try_get<Held>(attacker)) return "it is held by " + label(world, held->by);
    if (const Inside* inside = world.registry.try_get<Inside>(attacker)) return "it is inside " + label(world, inside->vehicle);
    if (world.registry.all_of<Hidden>(attacker)) return "it is hidden";
    return {};
}

std::string shoot_refusal(const World& world, Entity shooter) {
    std::string refused = attack_refusal(world, shooter);
    if (!refused.empty()) return refused;
    const Tool tool = world.registry.get<Traits>(shooter).tool;
    if (tool != Tool::pistol && tool != Tool::rifle) return std::string("it holds ") + tool_names[static_cast<int>(tool)];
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

// Objects are shot at as well: the kidnapper on the screen of the tutorial's last house is one.
std::string shot_refusal(const World& world, const Action& action) {
    const Entity target = action.object;
    if (alive(world, target) && world.registry.get<Identity>(target).kind == Kind::object && !world.registry.all_of<Hidden>(target)) return {};
    return target_refusal(world, target, action.object_label);
}

bool start_shooting(World& world, Entity shooter, Action& action) {
    std::string refused = shoot_refusal(world, shooter);
    if (refused.empty() && action.object == shooter) refused = "it is its own target";
    if (refused.empty()) refused = shot_refusal(world, action);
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
    if (refused.empty()) refused = shot_refusal(world, action);
    if (!refused.empty()) {
        note(world, "stop shooting " + label(world, shooter) + ": " + refused);
        return true;
    }
    action.remaining_ms -= world.step_ms;
    if (action.remaining_ms > 0) return false;
    const Armed& armed = armed_or_defaults(world, shooter);
    action.remaining_ms = armed.shoot_frequency_ms;
    const Entity target = action.object;
    const Traits* traits = world.registry.try_get<Traits>(target);
    // An object has no life to lose: the mission hears of the hit, and one shot is all (chosen
    // without evidence).
    if (!traits) {
        note(world, "shot " + label(world, shooter) + " at " + label(world, target));
        world.hits.push_back({shooter, target, world.registry.get<Position>(target).value});
        return true;
    }
    const float resistance = (traits->resistance_set >> injure_shot) & 1 ? traits->resistance[injure_shot] : 0.0f;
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

bool start_fight(World& world, Entity fighter, Action& action) {
    std::string refused = attack_refusal(world, fighter);
    if (refused.empty() && action.object == fighter) refused = "it is its own target";
    if (refused.empty()) refused = target_refusal(world, action.object, action.object_label);
    if (!refused.empty()) {
        note(world, "fail " + label(world, fighter) + " action " + std::to_string(action.id) + " fight: " + refused);
        return false;
    }
    return true;
}

bool fight_done(World& world, Entity fighter, Action& action) {
    std::string refused = attack_refusal(world, fighter);
    if (refused.empty()) refused = target_refusal(world, action.object, action.object_label);
    constexpr double apart = 2 * fight_reach / range_unit;
    if (refused.empty() && !within(world, fighter, action.object, static_cast<float>(apart))) refused = label(world, action.object) + " is out of reach";
    if (!refused.empty()) {
        note(world, "stop fighting " + label(world, fighter) + ": " + refused);
        return true;
    }
    const Entity target = action.object;
    if (!world.registry.all_of<Actions>(target) && attack_refusal(world, target).empty()) {
        push(world, target, Insert::append, Action{.type = Action::Type::fight, .object = fighter, .object_label = label(world, fighter)});
    }
    if (const std::int64_t lost = draw_below(world, 5); lost > 0) hurt(world, target, static_cast<float>(lost), "a fight with " + label(world, fighter), Injury::other);
    return false;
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
        if (!alive(world, entity)) continue;
        const std::int32_t behaviour = behaviour_of(world, entity).value_or(civil_unarmed);
        if ((shoots(behaviour) || behaviour == throw_stones || behaviour == fist_fight) && attack_refusal(world, entity).empty()) attackers.push_back(entity);
    }
    const auto fight = [&](Entity entity, Entity target) {
        note(world, "attack " + label(world, entity) + ": " + label(world, target));
        push(world, entity, Insert::newlist, Action{.type = Action::Type::fight, .object = target, .object_label = label(world, target)});
    };
    // One going to its target fights it as soon as it is near.
    for (const Entity entity : attackers) {
        const Actions* actions = world.registry.try_get<Actions>(entity);
        if (!actions || behaviour_of(world, entity) != fist_fight) continue;
        const Action& going = actions->queue.front();
        if (going.type != Action::Type::move || going.door || going.object == Entity{} || !target_refusal(world, going.object, going.object_label).empty()) continue;
        if (within(world, entity, going.object, static_cast<float>(fight_reach / range_unit))) fight(entity, going.object);
    }
    const bool deciding = world.now_ms % (5 * world.step_ms) == 0;
    for (const Entity entity : attackers) {
        if (!deciding || world.registry.all_of<Actions>(entity)) continue;
        const Armed armed = armed_or_defaults(world, entity);
        const std::int32_t behaviour = *behaviour_of(world, entity);
        const float reach = shoots(behaviour) ? armed.shoot_range : armed.reaction_range;
        const auto can_attack = [&](Entity target) {
            if (target == entity || !alive(world, target) || !target_refusal(world, target, "").empty() || !within(world, entity, target, reach)) return false;
            return !psychologist(target) || armed.shoot_at_psychologist;
        };
        std::optional<Entity> chosen;
        if (armed.primary && can_attack(*armed.primary)) chosen = armed.primary;
        const bool primary = chosen.has_value();
        double nearest = 0;
        for (std::size_t i = 0; !primary && i < pass.size(); ++i) {
            const Entity other = pass[i];
            const Traits* traits = world.registry.try_get<Traits>(other);
            if (!traits || !(traits->role == 2 || (behaviour == attack_all && traits->role == 1)) || !can_attack(other)) continue;
            const double d2 = distance2_xy(world.registry.get<Position>(entity).value, world.registry.get<Position>(other).value);
            if (!chosen || d2 < nearest) {
                chosen = other;
                nearest = d2;
            }
        }
        if (!chosen) continue;
        const std::string shown = label(world, *chosen);
        const Vec3 there = world.registry.get<Position>(*chosen).value;
        if (behaviour == fist_fight) {
            if (within(world, entity, *chosen, static_cast<float>(fight_reach / range_unit))) fight(entity, *chosen);
            else push(world, entity, Insert::append, Action{.type = Action::Type::move, .target = there, .object = *chosen, .object_label = shown});
            continue;
        }
        note(world, "attack " + label(world, entity) + ": " + shown);
        if (behaviour == throw_stones) {
            constexpr std::int64_t throw_ms = 3400, rest_ms = 6950;
            constexpr float stone = 10;
            push(world, entity, Insert::append, Action{.type = Action::Type::turn, .target = there, .to_point = true});
            push(world, entity, Insert::append, Action{.type = Action::Type::throw_stone, .remaining_ms = throw_ms, .object = *chosen, .object_label = shown});
            push(world, entity, Insert::append, Action{.type = Action::Type::wait, .remaining_ms = rest_ms});
            hurt(world, *chosen, stone, "a stone of " + label(world, entity), Injury::other);
            continue;
        }
        if (world.registry.get<Traits>(entity).tool == Tool::none) push(world, entity, Insert::append, Action{.type = Action::Type::draw, .flag = true});
        push(world, entity, Insert::append, Action{.type = Action::Type::shoot, .object = *chosen, .object_label = shown});
    }
    for (const Entity entity : pass) {
        if (!alive(world, entity)) continue;
        const Traits* traits = world.registry.try_get<Traits>(entity);
        if (!traits || traits->role != 1 || traits->injured || world.registry.any_of<Inside, Held>(entity)) continue;
        const bool near = std::ranges::any_of(attackers, [&](Entity attacker) {
            const float range = armed_or_defaults(world, attacker).civils_flee_range;
            return attacker != entity && range > 0 && within(world, attacker, entity, range);
        });
        if (near) resort(world, entity);
    }
}
}
