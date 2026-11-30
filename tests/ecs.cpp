#include <catch2/catch_test_macros.hpp>
#include <entt/entity/registry.hpp>
#include <flecs.h>
#include <cstdint>
#include <string>
#include <vector>

// What Flecs and EnTT do with the identifiers and iteration order that scripts would see, for the
// T07 comparison. Spec section 7 needs a deleted entity's handle to stay invalid after its slot
// is reused, and an iteration order that storage changes do not disturb.
namespace {
struct Seq {
    int value = 0;
};
struct Tag {};
// EnTT removes this one in place, leaving a hole that the next element fills.
struct InPlace {
    static constexpr bool in_place_delete = true;
    int value = 0;
};
// A 32-bit index and a 32-bit version. EnTT's default identifier has 20 and 12 bits.
enum class Id64 : std::uint64_t {};
using Traits64 = entt::entt_traits<Id64>;

std::uint32_t slot(flecs::entity_t id) { return static_cast<std::uint32_t>(id); }

char letter(int value) { return static_cast<char>('A' + value); }

template <typename Query>
std::string flecs_order(const Query& query) {
    std::string order;
    query.each([&](const Seq& seq) { order += letter(seq.value); });
    return order;
}

template <typename Component, typename Registry>
std::string entt_order(Registry& registry) {
    std::string order;
    registry.template view<const Component>().each([&](const Component& component) { order += letter(component.value); });
    return order;
}
}

TEST_CASE("Flecs: a deleted id stays dead when its slot is reused, until the 16-bit generation wraps") {
    flecs::world world;
    const flecs::entity_t first = world.entity().id();
    ecs_delete(world, first);
    const flecs::entity_t second = world.entity().id();
    CHECK(slot(second) == slot(first));
    CHECK(ECS_GENERATION(second) == ECS_GENERATION(first) + 1);
    CHECK_FALSE(ecs_is_alive(world, first));
    CHECK(ecs_is_alive(world, second));

    SECTION("the slot deleted last is reused first") {
        const flecs::entity_t a = world.entity().id();
        const flecs::entity_t b = world.entity().id();
        ecs_delete(world, a);
        ecs_delete(world, b);
        CHECK(slot(world.entity().id()) == slot(b));
        CHECK(slot(world.entity().id()) == slot(a));
    }
    SECTION("after 65,536 reuses of its slot the first id is alive again") {
        flecs::entity_t current = second;
        for (int reuse = 2; reuse <= 65536; ++reuse) {
            ecs_delete(world, current);
            current = world.entity().id();
        }
        CHECK(current == first);
        CHECK(ecs_is_alive(world, first));
    }
}

TEST_CASE("Flecs iterates tables, then rows; a delete moves its table's last row into the hole") {
    const auto replay = [](flecs::world& world, std::vector<std::string>& orders) {
        const auto all = world.query<const Seq>();
        std::vector<flecs::entity> units;
        for (int i = 0; i < 5; ++i) units.push_back(world.entity().set<Seq>({i}));
        orders.push_back(flecs_order(all));
        units[1].destruct();
        orders.push_back(flecs_order(all));
        const flecs::entity respawned = world.entity().set<Seq>({5});
        CHECK(slot(respawned) == slot(units[1]));
        orders.push_back(flecs_order(all));
        // C moves to the table of (Seq, Tag).
        units[2].add<Tag>();
        orders.push_back(flecs_order(all));
        const auto by_value = [](flecs::entity_t, const Seq* a, flecs::entity_t, const Seq* b) { return (a->value > b->value) - (a->value < b->value); };
        orders.push_back(flecs_order(world.query_builder<const Seq>().order_by<Seq>(by_value).cached().build()));
    };
    flecs::world world;
    std::vector<std::string> orders;
    replay(world, orders);
    CHECK(orders == std::vector<std::string>{"ABCDE", "AECD", "AECDF", "AEFDC", "ACDEF"});

    flecs::world again;
    std::vector<std::string> repeated;
    replay(again, repeated);
    CHECK(repeated == orders);
}

TEST_CASE("Flecs: a delete or a set queued on a stage is not seen until the stage merges") {
    // Flecs 4.2 has no deferred mode on the world; a structural change during iteration goes
    // through a stage.
    flecs::world world;
    const flecs::entity unit = world.entity().set<Seq>({1});
    const flecs::world stage = world.get_stage(0);
    unit.stage(stage).destruct();
    CHECK(unit.is_alive());
    const flecs::entity spawned = stage.entity().set<Seq>({2});
    CHECK(spawned.is_alive());
    CHECK(spawned.try_get<Seq>() == nullptr);
    stage.merge();
    CHECK_FALSE(unit.is_alive());
    REQUIRE(spawned.try_get<Seq>() != nullptr);
    CHECK(spawned.try_get<Seq>()->value == 2);
}

TEST_CASE("Flecs: a name names one entity in its scope") {
    // Mission 01's map gives 982 objects 24 names, so the engine needs its own name index.
    flecs::world world;
    const flecs::entity first = world.entity("worker01");
    CHECK(world.entity("worker01") == first);
}

TEST_CASE("EnTT: a destroyed identifier stays invalid when its slot is reused, until the version wraps") {
    SECTION("64-bit identifiers wrap after 2^32 - 1 reuses of a slot") {
        entt::basic_registry<Id64> registry;
        const Id64 first = registry.create();
        registry.destroy(first);
        const Id64 second = registry.create();
        CHECK(Traits64::to_entity(second) == Traits64::to_entity(first));
        CHECK(Traits64::to_version(second) == Traits64::to_version(first) + 1);
        CHECK_FALSE(registry.valid(first));
        CHECK(registry.valid(second));

        const Id64 a = registry.create();
        const Id64 b = registry.create();
        registry.destroy(a);
        registry.destroy(b);
        CHECK(Traits64::to_entity(registry.create()) == Traits64::to_entity(b));
        CHECK(Traits64::to_entity(registry.create()) == Traits64::to_entity(a));

        // Jump to the last version instead of reusing the slot 4 billion times. The next one
        // skips the tombstone version 0xFFFFFFFF and wraps to the first identifier's 0.
        registry.destroy(second, 0xFFFFFFFEu);
        const Id64 last = registry.create();
        CHECK(Traits64::to_version(last) == 0xFFFFFFFEu);
        registry.destroy(last);
        CHECK(registry.create() == first);
        CHECK(registry.valid(first));
    }
    SECTION("32-bit identifiers wrap after 4,095 reuses") {
        entt::registry registry;
        const entt::entity first = registry.create();
        entt::entity current = first;
        for (int reuse = 1; reuse <= 4095; ++reuse) {
            registry.destroy(current);
            current = registry.create();
        }
        CHECK(current == first);
        CHECK(registry.valid(first));
    }
}

TEST_CASE("EnTT iterates a storage newest first; a delete moves the last element into the hole unless it deletes in place") {
    const auto replay = [](entt::basic_registry<Id64>& registry, std::vector<std::string>& orders) {
        std::vector<Id64> units;
        for (int i = 0; i < 5; ++i) {
            units.push_back(registry.create());
            registry.emplace<Seq>(units.back(), i);
            registry.emplace<InPlace>(units.back(), i);
        }
        const auto record = [&] {
            orders.push_back(entt_order<Seq>(registry));
            orders.push_back(entt_order<InPlace>(registry));
        };
        record();
        registry.destroy(units[1]);
        record();
        const Id64 respawned = registry.create();
        CHECK(Traits64::to_entity(respawned) == Traits64::to_entity(units[1]));
        registry.emplace<Seq>(respawned, 5);
        registry.emplace<InPlace>(respawned, 5);
        record();
        registry.sort<Seq>([](const Seq& a, const Seq& b) { return a.value < b.value; });
        orders.push_back(entt_order<Seq>(registry));
    };
    entt::basic_registry<Id64> registry;
    std::vector<std::string> orders;
    replay(registry, orders);
    CHECK(orders == std::vector<std::string>{"EDCBA", "EDCBA", "DCEA", "EDCA", "FDCEA", "EDCFA", "ACDEF"});

    entt::basic_registry<Id64> again;
    std::vector<std::string> repeated;
    replay(again, repeated);
    CHECK(repeated == orders);
}

TEST_CASE("EnTT: destroying an entity that a view has yet to visit") {
    entt::basic_registry<Id64> registry;
    std::vector<Id64> units;
    for (int i = 0; i < 5; ++i) {
        units.push_back(registry.create());
        registry.emplace<Seq>(units.back(), i);
        registry.emplace<InPlace>(units.back(), i);
    }
    std::string visited;
    SECTION("moves the last element into its place, which the view then visits again") {
        registry.view<const Seq>().each([&](const Seq& seq) {
            visited += letter(seq.value);
            if (seq.value == 4) registry.destroy(units[2]);
        });
        CHECK(visited == "EDEBA");
    }
    SECTION("leaves a hole that the view skips, when the storage deletes in place") {
        registry.view<const InPlace>().each([&](const InPlace& seq) {
            visited += letter(seq.value);
            if (seq.value == 4) registry.destroy(units[2]);
        });
        CHECK(visited == "EDBA");
    }
}
