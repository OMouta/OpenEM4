# Flecs and EnTT for the entity store

T07 item 1. Spec section 7 leaves the entity store to Flecs or EnTT and requires stable script handles, an iteration order that storage changes do not disturb, and a deleted entity's handle that stays invalid after its slot is reused. This compares the two on a workload shaped like this game's, on Windows x64. Two sections near the end give macOS ARM64 numbers, from the hosted runner and from an M5 MacBook Air. The selection is the project owner's to confirm.

Recommendation: EnTT 4.0.0 with a 64-bit identifier. Reasons and what would change them are at the end.

## Setup

| | Flecs | EnTT |
|---|---|---|
| Version and revision | 4.2.0, `6566d4b7bdc597d0b74d5e0a4104d4ae6ac49402` | 4.0.0, `85c6bba014049b5de8fad49d25424df2f1f6a8c1` |
| Licence | MIT, copied to `bin/licenses/Flecs.txt` | MIT, copied to `bin/licenses/EnTT.txt` |
| Built as | `distr/flecs.c` as C, static | Headers from `src`, entity module only |
| Features | `FLECS_CUSTOM_BUILD` with `FLECS_CPP`, `FLECS_CACHED_QUERIES`, `FLECS_QUERY_PLANS` and `FLECS_OS_API_IMPL`. Systems, pipeline, timers, reflection, JSON, script, REST, stats, prefabs and entity ranges are off. | Default configuration. `entt::basic_registry` over `enum class Entity : std::uint64_t`. |
| Language | C99 core, C++17 API | C++20 |

Both are fetched by commit archive in `CMakeLists.txt`. When this was measured neither was linked by the player; since T07 item 2 moved the world onto EnTT, `openem4_content` links EnTT and so the player does, while Flecs is still linked only by `openem4_tests` and `openem4_ecs`. Release builds with identical flags: MSVC 19.50.35727, `/O2 /Ob2 /DNDEBUG /MD /EHsc -std:c++latest`, `flecs.c` with the same flags as C. `NDEBUG` turns off both libraries' asserts. The machine is an AMD Ryzen 7 2700X (8 cores, 3.7 GHz) with 32 GB, Windows 11 Pro 26200, in use as a desktop while measuring.

## Workload

`bench/ecs.hpp` holds the workload and `bench/ecs_flecs.cpp` and `bench/ecs_entt.cpp` the two stores. One integer generator (splitmix64) makes every choice and a move ends by time alone, so both stores perform the same operations, and the order hashes come out the same on macOS.

Sizes and shares come from the installed maps, read with `content::read_e4m`:

| Quantity | Used | Source |
|---|---|---|
| Entities | 1,000; 6,000; 50,000 | Mission 01 places 982 objects, LA Mod v2.1 freeplay 5,945. 50,000 is synthetic headroom. |
| Persons and vehicles | 19.5% | LA freeplay: 360 persons and 798 vehicles. Mission 01 has 10.8%, Data's freeplay 6.5%. |
| Animated objects | 19.1% | LA freeplay 1,135; mission 01 186 of 982. |
| Objects per name | 29 | LA freeplay: 203 names. Mission 01: 982 objects, 24 names. |
| Prototypes per 100 objects | 44 | LA freeplay: 2,617. |

Components, after `src/game`'s `Object` and what T08 adds:

| Component | Held by | Contents |
|---|---|---|
| `Identity` | all | map ID, kind, spawn sequence |
| `Name` | all | `std::string` |
| `Transform` | all | position and 3×3 rotation |
| `Prototype` | all | index |
| `Commands` | persons and vehicles | 12 command indexes (assumed count) |
| `Actions` | persons and vehicles | queue of at most 8 waits |
| `Timers` | animated objects | 1 or 2 periodic timers |
| `Moving` | units on the move | start, target, start and end time |

Operations, each timed separately per 50 ms tick for 200 ticks. Rates are assumptions, scaled by N entities:

| Operation | Per tick | What it does |
|---|---|---|
| `spawn_map` | once | Spawns every placed object with its components. |
| `dispatch` | N/10 | A host call: looks up a handle drawn from every object ever spawned, so some are stale, moves the object and queues a wait if it has `Actions`. 600 a tick at 6,000 is headroom: a T06 order runs two or three callbacks with a few host calls each. |
| `start_move` | N/2,000 | Orders a person or vehicle to move for 0.5 to 10 s, adding `Moving`. Before the first tick a quarter of them get a move. |
| `spawn_delete` | N/6,000, at least 1 | Deletes a random person or vehicle and spawns a civilian, outside any pass. |
| `tick_moving` | once | Advances every `Moving` unit and removes `Moving` on arrival. |
| `tick_timers` | once | Fires due timers. |
| `tick_all` | once | Copies every `Transform` into a snapshot through an `Identity, Transform` query. |
| `callbacks` | once | A script callback per moving unit. N/6,000 of them, at least 1, delete a random person or vehicle, which the pass may have visited, may be visiting or may still have to visit, spawn a civilian, and read both back. |
| `name_lookup` | N/200 | `GetGameObjects(name)`: the host's name index, then each object's position. About 29 objects each. |
| `ordered_all` | once | Every object in spawn order. |

Each run checks, and fails the process on: component counts after the map and after play; every handle alive exactly when its object is; slots reused; a callback pass visiting each unit moving at its start exactly once unless deleted first, never an object after its deletion, never one spawned during the pass; a deleted handle dead at once; a spawned object's position readable at once; an ordered pass strictly increasing and complete; all repetitions giving the same hashes and work. Across libraries, the spawn-order hash and a checksum of the work done (dispatches that found their object, arrivals, timers fired, objects found and positions read) must match. Switching EnTT's `Moving` to swap-and-pop makes the callback check fail with "a pass visited an object twice".

Each store uses its library the way its documentation shows:

- Flecs. `insert` adds all of a spawn's components in one move between tables. Queries are cached. Arrivals remove `Moving` through a stage that is merged after the pass. A callback pass collects the moving units, then runs callbacks outside the iteration, because a stage hides deletes and sets until it merges (tests below). The ordered pass is an `order_by` query. The host keeps a 32-bit generation per Flecs slot and hands out the slot with that generation as the script handle.
- EnTT. The identifier is the script handle. `emplace` adds components one storage at a time. `Moving` deletes in place, so callbacks run inside the view and delete at once. The ordered pass sorts `Identity`'s storage with `registry.sort` when an object was spawned or deleted since the last sort. `entt::insertion_sort` took 415 µs a pass at 6,000 against 247 µs for the default `std::sort`, so the default stays.

Timing uses `steady_clock` around each operation's batch. Each size runs both libraries once untimed, then 9 timed repetitions, alternating which library goes first. Tables give the median and the range over the repetitions. Memory comes from the untimed run: the benchmark replaces `operator new` and Flecs's OS API allocator with a counter, and the host's own bookkeeping allocates outside it.

To reproduce, from `build/native`: `openem4_ecs` runs all three sizes, `openem4_ecs 6000 --library flecs --repetitions 1` one library in a fresh process.

## Times

Medians on Windows, from one run of `openem4_ecs`. A second run gave medians up to about 40% apart at 1,000 and 6,000 entities and within 15% at 50,000. Every ratio above 1.3 or below 0.8 kept its direction in the second run; ratios near 1 can flip.

1,000 entities:

| Operation | Per | Flecs | Flecs min to max | EnTT | EnTT min to max | Flecs / EnTT |
|---|---|---:|---:|---:|---:|---:|
| spawn_map | entity, ns | 1182 | 1113 to 1981 | 807 | 774 to 972 | 1.46 |
| dispatch | call, ns | 57 | 50 to 79 | 40 | 35 to 61 | 1.44 |
| start_move | call, ns | 480 | 400 to 799 | 142 | 109 to 288 | 3.39 |
| spawn_delete | pair, ns | 1914 | 1619 to 2660 | 1654 | 1298 to 2354 | 1.16 |
| tick_moving | tick, µs | 0.9 | 0.7 to 1.5 | 0.7 | 0.6 to 1.6 | 1.26 |
| tick_timers | tick, µs | 1.3 | 1.2 to 1.6 | 1.0 | 0.9 to 1.5 | 1.30 |
| tick_all | tick, µs | 3.2 | 3.1 to 4.0 | 4.6 | 4.2 to 6.3 | 0.69 |
| callbacks | tick, µs | 2.7 | 2.4 to 3.6 | 2.3 | 2.0 to 3.8 | 1.15 |
| name_lookup | call, ns | 503 | 457 to 690 | 351 | 287 to 457 | 1.43 |
| ordered_all | tick, µs | 65.8 | 62.7 to 77.7 | 31.0 | 27.0 to 37.7 | 2.12 |

6,000 entities, LA freeplay's size:

| Operation | Per | Flecs | Flecs min to max | EnTT | EnTT min to max | Flecs / EnTT |
|---|---|---:|---:|---:|---:|---:|
| spawn_map | entity, ns | 933 | 880 to 1207 | 682 | 628 to 868 | 1.37 |
| dispatch | call, ns | 111 | 85 to 185 | 57 | 53 to 85 | 1.94 |
| start_move | call, ns | 983 | 677 to 1316 | 291 | 271 to 332 | 3.38 |
| spawn_delete | pair, ns | 4066 | 3284 to 5545 | 3520 | 3370 to 4144 | 1.16 |
| tick_moving | tick, µs | 4.7 | 4.0 to 7.8 | 3.6 | 3.4 to 5.5 | 1.29 |
| tick_timers | tick, µs | 13.1 | 9.9 to 21.5 | 7.9 | 7.4 to 12.8 | 1.65 |
| tick_all | tick, µs | 30.3 | 26.0 to 36.6 | 27.5 | 26.3 to 31.1 | 1.10 |
| callbacks | tick, µs | 9.8 | 7.8 to 18.8 | 11.0 | 10.3 to 18.1 | 0.89 |
| name_lookup | call, ns | 958 | 818 to 2042 | 345 | 308 to 378 | 2.78 |
| ordered_all | tick, µs | 454 | 442 to 571 | 225 | 216 to 239 | 2.01 |

50,000 entities:

| Operation | Per | Flecs | Flecs min to max | EnTT | EnTT min to max | Flecs / EnTT |
|---|---|---:|---:|---:|---:|---:|
| spawn_map | entity, ns | 928 | 899 to 1262 | 671 | 607 to 733 | 1.38 |
| dispatch | call, ns | 345 | 332 to 400 | 225 | 213 to 256 | 1.53 |
| start_move | call, ns | 1361 | 1312 to 1560 | 516 | 487 to 574 | 2.64 |
| spawn_delete | pair, ns | 4615 | 4430 to 5133 | 5982 | 5416 to 6515 | 0.77 |
| tick_moving | tick, µs | 50.7 | 48.8 to 55.9 | 124.7 | 109.1 to 152.2 | 0.41 |
| tick_timers | tick, µs | 199 | 183 to 227 | 209 | 197 to 251 | 0.95 |
| tick_all | tick, µs | 375 | 362 to 423 | 492 | 466 to 581 | 0.76 |
| callbacks | tick, µs | 238 | 219 to 264 | 559 | 548 to 606 | 0.43 |
| name_lookup | call, ns | 3775 | 3496 to 4611 | 1724 | 1556 to 2192 | 2.19 |
| ordered_all | tick, µs | 5226 | 5086 to 5864 | 3151 | 3094 to 3918 | 1.66 |

Summed per tick at these rates:

| Entities | Flecs without ordered pass | EnTT without ordered pass | Flecs with it | EnTT with it |
|---:|---:|---:|---:|---:|
| 1,000 | 19 µs | 16 µs | 85 µs | 47 µs |
| 6,000 | 160 µs | 99 µs | 614 µs | 325 µs |
| 50,000 | 3.6 ms | 3.0 ms | 8.8 ms | 6.2 ms |

Against a 50 ms tick both are small at the installed sizes. EnTT is faster at what scripts drive one object at a time: handle lookups, adding a component, spawning. Flecs is faster at passes over a subset of a large world, because a query reads `Moving`, `Transform` and `Identity` from the same table rows, where an EnTT view reaches each further component through that storage's sparse array. A full pass in spawn order is the most expensive operation in both: Flecs merges slices across every table an `order_by` query matches, and EnTT sorts a storage that each spawn and delete disorders. Script-visible lists are usually filtered first, by name or type, and the host's indexes can keep them in spawn order, so a full ordered pass per tick is an upper bound.

## Memory

Heap counted by the benchmark, in bytes per entity. "Store" excludes the empty store; component values alone, in arrays of exactly their size with what they own, take 123 bytes per entity. Resident growth was measured from before the store to after the map, in a fresh process per library and size, and includes the host's bookkeeping.

| Entities | Empty store, Flecs | Empty store, EnTT | Store, Flecs | Store, EnTT | After play per live entity, Flecs | After play, EnTT | Resident, Flecs | Resident, EnTT |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1,000 | 261,562 | 192 | 331 | 498 | 468 | 589 | 1,180 | 553 |
| 6,000 | 261,562 | 192 | 198 | 285 | 320 | 327 | 392 | 243 |
| 50,000 | 261,562 | 192 | 180 | 248 | 314 | 286 | 235 | 284 |

Above the component values, Flecs adds about 57 bytes per entity at 50,000 and EnTT about 125: each of EnTT's seven storages keeps a sparse array and a packed array of 8-byte identifiers, twice what the default 32-bit identifier needs. EnTT's sparse pages hold 4,096 entries, which is most of its cost at 1,000. Flecs starts from 261 KB for the world with its queries, so in total it holds more at 1,000 entities and less from 6,000: 1.4 MB against 1.7 MB there. After play, both hold the grown action queues; Flecs's further growth is probably the sorted query's slices.

## Compile time and binary size

Measured with `cl` and `link` and the benchmark's flags, as the median of 5 compiles in each of two sessions. Sizes come from linking `bench/ecs.cpp` with one real store and a stub for the other, against both stubs.

| | Flecs | EnTT |
|---|---|---|
| Library build | `flecs.c`: 3.2 to 4.0 s, once | none |
| Including the header in a small file, beyond `<string>` and `<vector>` | 0 to 0.15 s | 1.6 to 1.8 s |
| The workload's store file | 5.0 to 5.1 s | 9.6 to 9.7 s |
| Executable size added to the driver alone (55,296 bytes) | 401,920 bytes | 116,224 bytes |

EnTT's cost falls on every file that includes the registry, so the engine should keep those to a few. Flecs's 400 KB is mostly core code this engine would not call.

## Handles

| | Flecs | EnTT |
|---|---|---|
| Identifier | 64 bits: 32-bit slot, 16-bit generation in bits 32 to 47, flag bits above | Default 32 bits: 20-bit slot, 12-bit version. Used here: 64 bits, 32 and 32 |
| Slot reuse | The slot deleted last is reused first | The same |
| A deleted identifier is dead | At once, unless the delete was queued on a stage; then not until the stage merges | At once |
| Wrap | After 65,536 reuses of one slot the first identifier is alive again | 32-bit: after 4,095 reuses. 64-bit: after 2^32 − 1, skipping the tombstone version |
| Script handle | Needs the host's own table: a 32-bit generation per slot | The identifier itself |

`tests/ecs.cpp` shows each row: a slot reused with its old identifier dead, newest-first reuse, the wrap, and Flecs's staged delete. In the benchmark, random victims spread reuse: at most 10 objects shared a slot in 10 simulated seconds. Newest-first reuse concentrates it when the same object is created and deleted over and over. Scripts do both (`CreatePerson` has 81 call sites in LA Mod, `PushActionDeleteOwner` 64). A script that creates and deletes a helper object every 50 ms tick would bring a Flecs identifier back to life in 55 minutes, an EnTT 32-bit one in 3.4 minutes and an EnTT 64-bit one in 6.8 years. With 32-bit generations the host's Flecs table matches that last figure; its cost is inside the Flecs `dispatch` times above.

The script-visible `GetID` and `Game::GetActor(int)` (52 Data call sites) name objects by integer ID, which needs a host index with either library. So do names: EM4 maps repeat them and Flecs keeps one entity per name in a scope (`world.entity("worker01")` twice returns the same entity).

## Iteration order

| | Flecs | EnTT |
|---|---|---|
| Native order | Tables in creation order, rows in insertion order | A storage's packed array from its newest element; a view follows its smallest storage unless told otherwise with `use` |
| After a delete | The table's last row moves into the hole | Swap-and-pop moves the last element into the hole; in-place deletion leaves a hole the next element fills |
| After adding or removing a component | The entity moves to the end of another table, so starting or ending a move reorders it | Only that component's storage changes |
| Deleting an unvisited entity during a pass | Release builds do not lock tables; an unstaged structural change during iteration is unchecked. A stage queues it | Swap-and-pop makes the view visit the moved element twice; in-place deletion is safe |
| Sorted iteration | `order_by` on a cached query. In 4.2.0 it needs `FLECS_QUERY_PLANS`: without it the query returns whole tables where it should return slices and repeats entities that span tables | `registry.sort`, which a storage with holes must compact first |

`tests/ecs.cpp` pins each library's order across a delete, a re-spawn into the same slot, a component change and a sort, and shows that replaying the operations gives the same order. Neither keeps spawn order after storage changes, so where scripts see an order the host supplies it from the spawn sequence. Both are deterministic: the benchmark's callback-order and spawn-order hashes matched across repetitions and across two processes, and the spawn-order hash matched between the libraries.

Spawn-order hashes on Windows, for comparison with macOS: ctest's tier (1,000 entities, 100 ticks) `eeaf4a09afe2473e`; 200 ticks at 1,000, 6,000 and 50,000 `6ce0d85bb5589c5f`, `92c1d25736fc1e56` and `46c3494e302fe4d7`. The M5 Air gives the same four, and the hosted macOS runner the first.

## Maintenance

Release history from the GitHub release pages:

- Flecs made 13 releases from 4.0.0 (July 2024) to 4.2.0 (4 November 2026). All but 4.1.4 list breaking changes, 48 listed in all, patch releases included: 4.1.6 stopped iterating query groups in order by default. 4.1.0 made `get` return references. 4.2.0 lists 13, among them the removal of `defer_begin` and `defer_end`, which the first draft of the tests used, and the move of cached queries and query plans into addons. The `order_by` problem above is still on the master branch of 30 November 2026.
- EnTT made four releases in the same period: 3.14 (October 2024), 3.15 (March 2025), 3.16 (November 2025) and 4.0.0 (July 2026). Their breaking changes to the entity module number 8, 2, 3 and 1; 3.15 and 3.16 mostly deprecate, and 4.0.0 removes what was deprecated. 4.0.0 requires C++20 and drops its own copies of standard utilities.

Both build here with MSVC 19.50 under C++23, with Apple Clang 17.0.0 on the hosted macOS ARM64 runner and with Apple Clang 21.0.0 on the M5 Air. Upstream, Flecs's CI builds on macOS and on Windows with MSVC and clang-cl; EnTT's tests the 64-bit identifier on Windows, macOS and Linux with C++20 and C++23.

What the engine would use. From Flecs: entities, components, cached queries, stages, perhaps `order_by`. Not its systems, pipeline or timers, since T07 item 3 writes its own scheduler; not its names; not reflection or JSON unless saves use them. From EnTT: the registry, storages, views and sorting, perhaps snapshots. Not meta, signals, processes or resources.

The script host. Host calls arrive from a tree-walking interpreter in any order, and a script reads back at once what it changed. Every EnTT operation is immediate, so a callback can run inside a pass when the pass leads with an in-place storage. A spawn inside such a pass is only reached by it if the new entity gets the leading component, because it would fill a hole. Flecs 4.2 has no deferred mode on the world: during iteration, changes go through a stage and are invisible until it merges, so callbacks run after the pass, and a host call that changes structure by mistake inside a pass corrupts it silently in a release build.

Deterministic state capture, T07 item 2. EnTT's snapshot writes the identifier storage with its free list and versions, and each storage in packed order, holes included. Its loader recreates each identifier with its version and restores the free list, so identifiers recycle as before the save; whether every storage also iterates as before is for item 2 to test. Flecs revives identifiers one at a time with `ecs_make_alive` and I found no call that restores its list of recycled identifiers, so a Flecs host would own slot allocation itself to give the same handles after a load. Its serializer needs the JSON and reflection addons, which this build leaves out.

A custom job scheduler, T07 item 3. Neither needs its own threads. Flecs splits a query among workers with `worker(index, count)` and gives each thread a stage for structural changes, merged afterwards. An EnTT job reads or writes slices of a storage, and the engine queues structural changes itself. Flecs has more of this ready, with the same limit: what a worker queues is invisible until the merge.

## Recommendation

EnTT 4.0.0 with `enum class Entity : std::uint64_t`.

- Its identifier can be the script handle: invalid at once on delete, 2^32 − 1 reuses before a wrap. Flecs needs the host's own generation table.
- It fits a script host that mutates entities from callbacks: no stages, no hidden writes, and in-place storages make deletion during a pass safe.
- It is faster at the per-object work scripts drive: 1.4 to 1.9 times on dispatch, 2.6 to 3.4 on adding a component, 1.4 to 2.8 on name lookups at the installed sizes. Its per-tick total at 6,000 entities is about 0.1 ms.
- It changes less from release to release, adds 116 KB rather than 400 KB, and its snapshots keep identifiers and order.

Against it: about 1.7 s more compile time per file that includes the registry, more heap than Flecs from 6,000 entities up, and passes over a 50,000-entity world 1.3 to 2.4 times slower.

What would change the answer:

- Profiles from T11 showing passes over large subsets dominating the tick. Flecs's tables are faster there. EnTT's groups, which store chosen components in the same order, were not measured and would come first.
- Numbers from Apple hardware, as opposed to the hosted runner, that reverse the per-object ratios. The M5 Air's, below, do not.
- A scheduler design that needs many workers queueing structural changes, which Flecs's stages provide.
- A need for engine-wide reflection, where Flecs's addons would do work the host would otherwise write.

## macOS ARM64, hosted runner

[Run 46520186500](https://github.com/OMouta/OpenEM4/actions/runs/46520186500) at `0cc8aac` built both libraries with Apple Clang 17.0.0 (clang-1700.0.13.5) on macos-15-arm64 and ran ctest's tier: 1,000 entities, 100 ticks, 3 repetitions. Every check passed for both libraries. The spawn-order hash is `eeaf4a09afe2473e` for both, the same as on Windows. Median nanoseconds:

| Operation | Flecs | EnTT |
|---|---:|---:|
| Spawn from the map, per entity | 266 | 98 |
| Handle lookup and change | 23.4 | 16.4 |
| Start a move | 166 | 56 |
| Spawn and delete, per pair | 578 | 345 |
| Name lookup | 262 | 168 |
| Pass over moving units, per tick | 326 | 258 |
| Timers, per tick | 729 | 698 |
| Script-callback pass, per tick | 974 | 839 |
| One tick without the ordered pass | 1,725 | 2,773 |
| Full pass in spawn order, per tick | 36,014 | 16,686 |

EnTT leads on every per-object operation, by 1.4 to 3.0 times, as on Windows. Flecs leads on the whole tick by 1.6 times. The runner is a shared virtual machine and three repetitions is a small sample, so these show the direction and not the size of the difference.

## macOS ARM64, M5 MacBook Air

At `185d83f` on 2 December 2026: a MacBook Air `Mac17,3` with an Apple M5 (10 cores, 16 GB) on macOS 26.7.3, Apple Clang 21.0.0 (clang-2100.4.1.1), the `native` preset's Release build. `openem4_ecs` ran six times, each with 200 ticks and 9 repetitions at the three sizes. Every check passed in every run. The callback-order and spawn-order hashes were the same in all six, and the spawn-order hashes are the Windows ones above.

The Air was on battery in Low Power Mode. At 1,000 and 6,000 entities the first run's medians were about half those of the other five; at 50,000 most stayed within 10%. The tables give the lowest and highest median of the six runs, and the range of the ratio taken run by run.

1,000 entities:

| Operation | Per | Flecs | EnTT | Flecs / EnTT |
|---|---|---:|---:|---:|
| spawn_map | entity, ns | 259 to 529 | 97 to 198 | 2.59 to 2.79 |
| dispatch | call, ns | 24 to 51 | 15 to 26 | 1.61 to 2.11 |
| start_move | call, ns | 139 to 260 | 53 to 75 | 2.48 to 4.30 |
| spawn_delete | pair, ns | 535 to 1,142 | 502 to 790 | 1.07 to 1.88 |
| tick_moving | tick, µs | 0.37 to 0.56 | 0.21 to 0.37 | 1.50 to 1.72 |
| tick_timers | tick, µs | 0.59 to 1.24 | 0.62 to 1.13 | 0.94 to 1.19 |
| tick_all | tick, µs | 1.29 to 2.63 | 2.81 to 5.09 | 0.46 to 0.54 |
| callbacks | tick, µs | 0.88 to 1.73 | 1.01 to 1.45 | 0.87 to 1.25 |
| name_lookup | call, ns | 223 to 429 | 152 to 273 | 1.47 to 1.69 |
| ordered_all | tick, µs | 27.8 to 60.8 | 13.0 to 23.5 | 2.13 to 2.68 |

6,000 entities:

| Operation | Per | Flecs | EnTT | Flecs / EnTT |
|---|---|---:|---:|---:|
| spawn_map | entity, ns | 187 to 472 | 76 to 187 | 2.45 to 2.89 |
| dispatch | call, ns | 21 to 52 | 11 to 27 | 1.92 to 2.05 |
| start_move | call, ns | 120 to 294 | 49 to 92 | 2.45 to 3.42 |
| spawn_delete | pair, ns | 664 to 1,512 | 674 to 1,316 | 0.98 to 1.17 |
| tick_moving | tick, µs | 0.91 to 2.01 | 0.93 to 2.12 | 0.92 to 0.98 |
| tick_timers | tick, µs | 3.67 to 9.10 | 3.46 to 8.59 | 1.04 to 1.15 |
| tick_all | tick, µs | 6.02 to 14.3 | 14.0 to 31.7 | 0.43 to 0.45 |
| callbacks | tick, µs | 1.85 to 4.47 | 2.68 to 6.09 | 0.69 to 0.81 |
| name_lookup | call, ns | 163 to 401 | 84 to 218 | 1.84 to 2.04 |
| ordered_all | tick, µs | 170 to 407 | 79 to 187 | 2.16 to 2.28 |

50,000 entities:

| Operation | Per | Flecs | EnTT | Flecs / EnTT |
|---|---|---:|---:|---:|
| spawn_map | entity, ns | 424 to 466 | 186 to 193 | 2.24 to 2.46 |
| dispatch | call, ns | 75 to 85 | 40 to 47 | 1.81 to 1.93 |
| start_move | call, ns | 434 to 484 | 116 to 137 | 3.49 to 3.78 |
| spawn_delete | pair, ns | 1,534 to 1,748 | 1,564 to 1,766 | 0.94 to 1.04 |
| tick_moving | tick, µs | 16.5 to 18.5 | 25.7 to 28.1 | 0.63 to 0.69 |
| tick_timers | tick, µs | 96 to 103 | 89 to 95 | 1.06 to 1.10 |
| tick_all | tick, µs | 121 to 129 | 277 to 286 | 0.43 to 0.45 |
| callbacks | tick, µs | 43.2 to 47.5 | 80.5 to 97.6 | 0.48 to 0.54 |
| name_lookup | call, ns | 644 to 741 | 323 to 379 | 1.93 to 2.04 |
| ordered_all | tick, µs | 4,038 to 4,207 | 2,677 to 2,738 | 1.50 to 1.54 |

Summed per tick at the workload's rates:

| Entities | Flecs without ordered pass | EnTT without ordered pass | Flecs with it | EnTT with it |
|---:|---:|---:|---:|---:|
| 1,000 | 7 to 14 µs | 8 to 13 µs | 35 to 75 µs | 21 to 36 µs |
| 6,000 | 31 to 75 µs | 31 to 72 µs | 201 to 481 µs | 110 to 259 µs |
| 50,000 | 0.84 to 0.93 ms | 0.77 to 0.85 ms | 4.9 to 5.1 ms | 3.5 to 3.6 ms |

EnTT leads spawning from the map, dispatch, starting a move and name lookup at every size, by 1.5 to 4.3 times, and the pass in spawn order by 1.5 to 2.7. Flecs leads `tick_all` by about 2 times at every size, where on Windows EnTT led it at 6,000, and it leads the moving and callback passes at 50,000 by 1.4 to 2.1. The two are level on a tick without the ordered pass at 1,000 and 6,000 entities. No per-object ratio reverses.

Memory, bytes per entity, from a fresh process per library and size. Component values alone take 116 bytes per entity here. Resident growth counts 16 KiB pages.

| Entities | Empty store, Flecs | Empty store, EnTT | Store, Flecs | Store, EnTT | After play per live entity, Flecs | After play, EnTT | Resident, Flecs | Resident, EnTT |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1,000 | 261,562 | 192 | 313 | 489 | 449 | 580 | 1,458 | 786 |
| 6,000 | 261,562 | 192 | 206 | 280 | 326 | 320 | 429 | 366 |
| 50,000 | 261,562 | 192 | 189 | 247 | 320 | 282 | 231 | 291 |

Compile time and size with Apple Clang and the benchmark's flags, as the median of 5 compiles in each of two sessions:

| | Flecs | EnTT |
|---|---|---|
| Library build | `flecs.c`: 7.5 to 7.7 s, once | none |
| Including the header in a small file, beyond `<string>` and `<vector>` (0.35 s) | 0.06 s | 0.22 to 0.23 s |
| The workload's store file | 2.4 s | 4.3 to 4.4 s |
| Executable size added to the driver alone (60,408 bytes) | 686,928 bytes | 168,704 bytes |

EnTT's cost per including file is 0.22 s here against 1.6 to 1.8 s with MSVC.

## Still open

- The M5 Air's times were taken on battery in Low Power Mode. A run on mains power would give its best times; the ratios held across six runs.
- The selection, to be confirmed by the project owner.
- Not measured: EnTT groups, either library's bulk creation, and ordering only the subset a pass visits.
- The `order_by` problem has not been reported upstream.
