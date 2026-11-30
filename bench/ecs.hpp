#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>
#include <string>
#include <vector>

// The entity-store workload of T07 item 1, run against Flecs (ecs_flecs.cpp) and EnTT
// (ecs_entt.cpp). Sizes and component shares come from the installed maps; rates are
// assumptions. plan/OpenEM4-ECS-Comparison.md states both. Every choice comes from one integer
// generator and a move ends by time alone, so both libraries perform the same operations and the
// order hashes do not depend on the platform.
namespace bench {
using Vec3 = std::array<float, 3>;

enum class Kind : std::uint8_t { object, house, open_house, vehicle, person };

// Components: what src/game's Object holds and what T08 adds.
struct Identity {
    std::uint32_t map_id = 0;
    Kind kind = Kind::object;
    std::uint64_t sequence = 0;  // Spawn order, the order in which scripts see objects.
};
struct Name {
    std::string text;
};
struct Transform {
    Vec3 position{};
    std::array<float, 9> rotation{};
};
struct Prototype {
    std::uint32_t index = 0;
};
struct Commands {
    std::vector<std::uint16_t> names;  // Indexes into a table of command names.
};
struct Action {
    std::uint32_t id = 0;
    std::int64_t remaining_ms = 0;
};
struct Actions {
    std::vector<Action> queue;
};
struct Timer {
    std::int64_t due_ms = 0;
    std::int64_t period_ms = 0;
};
struct Timers {
    std::vector<Timer> list;
};
// Present while a move runs.
struct Moving {
    Vec3 from{};
    Vec3 target{};
    std::int64_t start_ms = 0;
    std::int64_t end_ms = 0;
};

// An object to spawn, as a map places it.
struct Placed {
    std::uint32_t map_id = 0;
    Kind kind = Kind::object;
    std::uint32_t name = 0;  // Index into Plan::names.
    std::uint32_t prototype = 0;
    Vec3 position{};
    std::uint8_t commands = 0;  // Persons and vehicles hold commands and an action queue.
    std::uint8_t timers = 0;    // Animated objects hold timers.
};

// splitmix64: the same numbers on every platform, unlike the standard distributions.
struct Rng {
    std::uint64_t state = 0;
    std::uint64_t next() {
        std::uint64_t z = state += 0x9E3779B97F4A7C15ull;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    std::uint32_t below(std::size_t n) { return static_cast<std::uint32_t>(next() % n); }
};

struct Plan {
    std::size_t entities = 0;
    std::size_t ticks = 0;
    std::uint64_t seed = 0;
    std::vector<std::string> names;
    std::uint32_t prototypes = 0;
    std::vector<Placed> map;
    // Per tick.
    std::size_t dispatches = 0;
    std::size_t moves = 0;
    std::size_t churn = 0;   // Spawn and delete pairs outside any iteration.
    std::size_t deaths = 0;  // Deletes, each with a spawn, from callbacks during an iteration.
    std::size_t lookups = 0;
};

Plan make_plan(std::size_t entities, std::size_t ticks);
// A person or vehicle spawned during play.
Placed civilian(const Plan& plan, Rng& rng, std::uint32_t map_id);

// Component values for a placed object, shared by both stores.
inline Identity identity(const Placed& placed, std::uint64_t sequence) { return {placed.map_id, placed.kind, sequence}; }
inline Transform transform(const Placed& placed) { return {placed.position, {1, 0, 0, 0, 1, 0, 0, 0, 1}}; }
inline Commands commands(const Placed& placed) {
    Commands result;
    for (std::uint16_t i = 0; i < placed.commands; ++i) result.names.push_back(static_cast<std::uint16_t>((placed.prototype + i * 7u) % 64));
    return result;
}
inline Timers timers(const Placed& placed) {
    Timers result;
    for (std::uint8_t i = 0; i < placed.timers; ++i) {
        const std::int64_t period = 500 + (placed.map_id * 37 + i * 211) % 1500;
        result.list.push_back({period, period});
    }
    return result;
}

// A host call such as PushActionWait: queues a wait, keeping at most eight actions.
inline void push_wait(Actions& actions, std::uint32_t id) {
    if (actions.queue.size() == 8) actions.queue.clear();
    actions.queue.push_back({id, 1000});
}
// Moves along a straight line; true when the move has ended, with the object at its target.
inline bool step(const Moving& moving, Transform& transform, std::int64_t now) {
    if (now >= moving.end_ms) {
        transform.position = moving.target;
        return true;
    }
    const double fraction = static_cast<double>(now - moving.start_ms) / static_cast<double>(moving.end_ms - moving.start_ms);
    for (std::size_t i = 0; i < 3; ++i) {
        transform.position[i] = static_cast<float>(moving.from[i] + (static_cast<double>(moving.target[i]) - moving.from[i]) * fraction);
    }
    return false;
}
// Fires the timers due by now; a timer is due again one period later.
inline std::size_t fire(Timers& timers, std::int64_t now) {
    std::size_t fired = 0;
    for (Timer& timer : timers.list) {
        if (timer.due_ms > now) continue;
        timer.due_ms += timer.period_ms;
        ++fired;
    }
    return fired;
}

// Bytes the program holds on the heap, as its allocator counts them, and its resident set.
std::size_t heap_live();
std::size_t resident();
void* allocate(std::size_t size);
void* reallocate(void* block, std::size_t size);
void release(void* block);

// For the host's bookkeeping, which the heap count leaves out so that it measures the store.
template <typename T>
struct Uncounted {
    using value_type = T;
    Uncounted() = default;
    template <typename U>
    Uncounted(const Uncounted<U>&) {}
    T* allocate(std::size_t n) {
        if (void* block = std::malloc(n * sizeof(T))) return static_cast<T*>(block);
        throw std::bad_alloc();
    }
    void deallocate(T* block, std::size_t) { std::free(block); }
    template <typename U>
    bool operator==(const Uncounted<U>&) const {
        return true;
    }
};
template <typename T>
using List = std::vector<T, Uncounted<T>>;

enum Op : std::size_t { spawn_map, dispatch, start_move, spawn_delete, tick_moving, tick_timers, tick_all, callbacks, name_lookup, ordered_all, op_count };
inline constexpr const char* op_names[op_count]{"spawn_map", "dispatch", "start_move", "spawn_delete", "tick_moving", "tick_timers", "tick_all", "callbacks", "name_lookup", "ordered_all"};
inline constexpr const char* op_units[op_count]{"entity", "call", "call", "pair", "tick", "tick", "tick", "tick", "call", "tick"};

struct Counts {
    std::size_t all = 0;
    std::size_t movers = 0;
    std::size_t animated = 0;
    std::size_t moving = 0;
    bool operator==(const Counts&) const = default;
};

// One repetition of the workload against one store.
struct Result {
    std::array<double, op_count> ns{};  // Per unit.
    std::size_t heap_world = 0;         // Bytes after creating the empty store.
    std::size_t heap_spawned = 0;       // After spawning the map.
    std::size_t heap_end = 0;           // After play.
    std::size_t resident_spawned = 0;   // Resident set growth from before the store to after the map.
    std::size_t spawned = 0;
    std::size_t deleted = 0;
    std::size_t reused_slots = 0;    // Slots that held more than one object.
    std::size_t max_reuse = 0;       // The most objects one slot held.
    std::uint64_t native_hash = 0;   // Visit order of every callback pass.
    std::uint64_t ordered_hash = 0;  // Every ordered pass.
    double checksum = 0;             // Keeps the work observable.
    std::vector<std::string> failures;
};

inline std::uint64_t mix(std::uint64_t hash, std::uint64_t value) { return (hash ^ value) * 0x100000001B3ull; }

Result run_flecs(const Plan& plan);
Result run_entt(const Plan& plan);

// Runs the workload. A Store spawns and destroys objects by 64-bit script handles, which it
// assigns, with the low 32 bits naming a slot, and answers the host calls and queries below.
template <typename Store>
Result run(const Plan& plan) {
    using Clock = std::chrono::steady_clock;
    Result result;
    std::array<std::int64_t, op_count> elapsed{};
    std::array<std::size_t, op_count> units{};
    const auto timed = [&](Op op, std::size_t count, auto&& work) {
        const auto start = Clock::now();
        work();
        elapsed[op] += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        units[op] += count;
    };
    const auto fail = [&](std::string what) {
        if (result.failures.size() < 8) result.failures.push_back(std::move(what));
    };

    const std::size_t heap_start = heap_live();
    const std::size_t resident_start = resident();
    Store store;
    result.heap_world = heap_live() - heap_start;

    // The host's side, kept apart from the store: every handle by spawn order, which objects are
    // alive, the live persons and vehicles, and a name index, since map names repeat.
    constexpr std::uint32_t nowhere = UINT32_MAX;
    List<std::uint64_t> handles;
    List<std::uint8_t> live;
    List<std::uint64_t> movers;
    List<std::uint32_t> mover_at;
    List<List<std::uint64_t>> by_name(plan.names.size());
    List<std::uint32_t> visited;  // The tick a callback pass last visited an object.
    std::uint32_t next_map_id = static_cast<std::uint32_t>(plan.map.size()) + 1;
    const auto spawn = [&](const Placed& placed) {
        const std::uint64_t sequence = handles.size();
        const std::uint64_t handle = store.spawn(placed, plan, sequence);
        handles.push_back(handle);
        live.push_back(1);
        visited.push_back(0);
        by_name[placed.name].push_back(handle);
        mover_at.push_back(placed.commands ? static_cast<std::uint32_t>(movers.size()) : nowhere);
        if (placed.commands) movers.push_back(sequence);
        return sequence;
    };
    const auto kill = [&](std::uint64_t sequence) {
        store.destroy(handles[sequence]);
        live[sequence] = 0;
        if (const std::uint32_t at = mover_at[sequence]; at != nowhere) {
            movers[at] = movers.back();
            mover_at[movers[at]] = at;
            movers.pop_back();
            mover_at[sequence] = nowhere;
        }
        ++result.deleted;
    };
    const auto live_count = [&] { return handles.size() - result.deleted; };

    timed(spawn_map, plan.map.size(), [&] {
        for (const Placed& placed : plan.map) spawn(placed);
    });
    result.heap_spawned = heap_live() - heap_start;
    const std::size_t resident_spawned = resident();
    result.resident_spawned = resident_spawned > resident_start ? resident_spawned - resident_start : 0;
    Counts expected{plan.map.size(), movers.size(), 0, 0};
    for (const Placed& placed : plan.map) expected.animated += placed.timers ? 1 : 0;
    if (store.counts() != expected) fail("the map's component counts differ after spawning it");

    // Arguments are drawn in separate statements: their order of evaluation is unspecified.
    Rng rng{plan.seed};
    const auto anywhere = [&] { return Vec3{static_cast<float>(rng.below(32768)) - 16384, static_cast<float>(rng.below(32768)) - 16384, -782}; };
    std::int64_t now = 0;
    const auto order_move = [&](std::uint64_t handle) {
        const Vec3 target = anywhere();
        const std::int64_t end = now + 500 + rng.below(9501);
        store.start_move(handle, target, now, end);
    };
    for (std::size_t i = 0; i < movers.size(); i += 4) order_move(handles[movers[i]]);

    std::uint32_t action_id = 1;
    std::size_t dispatched = 0, arrivals = 0, fired = 0, found = 0;
    List<Transform> snapshot;
    for (std::uint32_t tick = 1; tick <= plan.ticks; ++tick) {
        now += 50;
        // Host calls on handles that scripts hold: any object ever spawned, so some are stale.
        timed(dispatch, plan.dispatches, [&] {
            for (std::size_t i = 0; i < plan.dispatches; ++i) dispatched += store.dispatch(handles[rng.below(handles.size())], action_id++) ? 1 : 0;
        });
        // Orders to persons and vehicles, each a move of 0.5 to 10 s.
        timed(start_move, plan.moves, [&] {
            for (std::size_t i = 0; i < plan.moves; ++i) order_move(handles[movers[rng.below(movers.size())]]);
        });
        // Civilians leaving and arriving between callbacks.
        timed(spawn_delete, plan.churn, [&] {
            for (std::size_t i = 0; i < plan.churn; ++i) {
                kill(movers[rng.below(movers.size())]);
                spawn(civilian(plan, rng, next_map_id++));
            }
        });
        timed(tick_moving, 1, [&] { arrivals += store.advance(now); });
        timed(tick_timers, 1, [&] { fired += store.fire_timers(now); });
        std::size_t scanned = 0;
        timed(tick_all, 1, [&] { scanned = store.scan_all(snapshot); });
        if (scanned != live_count()) fail("a pass over everything visited " + std::to_string(scanned) + " of " + std::to_string(live_count()));

        // A script callback for each moving unit. Some delete a random person or vehicle, which
        // may be one the pass has visited, the one it is visiting or one it has yet to, and spawn
        // another, then read both back as a script would.
        const std::size_t moving_before = store.counts().moving;
        const std::uint64_t first_new = handles.size();
        const std::size_t every = std::max<std::size_t>(1, moving_before / (plan.deaths + 1));
        std::size_t visits = 0, deaths = 0, removed_unvisited = 0;
        timed(callbacks, 1, [&] {
            store.each_moving([&](std::uint64_t handle, std::uint64_t sequence) {
                result.native_hash = mix(result.native_hash, sequence);
                if (sequence >= first_new) fail("a pass visited an object spawned during it");
                if (handles[sequence] != handle) fail("a pass gave an object another's handle");
                if (visited[sequence] == tick) fail("a pass visited an object twice");
                if (!live[sequence]) fail("a pass visited an object after its deletion");
                visited[sequence] = tick;
                if (++visits % every != 0 || deaths == plan.deaths) return;
                ++deaths;
                const std::uint64_t victim = movers[rng.below(movers.size())];
                if (visited[victim] != tick && store.moving(handles[victim])) ++removed_unvisited;
                kill(victim);
                if (store.alive(handles[victim])) fail("a handle stayed alive after its object's deletion");
                const Placed placed = civilian(plan, rng, next_map_id++);
                const Transform* spawned = store.transform(handles[spawn(placed)]);
                if (!spawned || spawned->position != placed.position) fail("a spawned object's position could not be read back");
            });
        });
        if (visits + removed_unvisited != moving_before) {
            fail("a pass visited " + std::to_string(visits) + " of " + std::to_string(moving_before) + " moving objects with " + std::to_string(removed_unvisited) + " deleted first");
        }

        // GetGameObjects(name), then each one's position.
        timed(name_lookup, plan.lookups, [&] {
            for (std::size_t i = 0; i < plan.lookups; ++i) {
                for (const std::uint64_t handle : by_name[rng.below(by_name.size())]) {
                    if (const Transform* transform = store.transform(handle)) {
                        result.checksum += transform->position[0];
                        ++found;
                    }
                }
            }
        });

        // Everything in spawn order, as scripts see it.
        std::size_t ordered = 0;
        std::uint64_t previous = 0;
        bool increasing = true;
        timed(ordered_all, 1, [&] {
            store.each_ordered([&](const Identity& identity) {
                increasing = increasing && (ordered == 0 || identity.sequence > previous);
                previous = identity.sequence;
                result.ordered_hash = mix(result.ordered_hash, identity.sequence);
                ++ordered;
            });
        });
        if (!increasing || ordered != live_count()) fail("an ordered pass visited " + std::to_string(ordered) + " of " + std::to_string(live_count()) + (increasing ? "" : " out of order"));
    }
    result.heap_end = heap_live() - heap_start;
    result.spawned = handles.size();
    result.checksum += static_cast<double>(dispatched + arrivals + fired + found);

    for (std::uint64_t sequence = 0; sequence < handles.size(); ++sequence) {
        if (store.alive(handles[sequence]) != (live[sequence] != 0)) fail("handle " + std::to_string(sequence) + (live[sequence] ? " of a live object is dead" : " of a deleted object is alive"));
    }
    const Counts counts = store.counts();
    if (counts.all != live_count() || counts.movers != movers.size()) fail("component counts differ from the objects alive after play");
    // A deleted object's handle shares its slot, the low 32 bits, with a later object's.
    List<std::uint64_t> slots;
    for (const std::uint64_t handle : handles) slots.push_back(handle & 0xFFFFFFFFu);
    std::ranges::sort(slots);
    for (std::size_t first = 0, last = 0; first < slots.size(); first = last) {
        while (last < slots.size() && slots[last] == slots[first]) ++last;
        result.reused_slots += last - first > 1 ? 1 : 0;
        result.max_reuse = std::max(result.max_reuse, last - first);
    }
    if (result.deleted && !result.reused_slots) fail("no slot was reused, so no stale handle met a reused slot");

    for (std::size_t op = 0; op < op_count; ++op) result.ns[op] = units[op] ? static_cast<double>(elapsed[op]) / static_cast<double>(units[op]) : 0;
    return result;
}
}
