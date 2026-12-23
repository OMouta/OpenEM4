#include "game/animate.hpp"
#include <algorithm>

namespace game {
namespace {
// How fast the foot on the ground moves back in the adult walk and run, in map units a second, and
// the speed from which a person runs, between the walk of 100 and the run of 200.
constexpr float walk_stride = 74, run_stride = 165, runs_from = 130;

// How a person holds the tool it has: at its side, in one hand or in both.
enum class Grip : std::uint8_t { none, side, one_hand, both_hands, pistol, rifle };
Grip grip(Tool tool) {
    switch (tool) {
    case Tool::none: return Grip::none;
    case Tool::extinguisher:
    case Tool::hose: return Grip::side;
    case Tool::axe:
    case Tool::flash_grenade: return Grip::one_hand;
    case Tool::shears:
    case Tool::chainsaw:
    case Tool::jump_pad:
    case Tool::road_block: return Grip::both_hands;
    case Tool::pistol: return Grip::pistol;
    case Tool::rifle:
    case Tool::dummy_rifle: return Grip::rifle;
    }
    return Grip::none;
}

struct Clips {
    std::string_view idle, walk, run;
};
Clips clips(Grip grip, bool woman) {
    switch (grip) {
    case Grip::side: return {"idleequipped", "walkequipped", "runequipped"};
    case Grip::one_hand: return {"idleequipped2", "walkequipped2", "runequipped2"};
    case Grip::both_hands: return {"idleequipped3", "walkequipped3", "runequipped3"};
    case Grip::pistol: return {"idlegun", "walkgun", "rungun"};
    case Grip::rifle: return {"idlerifle", "walkrifle", "runrifle"};
    case Grip::none: break;
    }
    return woman ? Clips{"idlefemale", "walkfemale", "runfemale"} : Clips{"idle", "walk", "run"};
}

// What the action a person is at shows, if it shows anything of its own.
std::vector<std::string_view> action_names(const Action& action, Tool tool, std::int64_t now_ms, std::int64_t& take) {
    take = action.id;
    switch (action.type) {
    case Action::Type::interrupt_anim: return {action.command};
    case Action::Type::enter: return {"carenter"};
    case Action::Type::equip: return {"getsmallobj"};
    case Action::Type::lift: return {"paramedicget", "getinjuredup"};
    case Action::Type::pull: return {"getheavyobj"};
    case Action::Type::heal: return {"paramedictreat", "treatinjured1"};
    case Action::Type::fight: return {"fistfight"};
    case Action::Type::throw_stone:
    case Action::Type::throw_tool: return {"throwgrenade01"};
    case Action::Type::press: return {"useobjmidloop"};
    case Action::Type::scout: return {"scout_work"};
    case Action::Type::shoot:
        // It counts down to its next shot, so the time of that shot changes with each one.
        take = now_ms + action.remaining_ms;
        return {tool == Tool::pistol ? "pistolshoot" : "shootrifle"};
    case Action::Type::extinguish:
    case Action::Type::cool: return {tool == Tool::extinguisher ? "useextinguis" : "usehose"};
    case Action::Type::use:
        if (tool == Tool::shears) return {"usescissors"};
        if (tool == Tool::chainsaw) return {"usesaw"};
        if (tool != Tool::axe) return {"useobjmidloop"};
        // A blow of the axe plays once and takes 1.267 s.
        take = (now_ms - action.started_ms) / 1267;
        return {"useaxe"};
    default: return {};
    }
}

InHand in_hand(const World& world, Entity person, std::string_view bag) {
    using Lie = InHand::Lie;
    const Registry& registry = world.registry;
    const Traits& traits = registry.get<Traits>(person);
    if (traits.dead || traits.injured || registry.all_of<Held>(person)) return {};
    const Actions* actions = registry.try_get<Actions>(person);
    const Action* action = actions && actions->queue.front().started ? &actions->queue.front() : nullptr;
    const bool sprays = action && (action->type == Action::Type::extinguish || action->type == Action::Type::cool);
    switch (traits.tool) {
    case Tool::none:
        // Both hands are on the patient. The case is 23 high below its handle.
        if (bag.empty() || !action || action->type != Action::Type::heal) return {.equipment = bag, .lie = Lie::hanging};
        return {.equipment = bag, .lie = Lie::ground, .by = {0, -35, 23}};
    case Tool::extinguisher:
        // The model's origin is the end of its hose, which the hand holds only to spray.
        if (sprays) return {.equipment = "fireextinguisher"};
        return {.equipment = "fireextinguisher", .lie = Lie::hanging, .by = {-25, 0, 0}};
    case Tool::shears: return {.equipment = "jawsoflife", .lie = Lie::turned};
    case Tool::chainsaw: return {.equipment = "chainsaw", .lie = Lie::turned};
    case Tool::hose:
        // Rolled up until it is joined to a hydrant, then its nozzle.
        if (sprays || registry.all_of<Hose>(person)) return {.equipment = "firehose02", .lie = Lie::hanging};
        return {.equipment = "firehose01", .lie = Lie::hanging};
    case Tool::jump_pad: return {.equipment = "jumppad01"};
    case Tool::road_block: return {.equipment = "roadblock"};
    case Tool::flash_grenade: return {.equipment = "flashgrenade"};
    case Tool::axe: return {.equipment = "fireaxe", .lie = Lie::turned};
    case Tool::pistol: return {.equipment = "gun"};
    case Tool::rifle: return {.equipment = "rifle"};
    case Tool::dummy_rifle: return {.equipment = "dummyrifle"};
    }
    return {};
}

Animation clip_of(const World& world, Entity person, std::int32_t gender, float speed, bool bag) {
    const Registry& registry = world.registry;
    const bool moves = speed > 0;
    const auto stepping = [&](std::vector<std::string_view> names, float stride) {
        return Animation{.names = std::move(names), .speed = std::clamp(speed / stride, 0.5f, 2.0f)};
    };
    if (const Held* held = registry.try_get<Held>(person)) {
        // One led is pulled along by the arm.
        if (held->arrested) return moves ? stepping({"arrest", "walk"}, walk_stride) : Animation{.names = {"arrestidle", "idle"}};
        return moves ? stepping({"walkinjured02"}, walk_stride) : Animation{.names = {"idleinjured02"}};
    }
    const Traits& traits = registry.get<Traits>(person);
    const Holding* holding = registry.try_get<Holding>(person);
    const bool carries = holding && !holding->arrested;
    const Clips usual = clips(bag && traits.tool == Tool::none ? Grip::side : grip(traits.tool), gender == 1);
    if (moves) {
        const bool runs = speed > runs_from;
        if (carries) return stepping(runs ? std::vector<std::string_view>{"paramedicrun2", "walkinjured", "walk"} : std::vector<std::string_view>{"walkinjured", "walk"}, walk_stride);
        if (registry.all_of<Pulling>(person)) return stepping({"dragheavyobj", "walk"}, walk_stride);
        if (runs) return stepping({usual.run, "run", "walk", "flying"}, run_stride);
        return stepping({usual.walk, "walk", "flying"}, walk_stride);
    }
    Animation shown;
    if (const Actions* actions = registry.try_get<Actions>(person); actions && actions->queue.front().started) {
        shown.names = action_names(actions->queue.front(), traits.tool, world.now_ms, shown.take);
        if (!shown.names.empty()) return shown;
    }
    if (const Animated* animated = registry.try_get<Animated>(person)) return {.names = {animated->name}};
    if (traits.dead || traits.injured) return {.names = {traits.injury == Injury::shot ? "becomeunconsc2" : "becomeunconsc", "die", "dead"}};
    if (carries) return {.names = {"idleinjured", "idle"}};
    if (registry.all_of<Pulling>(person)) return {.names = {"idleheavyobj", "idle"}};
    if (traits.role == 4) return {.names = {"drown1", "swimming", "idle"}};
    if (const Armed* armed = registry.try_get<Armed>(person); armed && armed->aiming) return {.names = {"targetrifle", usual.idle, "idle"}};
    return {.names = {usual.idle, "idle", "wait1"}};
}
}

Animation animation_of(const World& world, Entity person, std::int32_t gender, float speed, std::string_view bag) {
    Animation animation = clip_of(world, person, gender, speed, !bag.empty());
    animation.hand = in_hand(world, person, bag);
    return animation;
}
}
