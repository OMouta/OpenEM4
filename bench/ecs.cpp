#include "ecs.hpp"
#include <charconv>
#include <cstdio>
#include <cstring>
#include <string_view>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#endif

// openem4_ecs [entities...] [--ticks n] [--repetitions n] [--library flecs|entt]
// Runs the T07 entity-store workload against Flecs and EnTT and prints one line per measurement:
// times per operation, memory, slot reuse, order hashes and checks. Exits 1 if a check fails.

namespace {
// Each block carries its size in front of it, which keeps malloc's 16-byte alignment.
constexpr std::size_t header = 16;
std::size_t live_bytes = 0;  // The benchmark runs on one thread.

std::byte* base(void* block) { return static_cast<std::byte*>(block) - header; }
std::size_t size_of(void* block) {
    std::size_t size = 0;
    std::memcpy(&size, base(block), sizeof size);
    return size;
}
void* take(std::size_t size) {
    auto* block = static_cast<std::byte*>(std::malloc(size + header));
    if (!block) return nullptr;
    std::memcpy(block, &size, sizeof size);
    live_bytes += size;
    return block + header;
}
void give(void* block) {
    if (!block) return;
    live_bytes -= size_of(block);
    std::free(base(block));
}
}

void* operator new(std::size_t size) {
    if (void* block = take(size ? size : 1)) return block;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) { return operator new(size); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept { return take(size ? size : 1); }
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept { return take(size ? size : 1); }
void operator delete(void* block) noexcept { give(block); }
void operator delete[](void* block) noexcept { give(block); }
void operator delete(void* block, std::size_t) noexcept { give(block); }
void operator delete[](void* block, std::size_t) noexcept { give(block); }
void operator delete(void* block, const std::nothrow_t&) noexcept { give(block); }
void operator delete[](void* block, const std::nothrow_t&) noexcept { give(block); }

namespace bench {
std::size_t heap_live() { return live_bytes; }
void* allocate(std::size_t size) { return take(size); }
void release(void* block) { give(block); }
void* reallocate(void* block, std::size_t size) {
    if (!block) return take(size);
    const std::size_t old = size_of(block);
    auto* moved = static_cast<std::byte*>(std::realloc(base(block), size + header));
    if (!moved) return nullptr;
    std::memcpy(moved, &size, sizeof size);
    live_bytes = live_bytes - old + size;
    return moved + header;
}

std::size_t resident() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS counters{};
    GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof counters);
    return counters.WorkingSetSize;
#elif defined(__APPLE__)
    mach_task_basic_info_data_t info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count);
    return info.resident_size;
#endif
}

// Shares from LA Mod v2.1's freeplay map, 5,945 objects: 6.1% persons, 13.4% vehicles, 2.2%
// houses, 0.2% open-house parts, 19.1% animated, 29 objects per name and 44 prototypes per 100
// objects. Mission 01's 982 objects have 10.8% persons and vehicles and 41 objects per name.
Plan make_plan(std::size_t entities, std::size_t ticks) {
    Plan plan;
    plan.entities = entities;
    plan.ticks = ticks;
    plan.seed = 0x0E4ull * 1000003 + entities;
    const std::size_t names = std::max<std::size_t>(1, entities / 29);
    for (std::size_t i = 0; i < names; ++i) plan.names.push_back("object" + std::to_string(i));
    plan.prototypes = static_cast<std::uint32_t>(std::max<std::size_t>(1, entities * 44 / 100));
    Rng rng{plan.seed};
    for (std::uint32_t i = 0; i < entities; ++i) {
        Placed placed;
        placed.map_id = i + 1;
        const std::uint32_t kind = rng.below(1000);
        placed.kind = kind < 61 ? Kind::person : kind < 195 ? Kind::vehicle : kind < 217 ? Kind::house : kind < 219 ? Kind::open_house : Kind::object;
        placed.name = rng.below(names);
        placed.prototype = rng.below(plan.prototypes);
        const float x = static_cast<float>(rng.below(32768)) - 16384;
        const float y = static_cast<float>(rng.below(32768)) - 16384;
        placed.position = {x, y, -782};
        placed.commands = placed.kind == Kind::person || placed.kind == Kind::vehicle ? 12 : 0;
        placed.timers = static_cast<std::uint8_t>(rng.below(1000) < 191 ? 1 + rng.below(2) : 0);
        plan.map.push_back(placed);
    }
    plan.dispatches = std::max<std::size_t>(10, entities / 10);
    plan.moves = std::max<std::size_t>(1, entities / 2000);
    plan.churn = std::max<std::size_t>(1, entities / 6000);
    plan.deaths = std::max<std::size_t>(1, entities / 6000);
    plan.lookups = std::max<std::size_t>(1, entities / 200);
    return plan;
}

// 360 of LA freeplay's 1,158 persons and vehicles are persons.
Placed civilian(const Plan& plan, Rng& rng, std::uint32_t map_id) {
    Placed placed;
    placed.map_id = map_id;
    placed.kind = rng.below(1000) < 311 ? Kind::person : Kind::vehicle;
    placed.name = rng.below(plan.names.size());
    placed.prototype = rng.below(plan.prototypes);
    const float x = static_cast<float>(rng.below(32768)) - 16384;
    const float y = static_cast<float>(rng.below(32768)) - 16384;
    placed.position = {x, y, -782};
    placed.commands = 12;
    placed.timers = rng.below(1000) < 191 ? 1 : 0;
    return placed;
}

const char* flecs_version();
const char* entt_version();
}

namespace {
using namespace bench;

// What the map's component values take in arrays of exactly their size, with what they own:
// what any store must hold for them.
std::size_t component_bytes(const Plan& plan) {
    std::size_t movers = 0, animated = 0;
    for (const Placed& placed : plan.map) {
        movers += placed.commands ? 1 : 0;
        animated += placed.timers ? 1 : 0;
    }
    const std::size_t before = heap_live();
    std::vector<Identity> identities;
    std::vector<Name> names;
    std::vector<Transform> transforms;
    std::vector<Prototype> prototypes;
    std::vector<Commands> commands_held;
    std::vector<Actions> actions;
    std::vector<Timers> timers_held;
    identities.reserve(plan.map.size());
    names.reserve(plan.map.size());
    transforms.reserve(plan.map.size());
    prototypes.reserve(plan.map.size());
    commands_held.reserve(movers);
    actions.reserve(movers);
    timers_held.reserve(animated);
    for (std::uint64_t sequence = 0; sequence < plan.map.size(); ++sequence) {
        const Placed& placed = plan.map[sequence];
        identities.push_back(identity(placed, sequence));
        names.push_back({plan.names[placed.name]});
        transforms.push_back(transform(placed));
        prototypes.push_back({placed.prototype});
        if (placed.commands) {
            commands_held.push_back(commands(placed));
            actions.emplace_back();
        }
        if (placed.timers) timers_held.push_back(timers(placed));
    }
    return heap_live() - before;
}

double median(std::vector<double> values) {
    std::ranges::sort(values);
    const std::size_t middle = values.size() / 2;
    return values.size() % 2 ? values[middle] : (values[middle - 1] + values[middle]) / 2;
}

double per(std::size_t bytes, std::size_t count) { return static_cast<double>(bytes) / static_cast<double>(count); }

struct Library {
    const char* name;
    Result (*run)(const Plan&);
    Result warmup;  // Untimed: it gives the memory figures, the resident set from a cold start.
    std::vector<Result> results;
};

// Prints a library's rows; returns whether its checks passed.
bool report(const Library& library, const Plan& plan, std::size_t component) {
    const std::vector<Result>& results = library.results;
    const std::size_t n = plan.entities;
    for (std::size_t op = 0; op < op_count; ++op) {
        std::vector<double> values;
        for (const Result& result : results) values.push_back(result.ns[op]);
        std::printf("time %s %zu %s %s %.1f %.1f %.1f\n", library.name, n, op_names[op], op_units[op], median(values), std::ranges::min(values), std::ranges::max(values));
    }
    const Result& first = library.warmup;
    std::printf("memory %s %zu %zu %.1f %.1f %.1f %.1f\n", library.name, n, first.heap_world, per(first.heap_spawned - first.heap_world, n), per(component, n),
                per(first.heap_end - first.heap_world, first.spawned - first.deleted), per(first.resident_spawned, n));
    std::printf("handles %s %zu %zu %zu %zu %zu\n", library.name, n, first.spawned, first.deleted, first.reused_slots, first.max_reuse);
    std::printf("order %s %zu %016llx %016llx\n", library.name, n, static_cast<unsigned long long>(first.native_hash), static_cast<unsigned long long>(first.ordered_hash));

    std::string failure = first.failures.empty() ? "" : first.failures.front();
    for (const Result& result : results) {
        if (failure.empty() && !result.failures.empty()) failure = result.failures.front();
        if (failure.empty() && (result.native_hash != first.native_hash || result.ordered_hash != first.ordered_hash || result.checksum != first.checksum)) {
            failure = "the repetitions differ";
        }
    }
    std::printf("check %s %zu %s%s%s\n", library.name, n, failure.empty() ? "pass" : "FAIL", failure.empty() ? "" : " ", failure.c_str());
    return failure.empty();
}

bool number(std::string_view text, std::size_t& value) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size();
}

int usage() {
    std::fputs("usage: openem4_ecs [entities...] [--ticks n] [--repetitions n] [--library flecs|entt]\n", stderr);
    return 2;
}
}

int main(int argc, char** argv) {
    std::vector<std::size_t> sizes;
    std::size_t ticks = 200, repetitions = 9;
    std::string_view only;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument = argv[i];
        std::size_t value = 0;
        if ((argument == "--ticks" || argument == "--repetitions" || argument == "--library") && i + 1 < argc) {
            const std::string_view next = argv[++i];
            if (argument == "--library") {
                if (next != "flecs" && next != "entt") return usage();
                only = next;
            } else if (!number(next, value) || value == 0) {
                return usage();
            } else {
                (argument == "--ticks" ? ticks : repetitions) = value;
            }
        } else if (number(argument, value) && value >= 100) {
            sizes.push_back(value);
        } else {
            return usage();
        }
    }
    if (sizes.empty()) sizes = {1000, 6000, 50000};

#if defined(__clang__)
    const std::string compiler = "clang " __clang_version__;
#elif defined(_MSC_VER)
    const std::string compiler = "MSVC " + std::to_string(_MSC_FULL_VER);
#endif
    std::printf("# openem4_ecs: Flecs %s, EnTT %s, %s, %zu ticks of 50 ms, %zu repetitions\n", flecs_version(), entt_version(), compiler.c_str(), ticks, repetitions);
    std::printf("# time <library> <entities> <operation> <unit> <median ns> <min ns> <max ns>\n");
    std::printf("# memory <library> <entities> <empty store bytes> <store bytes per entity> <component bytes per entity> <store bytes per live entity after play> <resident bytes per entity>\n");
    std::printf("# handles <library> <entities> <spawned> <deleted> <slots reused> <most objects in one slot>\n");
    std::printf("# order <library> <entities> <callback pass order hash> <spawn order hash>\n");
    std::printf("# check <library> <entities> <pass|FAIL> [first failure]\n");
    std::printf("# Each library runs once untimed first. Memory comes from that run; its resident growth is clean only for the first library at the first size, so use --library and one size for it.\n");

    bool passed = true;
    for (const std::size_t entities : sizes) {
        const Plan plan = make_plan(entities, ticks);
        std::size_t movers = 0, animated = 0;
        for (const Placed& placed : plan.map) {
            movers += placed.commands ? 1 : 0;
            animated += placed.timers ? 1 : 0;
        }
        std::printf("# %zu entities: %zu persons and vehicles, %zu animated, %zu names; per tick %zu dispatches, %zu moves, %zu spawn and delete, %zu deaths in callbacks, %zu name lookups\n",
                    entities, movers, animated, plan.names.size(), plan.dispatches, plan.moves, plan.churn, plan.deaths, plan.lookups);
        const std::size_t component = component_bytes(plan);
        std::vector<Library> libraries;
        if (only.empty() || only == "flecs") libraries.push_back({"flecs", run_flecs, {}});
        if (only.empty() || only == "entt") libraries.push_back({"entt", run_entt, {}});
        for (Library& library : libraries) library.warmup = library.run(plan);
        // Alternate which library runs first, so that neither always finds a warm heap.
        for (std::size_t repetition = 0; repetition < repetitions; ++repetition) {
            for (std::size_t i = 0; i < libraries.size(); ++i) {
                Library& library = libraries[repetition % 2 ? libraries.size() - 1 - i : i];
                library.results.push_back(library.run(plan));
            }
        }
        for (const Library& library : libraries) passed = report(library, plan, component) && passed;
        if (libraries.size() == 2) {
            // The same objects in the same spawn order, and the same work done: dispatches that found
            // their object, arrivals, timers fired, objects found by name and the positions read.
            const Result& flecs = libraries[0].results.front();
            const Result& entt = libraries[1].results.front();
            const bool same = flecs.ordered_hash == entt.ordered_hash && flecs.checksum == entt.checksum;
            std::printf("check both %zu %s%s\n", entities, same ? "pass" : "FAIL", same ? "" : " the libraries' worlds differ");
            passed = passed && same;
        }
    }
    return passed ? 0 : 1;
}
