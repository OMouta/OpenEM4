#include "ecs.hpp"
#include <flecs.h>
#include <cstring>
#include <utility>

namespace bench {
namespace {
void* counted_malloc(ecs_size_t size) { return allocate(static_cast<std::size_t>(size)); }
void* counted_realloc(void* block, ecs_size_t size) { return reallocate(block, static_cast<std::size_t>(size)); }
void* counted_calloc(ecs_size_t size) {
    void* block = allocate(static_cast<std::size_t>(size));
    if (block) std::memset(block, 0, static_cast<std::size_t>(size));
    return block;
}
void counted_free(void* block) { release(block); }

int by_sequence(flecs::entity_t, const Identity* a, flecs::entity_t, const Identity* b) { return (a->sequence > b->sequence) - (a->sequence < b->sequence); }

struct FlecsStore {
    // A Flecs generation has 16 bits and the slot deleted last is reused first, so one slot can
    // run through all 65,536 generations in a session (tests/ecs.cpp). The host keeps a 32-bit
    // generation per Flecs slot and hands out the slot and that generation as the script handle.
    struct Slot {
        flecs::entity_t id = 0;
        std::uint32_t generation = 0;
        bool live = false;
    };
    flecs::world world;
    std::vector<Slot> slots;  // By the low 32 bits of a Flecs id.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> pending;
    flecs::query<Moving, Transform> moving_query = world.query_builder<Moving, Transform>().cached().build();
    flecs::query<Timers> timer_query = world.query_builder<Timers>().cached().build();
    flecs::query<const Identity, const Transform> all_query = world.query_builder<const Identity, const Transform>().cached().build();
    flecs::query<const Moving, const Identity> callback_query = world.query_builder<const Moving, const Identity>().cached().build();
    flecs::query<const Identity> ordered_query = world.query_builder<const Identity>().order_by<Identity>(by_sequence).cached().build();

    std::uint64_t handle_of(flecs::entity_t id) const {
        const auto index = static_cast<std::uint32_t>(id);
        return index | std::uint64_t{slots[index].generation} << 32;
    }
    const Slot* find(std::uint64_t handle) const {
        const auto index = static_cast<std::uint32_t>(handle);
        if (index >= slots.size()) return nullptr;
        const Slot& slot = slots[index];
        return slot.live && slot.generation == static_cast<std::uint32_t>(handle >> 32) ? &slot : nullptr;
    }

    // insert adds every component in one move between tables.
    std::uint64_t spawn(const Placed& placed, const Plan& plan, std::uint64_t sequence) {
        const flecs::entity entity = world.entity();
        const auto base = [&](Identity& i, Name& n, Transform& t, Prototype& p) {
            i = identity(placed, sequence);
            n.text = plan.names[placed.name];
            t = bench::transform(placed);
            p.index = placed.prototype;
        };
        if (placed.commands && placed.timers) {
            entity.insert([&](Identity& i, Name& n, Transform& t, Prototype& p, Commands& c, Actions&, Timers& m) {
                base(i, n, t, p);
                c = commands(placed);
                m = timers(placed);
            });
        } else if (placed.commands) {
            entity.insert([&](Identity& i, Name& n, Transform& t, Prototype& p, Commands& c, Actions&) {
                base(i, n, t, p);
                c = commands(placed);
            });
        } else if (placed.timers) {
            entity.insert([&](Identity& i, Name& n, Transform& t, Prototype& p, Timers& m) {
                base(i, n, t, p);
                m = timers(placed);
            });
        } else {
            entity.insert(base);
        }
        const auto index = static_cast<std::uint32_t>(entity.id());
        if (index >= slots.size()) slots.resize(index + 1);
        slots[index] = {entity.id(), slots[index].generation + 1, true};
        return handle_of(entity.id());
    }
    void destroy(std::uint64_t handle) {
        if (!find(handle)) return;
        Slot& slot = slots[static_cast<std::uint32_t>(handle)];
        ecs_delete(world, slot.id);
        slot.live = false;
    }
    bool alive(std::uint64_t handle) const { return find(handle) != nullptr; }
    const Transform* transform(std::uint64_t handle) const {
        const Slot* slot = find(handle);
        return slot ? world.entity(slot->id).try_get<Transform>() : nullptr;
    }
    bool moving(std::uint64_t handle) const {
        const Slot* slot = find(handle);
        return slot && world.entity(slot->id).has<Moving>();
    }

    bool dispatch(std::uint64_t handle, std::uint32_t action) {
        const Slot* slot = find(handle);
        if (!slot) return false;
        const flecs::entity entity = world.entity(slot->id);
        entity.try_get_mut<Transform>()->position[2] += 1;
        if (Actions* actions = entity.try_get_mut<Actions>()) push_wait(*actions, action);
        return true;
    }
    bool start_move(std::uint64_t handle, Vec3 target, std::int64_t now, std::int64_t end) {
        const Slot* slot = find(handle);
        if (!slot) return false;
        const flecs::entity entity = world.entity(slot->id);
        if (!entity.has<Commands>() || entity.has<Moving>()) return false;
        const Vec3 from = entity.get<Transform>().position;
        entity.set<Moving>({from, target, now, end});
        return true;
    }

    // An arrival removes Moving from the table being iterated, so it goes through a stage.
    std::size_t advance(std::int64_t now) {
        std::size_t arrivals = 0;
        const flecs::world stage = world.get_stage(0);
        moving_query.iter(stage).each([&](flecs::entity entity, Moving& moving, Transform& transform) {
            if (!step(moving, transform, now)) return;
            entity.remove<Moving>();
            ++arrivals;
        });
        stage.merge();
        return arrivals;
    }
    std::size_t fire_timers(std::int64_t now) {
        std::size_t fired = 0;
        timer_query.each([&](Timers& timers) { fired += fire(timers, now); });
        return fired;
    }
    std::size_t scan_all(List<Transform>& snapshot) {
        snapshot.clear();
        all_query.each([&](const Identity&, const Transform& transform) { snapshot.push_back(transform); });
        return snapshot.size();
    }
    // Callbacks run after the pass. During it, a delete or a spawn would have to go through a
    // stage, which shows neither until it merges, while a script reads back at once what it did.
    template <typename Callback>
    void each_moving(Callback&& callback) {
        pending.clear();
        callback_query.each([&](flecs::entity entity, const Moving&, const Identity& identity) { pending.emplace_back(handle_of(entity.id()), identity.sequence); });
        for (const auto& [handle, sequence] : pending) {
            if (find(handle)) callback(handle, sequence);
        }
    }
    template <typename Visit>
    void each_ordered(Visit&& visit) {
        ordered_query.each([&](const Identity& identity) { visit(identity); });
    }

    Counts counts() const {
        const auto count = [](int value) { return static_cast<std::size_t>(value); };
        return {count(world.count<Identity>()), count(world.count<Commands>()), count(world.count<Timers>()), count(world.count<Moving>())};
    }
};
}

const char* flecs_version() { return FLECS_VERSION; }

Result run_flecs(const Plan& plan) {
    // Flecs allocates through its OS API, which must be set before the first world.
    static const bool counted = [] {
        ecs_os_set_api_defaults();
        ecs_os_api_t api = ecs_os_api;
        api.malloc_ = counted_malloc;
        api.realloc_ = counted_realloc;
        api.calloc_ = counted_calloc;
        api.free_ = counted_free;
        ecs_os_set_api(&api);
        return true;
    }();
    (void)counted;
    return run<FlecsStore>(plan);
}
}
