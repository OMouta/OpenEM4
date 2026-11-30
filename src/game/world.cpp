#include "game/world.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace game {
namespace {
std::string seconds(std::int64_t ms) {
    char text[32];
    std::snprintf(text, sizeof text, "%lld.%03lld", static_cast<long long>(ms / 1000), static_cast<long long>(ms % 1000));
    return text;
}

void touch(World& world, std::size_t object) {
    if (world.journal) world.journal->objects.try_emplace(object, world.objects[object]);
}

void changed(World& world) {
    if (world.journal) ++world.journal->changes;
}

std::string describe(const Action& action) {
    if (action.type == Action::Type::move) return "move to " + text(action.target) + (action.flag ? " flag true" : " flag false");
    return "wait " + seconds(action.remaining_ms) + " s";
}

std::string queue(const Object& object) {
    std::string text = "[";
    for (const Action& action : object.actions) {
        text += (text.size() > 1 ? " " : "") + std::string(action.started ? "*" : "") + std::to_string(action.id);
    }
    return text + "]";
}

std::string removal(World& world, const Object& object, const Action& action) {
    std::string line = "remove " + label(object) + " action " + std::to_string(action.id) + " " + (action.type == Action::Type::move ? "move" : "wait");
    if (!action.started) return line + ": never started";
    if (action.type == Action::Type::wait) return line + ": aborted with " + seconds(action.remaining_ms - (world.now_ms - action.started_ms)) + " s left";
    return line + ": aborted at " + text(object.position);
}

float speed(const World& world, const Object& object) { return object.kind == Kind::vehicle ? world.vehicle_speed : world.person_speed; }
}

World make_world() {
    World world;
    world.objects.push_back(Object{.kind = Kind::floor, .name = "floor"});
    return world;
}

std::string label(const Object& object) {
    if (object.kind == Kind::floor) return "floor";
    return "#" + std::to_string(object.map_id) + " '" + object.name + "'";
}

std::string text(Vec3 position) {
    char text[96];
    std::snprintf(text, sizeof text, "(%.2f, %.2f, %.2f)", position[0], position[1], position[2]);
    return text;
}

void note(World& world, std::string_view line) { world.trace.push_back(seconds(world.now_ms) + " " + std::string(line)); }

void push(World& world, std::size_t index, Insert mode, Action action) {
    touch(world, index);
    changed(world);
    Object& object = world.objects[index];
    std::deque<Action>& actions = object.actions;
    action.id = world.next_action++;
    action.started = false;
    std::vector<std::string> effects;
    const auto remove_first = [&] {
        effects.push_back(removal(world, object, actions.front()));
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
            effects.push_back("suspend " + label(object) + " action " + std::to_string(running.id) + " at " + text(object.position));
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
    note(world, "push " + label(object) + " action " + std::to_string(action.id) + " " + describe(action) + " " + modes[static_cast<int>(mode)] + " queue " + queue(object));
    for (const std::string& effect : effects) note(world, effect);
}

void settle(World& world) {
    for (Object& object : world.objects) {
        if (!object.live || object.actions.empty() || object.actions.front().started) continue;
        Action& action = object.actions.front();
        action.started = true;
        action.started_ms = world.now_ms;
        action.from = object.position;
        std::string line = "start " + label(object) + " action " + std::to_string(action.id) + " ";
        if (action.type == Action::Type::move) line += "move from " + text(action.from) + " to " + text(action.target);
        else line += describe(action);
        note(world, line);
    }
}

void advance(World& world) {
    world.now_ms += world.step_ms;
    for (Object& object : world.objects) {
        if (!object.live || object.actions.empty() || !object.actions.front().started) continue;
        Action& action = object.actions.front();
        bool done = false;
        if (action.type == Action::Type::move) {
            double offset[3];
            double distance = 0;
            for (std::size_t i = 0; i < 3; ++i) {
                offset[i] = static_cast<double>(action.target[i]) - action.from[i];
                distance += offset[i] * offset[i];
            }
            distance = std::sqrt(distance);
            const double travelled = static_cast<double>(speed(world, object)) * static_cast<double>(world.now_ms - action.started_ms) / 1000;
            done = travelled >= distance;
            if (done) {
                object.position = action.target;
            } else {
                const double fraction = travelled / distance;
                for (std::size_t i = 0; i < 3; ++i) {
                    const double moved = offset[i] * fraction;
                    object.position[i] = static_cast<float>(action.from[i] + moved);
                }
            }
        } else {
            done = world.now_ms - action.started_ms >= action.remaining_ms;
        }
        if (!done) continue;
        std::string line = "finish " + label(object) + " action " + std::to_string(action.id);
        note(world, action.type == Action::Type::move ? line + " move at " + text(object.position) : line + " wait");
        object.actions.pop_front();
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

void remove_object(World& world, std::size_t index) {
    touch(world, index);
    changed(world);
    Object& object = world.objects[index];
    note(world, "delete " + label(object));
    object.live = false;
    ++object.generation;
    object.actions.clear();
}

void begin(World& world) {
    // No registered host function starts a callback from inside another yet, so journals do not nest.
    if (world.journal) throw std::logic_error("a callback began while another's changes were being recorded");
    world.journal = Journal{.objects = {}, .timers = world.timers, .changes = 0};
}

void commit(World& world) { world.journal.reset(); }

std::size_t rollback(World& world) {
    Journal& journal = *world.journal;
    for (auto& [index, object] : journal.objects) world.objects[index] = std::move(object);
    world.timers = std::move(journal.timers);
    const std::size_t changes = journal.changes;
    world.journal.reset();
    return changes;
}
}
