#include "game/world.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace game {
namespace {
std::string seconds(std::int64_t ms) {
    char text[32];
    std::snprintf(text, sizeof text, "%lld.%03lld", static_cast<long long>(ms / 1000), static_cast<long long>(ms % 1000));
    return text;
}

void touch(World& world, Entity entity) {
    if (!world.journal || world.journal->entities.contains(entity)) return;
    const Registry& registry = world.registry;
    Saved saved{registry.get<Identity>(entity), registry.get<Position>(entity), {}, {}};
    if (const auto* commands = registry.try_get<Commands>(entity)) saved.commands = *commands;
    if (const auto* actions = registry.try_get<Actions>(entity)) saved.actions = *actions;
    world.journal->entities.emplace(entity, std::move(saved));
}

void changed(World& world) {
    if (world.journal) ++world.journal->changes;
}

// Keeps a list of entities in spawn order.
void insert_in_order(const Registry& registry, std::vector<Entity>& list, Entity entity) {
    const std::uint64_t spawn = registry.get<Identity>(entity).spawn;
    const auto at = std::ranges::lower_bound(list, spawn, {}, [&](Entity other) { return registry.get<Identity>(other).spawn; });
    list.insert(at, entity);
}

void index(World& world, Entity entity) {
    insert_in_order(world.registry, world.spawned, entity);
    insert_in_order(world.registry, world.names[lower(world.registry.get<Identity>(entity).name)], entity);
}

void unindex(World& world, Entity entity) {
    std::erase(world.spawned, entity);
    const auto named = world.names.find(lower(world.registry.get<Identity>(entity).name));
    std::erase(named->second, entity);
    if (named->second.empty()) world.names.erase(named);
}

std::string describe(const Action& action) {
    if (action.type == Action::Type::move) return "move to " + text(action.target) + (action.flag ? " flag true" : " flag false");
    return "wait " + seconds(action.remaining_ms) + " s";
}

std::string queue(const std::deque<Action>& actions) {
    std::string text = "[";
    for (const Action& action : actions) {
        text += (text.size() > 1 ? " " : "") + std::string(action.started ? "*" : "") + std::to_string(action.id);
    }
    return text + "]";
}

std::string removal(World& world, Entity entity, const Action& action) {
    std::string line = "remove " + label(world, entity) + " action " + std::to_string(action.id) + " " + (action.type == Action::Type::move ? "move" : "wait");
    if (!action.started) return line + ": never started";
    if (action.type == Action::Type::wait) return line + ": aborted with " + seconds(action.remaining_ms - (world.now_ms - action.started_ms)) + " s left";
    return line + ": aborted at " + text(world.registry.get<Position>(entity).value);
}

float speed(const World& world, Entity entity) { return world.registry.get<Identity>(entity).kind == Kind::vehicle ? world.vehicle_speed : world.person_speed; }
}

std::string lower(std::string_view text) {
    std::string result(text);
    for (char& c : result) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return result;
}

void clear(World& world) {
    if (world.journal) throw std::logic_error("a world was cleared while a callback's changes were being recorded");
    // Destroying an entity bumps its slot's version, which the registry keeps.
    world.registry.clear();
    for (auto&& [id, storage] : world.registry.storage()) storage.shrink_to_fit();
    std::vector<Entity>().swap(world.spawned);
    world.names.clear();
    world.next_spawn = 0;
    world.now_ms = 0;
    std::vector<Timer>().swap(world.timers);
    world.next_action = 1;
    world.next_timer = 1;
    ++world.generation;
}

Entity spawn(World& world, Identity identity, Vec3 position, std::vector<std::string> commands) {
    const Entity entity = world.registry.create();
    identity.spawn = world.next_spawn++;
    world.registry.emplace<Identity>(entity, std::move(identity));
    world.registry.emplace<Position>(entity, position);
    if (!commands.empty()) world.registry.emplace<Commands>(entity, std::move(commands));
    index(world, entity);
    return entity;
}

void remove_object(World& world, Entity entity) {
    touch(world, entity);
    changed(world);
    note(world, "delete " + label(world, entity));
    unindex(world, entity);
    world.registry.destroy(entity);
}

std::string label(const World& world, Entity entity) {
    const Identity& identity = world.registry.get<Identity>(entity);
    if (identity.kind == Kind::floor) return "floor";
    return "#" + std::to_string(identity.map_id) + " '" + identity.name + "'";
}

std::string text(Vec3 position) {
    char text[96];
    std::snprintf(text, sizeof text, "(%.2f, %.2f, %.2f)", position[0], position[1], position[2]);
    return text;
}

void note(World& world, std::string_view line) { world.trace.push_back(seconds(world.now_ms) + " " + std::string(line)); }

void push(World& world, Entity entity, Insert mode, Action action) {
    touch(world, entity);
    changed(world);
    std::deque<Action>& actions = world.registry.get_or_emplace<Actions>(entity).queue;
    action.id = world.next_action++;
    action.started = false;
    std::vector<std::string> effects;
    const auto remove_first = [&] {
        effects.push_back(removal(world, entity, actions.front()));
        actions.pop_front();
    };
    switch (mode) {
    case Insert::newlist:
        while (!actions.empty()) remove_first();
        actions.push_back(action);
        break;
    case Insert::append: actions.push_back(action); break;
    case Insert::insert:
        if (!actions.empty() && actions.front().started) {
            // Suspended, not aborted: it starts again when it is first again (probe 14).
            Action& running = actions.front();
            if (running.type == Action::Type::wait) running.remaining_ms -= world.now_ms - running.started_ms;
            running.started = false;
            effects.push_back("suspend " + label(world, entity) + " action " + std::to_string(running.id) + " at " + text(world.registry.get<Position>(entity).value));
        }
        actions.push_front(action);
        break;
    case Insert::insert_after_first: actions.insert(actions.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(1, actions.size())), action); break;
    case Insert::replace_first:
        if (!actions.empty()) remove_first();
        actions.push_front(action);
        break;
    }
    constexpr const char* modes[]{"newlist", "append", "insert", "insertafterfirst", "replacefirst"};
    note(world, "push " + label(world, entity) + " action " + std::to_string(action.id) + " " + describe(action) + " " + modes[static_cast<int>(mode)] + " queue " + queue(actions));
    for (const std::string& effect : effects) note(world, effect);
}

void settle(World& world) {
    for (const Entity entity : world.spawned) {
        auto* actions = world.registry.try_get<Actions>(entity);
        if (!actions || actions->queue.front().started) continue;
        Action& action = actions->queue.front();
        action.started = true;
        action.started_ms = world.now_ms;
        action.from = world.registry.get<Position>(entity).value;
        std::string line = "start " + label(world, entity) + " action " + std::to_string(action.id) + " ";
        if (action.type == Action::Type::move) line += "move from " + text(action.from) + " to " + text(action.target);
        else line += describe(action);
        note(world, line);
    }
}

void advance(World& world) {
    world.now_ms += world.step_ms;
    for (const Entity entity : world.spawned) {
        auto* actions = world.registry.try_get<Actions>(entity);
        if (!actions || !actions->queue.front().started) continue;
        Action& action = actions->queue.front();
        Vec3& position = world.registry.get<Position>(entity).value;
        bool done = false;
        if (action.type == Action::Type::move) {
            // No product is added in the expression that makes it: Clang may fuse a * b + c into
            // one rounding where MSVC rounds twice, and both platforms must agree.
            double offset[3];
            double distance = 0;
            for (std::size_t i = 0; i < 3; ++i) {
                offset[i] = static_cast<double>(action.target[i]) - action.from[i];
                const double square = offset[i] * offset[i];
                distance += square;
            }
            distance = std::sqrt(distance);
            const double travelled = static_cast<double>(speed(world, entity)) * static_cast<double>(world.now_ms - action.started_ms) / 1000;
            done = travelled >= distance;
            if (done) {
                position = action.target;
            } else {
                const double fraction = travelled / distance;
                for (std::size_t i = 0; i < 3; ++i) {
                    const double moved = offset[i] * fraction;
                    position[i] = static_cast<float>(action.from[i] + moved);
                }
            }
        } else {
            done = world.now_ms - action.started_ms >= action.remaining_ms;
        }
        if (!done) continue;
        std::string line = "finish " + label(world, entity) + " action " + std::to_string(action.id);
        note(world, action.type == Action::Type::move ? line + " move at " + text(position) : line + " wait");
        actions->queue.pop_front();
        if (actions->queue.empty()) world.registry.erase<Actions>(entity);
    }
    settle(world);
}

void start_timer(World& world, std::string_view name, float delay, bool repeat) {
    changed(world);
    const auto period = static_cast<std::int64_t>(std::llround(static_cast<double>(delay) * 1000));
    std::string line = "timer start '" + std::string(name) + "' " + (repeat ? "interval " : "single ") + seconds(period) + " s due " + seconds(world.now_ms + period);
    // One timer per name, as StopTimer takes only a name (probe 8).
    if (const auto found = std::ranges::find(world.timers, name, &Timer::name); found != world.timers.end()) {
        line += ", replacing the one due " + seconds(found->due_ms);
        world.timers.erase(found);
    }
    world.timers.push_back({std::string(name), world.now_ms + period, period, repeat, world.next_timer++});
    note(world, line);
}

void stop_timer(World& world, std::string_view name) {
    changed(world);
    const auto found = std::ranges::find(world.timers, name, &Timer::name);
    if (found == world.timers.end()) {
        note(world, "timer stop '" + std::string(name) + "': none running");
        return;
    }
    world.timers.erase(found);
    note(world, "timer stop '" + std::string(name) + "'");
}

std::optional<Timer> fire_timer(World& world, std::uint64_t started_before) {
    auto due = world.timers.end();
    for (auto timer = world.timers.begin(); timer != world.timers.end(); ++timer) {
        if (timer->due_ms > world.now_ms || timer->order >= started_before) continue;
        if (due == world.timers.end() || timer->due_ms < due->due_ms || (timer->due_ms == due->due_ms && timer->order < due->order)) due = timer;
    }
    if (due == world.timers.end()) return std::nullopt;
    Timer fired = *due;
    if (due->repeat) due->due_ms += due->period_ms;
    else world.timers.erase(due);
    note(world, "timer fire '" + fired.name + "'");
    return fired;
}

void begin(World& world) {
    // No registered host function starts a callback from inside another yet, so journals do not nest.
    if (world.journal) throw std::logic_error("a callback began while another's changes were being recorded");
    world.journal = Journal{.entities = {}, .timers = world.timers, .changes = 0};
}

void commit(World& world) { world.journal.reset(); }

std::size_t rollback(World& world) {
    Journal journal = std::move(*world.journal);
    world.journal.reset();
    Registry& registry = world.registry;
    for (auto& [entity, saved] : journal.entities) {
        // A deleted entity comes back under its own identifier, so handles kept before the
        // callback name it again.
        const bool deleted = !registry.valid(entity);
        if (deleted && registry.create(entity) != entity) throw std::logic_error("a deleted entity's slot was reused within one callback");
        registry.emplace_or_replace<Identity>(entity, std::move(saved.identity));
        registry.emplace_or_replace<Position>(entity, saved.position);
        if (saved.commands) registry.emplace_or_replace<Commands>(entity, std::move(*saved.commands));
        else registry.remove<Commands>(entity);
        if (saved.actions) registry.emplace_or_replace<Actions>(entity, std::move(*saved.actions));
        else registry.remove<Actions>(entity);
        if (deleted) index(world, entity);
    }
    world.timers = std::move(journal.timers);
    return journal.changes;
}
}
