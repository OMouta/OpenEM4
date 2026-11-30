#include "ecs.hpp"
#include <entt/config/version.h>
#include <entt/entity/registry.hpp>

namespace {
// A 32-bit slot and a 32-bit version, so that the identifier serves as the script handle.
enum class Entity : std::uint64_t {};
using Registry = entt::basic_registry<Entity>;
}

// Callback passes iterate Moving while scripts delete any object. Deleting in place leaves a hole
// the view skips, where swap-and-pop would move an unvisited element into a visited place.
template <>
struct entt::component_traits<bench::Moving, Entity> {
    using element_type = bench::Moving;
    using entity_type = Entity;
    static constexpr bool in_place_delete = true;
    static constexpr std::size_t page_size = ENTT_PACKED_PAGE;
};

namespace bench {
namespace {
struct EnttStore {
    Registry registry;
    bool sorted = true;  // Whether Identity's storage is in spawn order.

    std::uint64_t spawn(const Placed& placed, const Plan& plan, std::uint64_t sequence) {
        const Entity entity = registry.create();
        registry.emplace<Identity>(entity, identity(placed, sequence));
        registry.emplace<Name>(entity, plan.names[placed.name]);
        registry.emplace<Transform>(entity, bench::transform(placed));
        registry.emplace<Prototype>(entity, placed.prototype);
        if (placed.commands) {
            registry.emplace<Commands>(entity, commands(placed));
            registry.emplace<Actions>(entity);
        }
        if (placed.timers) registry.emplace<Timers>(entity, timers(placed));
        sorted = false;
        return static_cast<std::uint64_t>(entity);
    }
    void destroy(std::uint64_t handle) {
        registry.destroy(Entity{handle});
        sorted = false;
    }
    bool alive(std::uint64_t handle) const { return registry.valid(Entity{handle}); }
    // A storage checks the version, so a stale handle finds nothing.
    const Transform* transform(std::uint64_t handle) const { return registry.try_get<Transform>(Entity{handle}); }
    bool moving(std::uint64_t handle) const { return registry.all_of<Moving>(Entity{handle}); }

    bool dispatch(std::uint64_t handle, std::uint32_t action) {
        const Entity entity{handle};
        Transform* transform = registry.try_get<Transform>(entity);
        if (!transform) return false;
        transform->position[2] += 1;
        if (Actions* actions = registry.try_get<Actions>(entity)) push_wait(*actions, action);
        return true;
    }
    bool start_move(std::uint64_t handle, Vec3 target, std::int64_t now, std::int64_t end) {
        const Entity entity{handle};
        const Transform* transform = registry.try_get<Transform>(entity);
        if (!transform || !registry.all_of<Commands>(entity) || registry.all_of<Moving>(entity)) return false;
        registry.emplace<Moving>(entity, transform->position, target, now, end);
        return true;
    }

    std::size_t advance(std::int64_t now) {
        std::size_t arrivals = 0;
        auto view = registry.view<Moving, Transform>();
        view.use<Moving>();
        view.each([&](Entity entity, Moving& moving, Transform& transform) {
            if (!step(moving, transform, now)) return;
            registry.remove<Moving>(entity);
            ++arrivals;
        });
        return arrivals;
    }
    std::size_t fire_timers(std::int64_t now) {
        std::size_t fired = 0;
        registry.view<Timers>().each([&](Timers& timers) { fired += fire(timers, now); });
        return fired;
    }
    std::size_t scan_all(List<Transform>& snapshot) {
        snapshot.clear();
        registry.view<const Identity, const Transform>().each([&](const Identity&, const Transform& transform) { snapshot.push_back(transform); });
        return snapshot.size();
    }
    // Callbacks run inside the view: deleting is immediate, and an object spawned during the pass
    // has no Moving, so the pass does not reach it.
    template <typename Callback>
    void each_moving(Callback&& callback) {
        auto view = registry.view<const Moving, const Identity>();
        view.use<Moving>();
        view.each([&](Entity entity, const Moving&, const Identity& identity) { callback(static_cast<std::uint64_t>(entity), identity.sequence); });
    }
    template <typename Visit>
    void each_ordered(Visit&& visit) {
        if (!sorted) {
            registry.sort<Identity>([](const Identity& a, const Identity& b) { return a.sequence < b.sequence; });
            sorted = true;
        }
        registry.view<const Identity>().each([&](const Identity& identity) { visit(identity); });
    }

    template <typename Component>
    std::size_t size() const {
        const auto* storage = registry.storage<Component>();
        return storage ? storage->size() : 0;
    }
    // Moving's storage counts its holes, so its view is counted instead.
    Counts counts() const {
        Counts counts{size<Identity>(), size<Commands>(), size<Timers>(), 0};
        registry.view<const Moving>().each([&](const Moving&) { ++counts.moving; });
        return counts;
    }
};
}

const char* entt_version() { return ENTT_VERSION; }

Result run_entt(const Plan& plan) { return run<EnttStore>(plan); }
}
