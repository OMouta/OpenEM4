#include "game/world.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <exception>
#include <memory>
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
    switch (action.type) {
    case Action::Type::move: return "move to " + text(action.target) + (action.flag ? " flag true" : " flag false");
    case Action::Type::wait: return "wait " + seconds(action.remaining_ms) + " s";
    case Action::Type::execute:
        return "execute " + action.command + " on " + action.object_label + " child " + std::to_string(action.child) + (action.flag ? " flag true" : " flag false");
    case Action::Type::delete_owner: break;
    }
    return "delete owner";
}

constexpr const char* type_names[]{"move", "wait", "execute", "delete owner"};

std::string queue(const std::deque<Action>& actions) {
    std::string text = "[";
    for (const Action& action : actions) {
        text += (text.size() > 1 ? " " : "") + std::string(action.started ? "*" : "") + std::to_string(action.id);
    }
    return text + "]";
}

std::string removal(World& world, Entity entity, const Action& action) {
    std::string line = "remove " + label(world, entity) + " action " + std::to_string(action.id) + " " + type_names[static_cast<int>(action.type)];
    if (!action.started) return line + ": never started";
    if (action.type == Action::Type::wait) return line + ": aborted with " + seconds(action.remaining_ms - (world.now_ms - action.started_ms)) + " s left";
    return line + ": aborted at " + text(world.registry.get<Position>(entity).value);
}

float speed(const World& world, Entity entity) { return world.registry.get<Identity>(entity).kind == Kind::vehicle ? world.vehicle_speed : world.person_speed; }

RouteRequest ask_route(World& world, const Action& move) {
    RouteRequest request{world.generation, world.topology, {}, std::make_shared<Route>()};
    request.job = world.jobs->submit([route = request.route, router = world.router, query = RouteQuery{move.from, move.target}] { *route = router(query); });
    return request;
}

// The move at the front of an entity's queue that has asked for a route, if any. Only a started
// move asks, and only the first action can have started.
Action* asking(World& world, Entity entity) {
    auto* actions = world.registry.try_get<Actions>(entity);
    return actions && actions->queue.front().requested ? &actions->queue.front() : nullptr;
}

// Frees an entity's slot. Its version moves on, so every handle to it fails from now on.
void destroy(World& world, Entity entity) {
    for (Trigger& trigger : world.triggers) std::erase(trigger.inside, entity);
    world.registry.destroy(entity);
}

bool made_by(const Journal& journal, Entity entity) { return std::ranges::find(journal.created, entity) != journal.created.end(); }
}

Route straight_route(const RouteQuery& query) {
    Route route{query.from, query.to, {}, 0};
    // No product is added in the expression that makes it: Clang may fuse a * b + c into one
    // rounding where MSVC rounds twice, and both platforms must agree.
    for (std::size_t i = 0; i < 3; ++i) {
        route.offset[i] = static_cast<double>(query.to[i]) - query.from[i];
        const double square = route.offset[i] * route.offset[i];
        route.length += square;
    }
    route.length = std::sqrt(route.length);
    return route;
}

std::string lower(std::string_view text) {
    std::string result(text);
    for (char& c : result) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return result;
}

void clear(World& world) {
    if (world.journal) throw std::logic_error("a world was cleared while a callback's changes were being recorded");
    for (const Entity entity : world.spawned) {
        if (const Action* move = asking(world, entity)) {
            world.jobs->cancel(move->requested->job);
            note(world, "discard route for " + label(world, entity) + " action " + std::to_string(move->id) + ": the world is unloading");
        }
    }
    // Destroying an entity bumps its slot's version, which the registry keeps.
    world.registry.clear();
    for (auto&& [id, storage] : world.registry.storage()) storage.shrink_to_fit();
    std::vector<Entity>().swap(world.spawned);
    world.names.clear();
    std::vector<Trigger>().swap(world.triggers);
    world.next_spawn = 0;
    world.next_id = 1;
    world.now_ms = 0;
    std::vector<Timer>().swap(world.timers);
    world.next_action = 1;
    world.next_timer = 1;
    world.topology = 0;
    ++world.generation;
}

Entity spawn(World& world, Identity identity, Vec3 position, std::vector<std::string> commands) {
    const Entity entity = world.registry.create();
    identity.spawn = world.next_spawn++;
    world.registry.emplace<Identity>(entity, std::move(identity));
    world.registry.emplace<Position>(entity, position);
    if (!commands.empty()) world.registry.emplace<Commands>(entity, std::move(commands));
    index(world, entity);
    ++world.topology;
    if (world.journal) {
        world.journal->created.push_back(entity);
        changed(world);
    }
    return entity;
}

void remove_object(World& world, Entity entity) {
    changed(world);
    note(world, "delete " + label(world, entity));
    if (const auto* actions = world.registry.try_get<Actions>(entity)) {
        for (const Action& action : actions->queue) {
            note(world, removal(world, entity, action));
            if (!action.requested) continue;
            // An undo that brings the entity back changes the topology again, so this request is
            // asked for again at the boundary, not waited for.
            world.jobs->cancel(action.requested->job);
            note(world, "discard route for " + label(world, entity) + " action " + std::to_string(action.id) + ": the object was deleted");
        }
    }
    unindex(world, entity);
    ++world.topology;
    if (world.journal) {
        world.registry.emplace<Removed>(entity);
        world.journal->deleted.push_back(entity);
    } else {
        destroy(world, entity);
    }
}

bool alive(const World& world, Entity entity) { return world.registry.valid(entity) && !world.registry.all_of<Removed>(entity); }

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
            // It asks again from where it stands when it starts again.
            running.requested.reset();
            running.route.reset();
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
    // Starting an action can delete its owner, so the pass runs over a copy of the list.
    const std::vector<Entity> pass = world.spawned;
    for (const Entity entity : pass) {
        if (!alive(world, entity)) continue;
        while (auto* actions = world.registry.try_get<Actions>(entity)) {
            Action& action = actions->queue.front();
            if (action.started) break;
            action.started = true;
            action.started_ms = world.now_ms;
            action.from = world.registry.get<Position>(entity).value;
            std::string line = "start " + label(world, entity) + " action " + std::to_string(action.id) + " ";
            if (action.type == Action::Type::move) line += "move from " + text(action.from) + " to " + text(action.target);
            else line += describe(action);
            note(world, line);
            if (action.type == Action::Type::move) {
                action.requested = ask_route(world, action);
                break;
            }
            if (action.type == Action::Type::wait) break;
            // An execute or delete_owner ends here; the next action starts after it.
            const Action done = std::move(action);
            actions->queue.pop_front();
            if (actions->queue.empty()) world.registry.erase<Actions>(entity);
            if (done.type == Action::Type::delete_owner) {
                remove_object(world, entity);
                break;
            }
            if (!world.execute) throw std::logic_error("an execute action started in a world without a session to issue its command");
            world.execute(entity, done);
        }
    }
}

std::size_t apply_routes(World& world) {
    std::size_t failures = 0;
    for (const Entity entity : world.spawned) {
        Action* move = asking(world, entity);
        if (!move) continue;
        RouteRequest& request = *move->requested;
        // Requests go with their world's actions, so clear discards them first.
        if (request.generation != world.generation) throw std::logic_error("a route request outlived its world");
        if (request.topology != world.topology) {
            world.jobs->cancel(request.job);
            note(world, "discard route for " + label(world, entity) + " action " + std::to_string(move->id) + ": the topology changed since it was asked for; asking again");
            request = ask_route(world, *move);
        }
        try {
            world.jobs->wait(request.job);
            move->route = std::move(request.route);
        } catch (const std::exception& error) {
            note(world, "error route for " + label(world, entity) + " action " + std::to_string(move->id) + ": " + error.what());
            ++failures;
        }
        move->requested.reset();
    }
    return failures;
}

void advance(World& world) {
    for (const Entity entity : world.spawned) {
        auto* actions = world.registry.try_get<Actions>(entity);
        if (!actions || !actions->queue.front().started) continue;
        Action& action = actions->queue.front();
        Vec3& position = world.registry.get<Position>(entity).value;
        bool done = false;
        if (action.type == Action::Type::move) {
            if (!action.route) continue;
            const Route& route = *action.route;
            const double travelled = static_cast<double>(speed(world, entity)) * static_cast<double>(world.now_ms - action.started_ms) / 1000;
            done = travelled >= route.length;
            if (done) {
                position = route.to;
            } else {
                const double fraction = travelled / route.length;
                for (std::size_t i = 0; i < 3; ++i) {
                    const double moved = route.offset[i] * fraction;
                    position[i] = static_cast<float>(route.from[i] + moved);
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

bool inside(const Trigger& trigger, Vec3 point) {
    const std::vector<std::array<float, 2>>& outline = trigger.outline;
    const double x = point[0], y = point[1];
    bool in = false;
    for (std::size_t i = 0, j = outline.size() - 1; i < outline.size(); j = i++) {
        const bool above_i = outline[i][1] > point[1], above_j = outline[j][1] > point[1];
        if (above_i == above_j) continue;
        // The edge from its lower end to its upper end, and the point strictly to its left:
        // (upper - lower) x (point - lower) > 0. Each product is its own statement so that Clang
        // cannot fuse it with the comparison into one rounding.
        const std::array<float, 2>& lower = above_i ? outline[j] : outline[i];
        const std::array<float, 2>& upper = above_i ? outline[i] : outline[j];
        const double across = (static_cast<double>(upper[0]) - lower[0]) * (y - lower[1]);
        const double along = (static_cast<double>(upper[1]) - lower[1]) * (x - lower[0]);
        if (across > along) in = !in;
    }
    return in;
}

bool enters_triggers(Kind kind) { return kind == Kind::person || kind == Kind::vehicle; }

void check_triggers(World& world, const std::function<void(const std::string& trigger, Entity entity)>& entered) {
    // Callbacks can delete and spawn, so the pass runs over a copy of the list.
    const std::vector<Entity> pass = world.spawned;
    for (std::size_t t = 0; t < world.triggers.size(); ++t) {
        for (const Entity entity : pass) {
            if (!alive(world, entity) || !enters_triggers(world.registry.get<Identity>(entity).kind)) continue;
            Trigger& trigger = world.triggers[t];
            const bool was = std::ranges::find(trigger.inside, entity) != trigger.inside.end();
            if (inside(trigger, world.registry.get<Position>(entity).value) == was) continue;
            if (was) {
                std::erase(trigger.inside, entity);
                note(world, "trigger '" + trigger.name + "': " + label(world, entity) + " left");
                continue;
            }
            insert_in_order(world.registry, trigger.inside, entity);
            note(world, "trigger '" + trigger.name + "': " + label(world, entity) + " entered");
            entered(std::string(trigger.name), entity);
        }
    }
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
    // No host function starts a callback from inside another: commands that scripts issue run
    // later, with the commands of the tick boundary. So journals do not nest.
    if (world.journal) throw std::logic_error("a callback began while another's changes were being recorded");
    world.journal = Journal{.entities = {}, .timers = world.timers, .created = {}, .deleted = {}, .changes = 0};
}

void commit(World& world) {
    Journal journal = std::move(*world.journal);
    world.journal.reset();
    for (const Entity entity : journal.deleted) destroy(world, entity);
}

std::size_t rollback(World& world) {
    Journal journal = std::move(*world.journal);
    world.journal.reset();
    Registry& registry = world.registry;
    for (auto& [entity, saved] : journal.entities) {
        if (made_by(journal, entity)) continue;
        registry.emplace_or_replace<Identity>(entity, std::move(saved.identity));
        registry.emplace_or_replace<Position>(entity, saved.position);
        if (saved.commands) registry.emplace_or_replace<Commands>(entity, std::move(*saved.commands));
        else registry.remove<Commands>(entity);
        if (saved.actions) registry.emplace_or_replace<Actions>(entity, std::move(*saved.actions));
        else registry.remove<Actions>(entity);
    }
    // A deleted entity kept its slot and components, so it comes back under its own identifier
    // and handles kept before the callback name it again.
    for (const Entity entity : journal.deleted) {
        if (made_by(journal, entity)) continue;
        registry.remove<Removed>(entity);
        index(world, entity);
        ++world.topology;
    }
    for (const Entity entity : journal.created) {
        if (!registry.all_of<Removed>(entity)) unindex(world, entity);
        destroy(world, entity);
        ++world.topology;
    }
    world.timers = std::move(journal.timers);
    return journal.changes;
}
}
