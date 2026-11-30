# OpenEM4 development tasks

Work from [the product specification](spec.md). The [research brief](OpenEM4-Research-Brief.md) defines the questions, the [technical report](OpenEM4-Technical-Research.md) covers public evidence, and the [local installation study](OpenEM4-Local-Installation-Study.md) records what was actually inspected. The order below follows dependencies. Section numbers refer to the spec.

**Start here:** use the existing Steam Deluxe evidence in T00. Use the T01 reference inventory for T02 native builds and T03 Windows baseline work. The first playable-content work is T04–T05. Start the script investigation in T06 alongside it. A working model viewer alone tells us little about whether a mission will run.

Check off an item when its stated outcome has evidence. For an original-game observation, record edition, executable hash, mod/profile, setup, action, expected and observed result, and repeatability. For an engine result, also record revision, platform and test command or replay. Keep proprietary inputs local. If a result varies, record the range and what remains unexplained.

## T00. Carry forward established evidence · Spec sections 1, 5, 6

- [x] Identify the local reference installation. English Steam Deluxe, app 757210, manifest build 2745187. The current x86 executable and backup differ. Historical local logs identify OpenGL and Vision PC-4, 7, 28, 0. See the local study for hashes and attribution limits.
- [x] Establish a real asset chain. The ITW prototype references a packed V3O with 1,183 D and 876 P records and a 256 × 256 DXT1 surface. A structural E4P reader consumed 200 sampled prototypes across base and LA Mod.
- [x] Establish a mod lookup case. Nine of fourteen top-level LA maps reference ground textures found only under Data. One references a texture present under both roots. The winning root in that case remains open.
- [x] Establish the first scripting questions. Local scripts use three queue insertion modes. All 24 base PSCRIPT inputs failed the strict inflation test that decoded the ITW mesh. Runtime selection between paired script representations remains open.

These checks establish historical observations. Native rendering, command execution, mission parity and performance are still unverified.

## T01. Identify reference editions and sources · Spec sections 1–5, 17

Evidence: [reference editions and source inventory](OpenEM4-Reference-Inventory.md).

- [x] Inventory the terms supplied with each available edition, public manuals, editor, mod documentation and candidate dependencies. For each source, record who published it, the permitted use and what may enter public tests. Track missing retail, 911 and localized references separately.
- [x] List candidate editions and identify which have a working reference installation.

## T02. Bring up both native builds · Spec sections 3, 7, 14–16

**Partial, Windows verified.** Local x64 Release build used MSVC 19.50.35727, Windows SDK 10.0.26100.0, CMake 4.3.0 and Ninja 1.13.2. SDL 3.4.20 (zlib) and Catch2 3.16.1 (Boost Software License 1.0) are pinned in CMake. The local offline compiler was SDL_shadercross (zlib) revision `1ff05bec573988a98ef9e0260b4da44f512b8367`. Catch2 passed. D3D12 readback confirmed the clear background and all four authored texture colors at 128×128 and 256×128. The hidden window resized to a 640×360 drawable. A dummy video driver produced a presentation diagnostic and exit code 1.

The [native workflow](../.github/workflows/native.yml) builds and tests on hosted Windows x64 and macOS ARM64 runners using authored content. [Run 46352425635](https://github.com/OMouta/OpenEM4/actions/runs/46352425635) at `f153902` passed on both: MSVC 19.52.37029 with Windows SDK 10.0.26100.0 on image windows-2025-vs2026 20261123.321.1, and AppleClang 17.0.0.17000013 on macos-15-arm64 20261123.0558.1 (Darwin 24.6.0) with deployment target 15.0. The log does not print the macOS SDK version. The Windows job generates the MSL that the macOS job builds with. The workflow has read-only repository permission and uses no secrets or game paths. Physical Metal readback and non-unit display-scale testing remain outstanding.

- [ ] Configure C++23 with CMake and Ninja on Windows x86-64/MSVC and macOS ARM64/Apple Clang. Record actual compiler, SDK and deployment target. Build a player executable and a Catch2 test executable from a clean checkout.
- [ ] Initialize SDL3 window/input and SDL3 GPU. Compile an authored HLSL shader offline with SDL ShaderCross. Draw the same synthetic textured triangle through D3D12 and Metal. Exercise resize, high DPI and startup on an unsupported device.
- [x] Run native builds and synthetic tests in GitHub Actions without a game installation. Record dependency revisions and notices as each library enters a build. Keep game paths, signing credentials and downloaded proprietary assets outside PR jobs.

## T03. Record original behaviour and baseline costs · Spec sections 3, 5, 9, 11–12

Requires a lawful working reference. Begin before optimizing the replacement.

Partial evidence: [Windows reference machine, scenario definitions and first mission capture](OpenEM4-Windows-Baseline.md). Mission 01 loaded and memory sampling succeeded. Three further runs recorded foreground frame intervals and two warm-cache mission loads. One run timed the same dispatch at game speeds 1 and 2. Run-to-run spread, a cold launch, exact two-speed outcomes and long-session stability remain open.

- [ ] Record actual Windows CPU, GPU, memory, OS, driver, executable hash, enabled tweaks, profile, game speed, display mode and physical resolution. Identify the M5 Air configuration and access to an older Apple Silicon machine and a Windows integrated GPU.
- [x] Define repeatable reference scenarios: dispatch and return, patient treatment and transport, interrupted movement, a spreading fire, a freeplay incident and a mod reload. Record start conditions, player actions, visible outcomes and timing precision. Use ordinary play or editor-authored cases.
- [ ] Measure original Windows frame intervals, time to playable state, process memory and long-session stability. Separate cold import, warm application cache and OS cache state. Repeat runs to estimate variance. Mark unavailable internal counters as missing.
- [ ] Capture a mission run at two game speeds or display rates. Establish which observations can be compared exactly, which require timing windows and which vary across original runs. Preserve a reference record another tester can repeat.

## T04. Resolve and read original content · Spec sections 4–6, 15

Requires T00 and T02 for implementation.

**Partial, Windows verified.** `src/content` reads binary E4P trees and static V3O models, packed or plain text. From a logical prototype path it loads the model named by `ModelName` and the header of each texture its surfaces name, all from one content root. Inflate comes from zlib 1.4 (zlib licence), revision `99623ef7097352da7993ba614161fd6a311e046e`. `ctest --preset native` passes on authored fixtures with MSVC 19.50. With `OPENEM4_GAME_DATA` set to the Steam Deluxe Data directory, the same test binary loads `mod:Prototypes/Vehicles/Ambulance/itw.e4p` and reproduces 1 surface, 1,183 vertices, 876 triangles and a 256×256 DXT1 texture. The macOS build has not run.

A one-off local run of both readers over the installed content:

| Root | E4P read | V3O decoded |
|---|---:|---:|
| Data | 4,293 of 4,295 | 3,689 of 3,866 |
| Los Angeles Mod v2.1 | 818 of 818 | 720 of 800 |
| Beaverhead County Modification V1.5 | 2,659 of 2,659 | 2,643 of 2,878 |
| Montana Mod 2.5 Public | 1,413 of 1,413 | 1,248 of 1,312 |
| LA - South Central | 2,619 of 2,619 | 2,250 of 2,492 |

- The two unread base prototypes, PersonPhysics and PersonChildPhysics, are UTF-16 XML text under the `.e4p` extension.
- Vertex animation is read and kept as stored: each `M` record names a frame and the `A` records under it list changed vertices. Whether those values replace or offset the base vertex is open. Mods often declare a frame count their frames do not match, so the count is not checked.
- 173 base models are skeletal and the decoder rejects them by name. Three more base models are cut short inside their animation data. One has stray bytes before its first header.
- 130 base packed models, and most of LA Mod's, end without the final deflate block and checksum. The decoder accepts a stream that inflates to exactly the declared size. All 3,866 base models share one 20-byte packed header layout.
- Most mod models are plain text, some without count headers. Mod variants still rejected: vertex records with 11 values, surface records with 17, animation records with other than 7 values, empty integer fields, a second binary container starting `c4 20 94 02`, and DDS images saved as `.v3o`.
- In the ITW model the BOX record equals the vertex bounds divided by 100 and rounded outward, so its positions are hundredths of a unit. Normals have length 256. Other field units are open.

Maps and terrain, same build. The readers take content roots in a caller-chosen order and use the first root that holds a file, except that `base:` names use only the last root. With `OPENEM4_LA_MOD` also set and the order mod then Data, LA freeplay resolves `lamod_freeplay.eft` in the mod, and lamod01, lamod02 and lamod08 resolve `campaign.eft` in Data.

- EFT: a 16-byte header with the tile columns and rows, a 16×16 lookup table, then the tiles in row order. Each tile is 512×512 DXT1 without mipmaps. In all 42 installed files the size matches exactly and the table centres the grid and repeats it. A low-resolution local render of m01 shows roads continuous across tiles.
- E4M: `EM3M`, version 259, then revision 291 in 23 installed maps and 292 in 34, which adds one byte. A 513×513 grid of 16-bit heights follows in every map, then the terrain's logical path in ASCII, two outlines of unknown purpose, the object count and a table of prototype paths. `default.e4m` is version 258 revision 261 and is not read.
- Placed objects follow the table, one record each with no length prefix. Every record starts the same way: type, ID, name, bounds, category, prototype path, position, a nine-value rotation, attached object IDs, an animation name and a list of command names. Data specific to the type follows, with its own version number: none for plain objects (type 2), houses (4) and open-house parts (8192), route names for vehicles (8), and two names and one of five behaviour blocks for persons (16). The reader returns the fields with a known meaning and skips the rest by its measured shape. It reads all 238,283 objects in the 57 supported maps. In mission 01 every object's prototype appears in the map's prototype table.
- Text in a map is length-prefixed and followed by a zero terminator that the length does not count, two bytes for UTF-16 and one for ASCII.
- When a mod and Data both hold a file, the original loaded the mod's. The existing EngineProbe file trace of 27 September 2026 covers a LA - South Central freeplay session, where both roots hold `freeplay.e4m` and `freeplay.eft`. For each, the game opened the mod's copy and read 20 bytes, did the same with Data's copy, then reopened the mod's copy and read it. It read nothing more from Data's. That trace is not tied to an executable hash, and LA Mod's own `dfreeplay.eft` case has not been observed. The two `dfreeplay.eft` files differ visibly, so one look at LA Mod's Deluxe freeplay would confirm it.
- The same trace shows the terrain being streamed: 5,740 reads of exactly one 131,072-byte tile each, from a file left open until exit.
- Map coordinates against the terrain: one texel covers 4 map units, +Y points up the image, and the origin is the centre of the 16×16 tile square that the EFT's lookup table describes. A search over scale, offset and all eight orientations, scored by plants landing on vegetation-coloured texels and vehicles and street furniture on grey ones, picked this mapping on m01, m15 and m03. It predicted the origin texel exactly on m15 (8×6 tiles) and within the 16-texel search step on m03 (11×8). An overlay of m01's objects shows plants tracing the grass plots, fences on plot borders, cars in parking bays and the church on the plaza. `EftLayout::tile_bounds` holds the rule.
- Height grid: sample (column, row) sits at x = -16384 + 64·column and y = 16384 - 64·row, so the grid covers the whole 16×16 tile square, and the ground there is at z = height / 16 - 2032. That formula gives exactly -782 for the value 20000 that fills mission 01's flat ground, which is the z of its ground-level objects. Fitting object z against the height under each object on d02, m14 and m07 gave correlations of 0.992, 0.963 and 0.999 for this layout, with slopes of 0.0625, 0.0572 and 0.0624. Other layouts scored 0.77 or less on d02 and m14. `E4mMap::ground_point` holds the rule.
- Still open for this item: the meaning of most object fields and every map section after the objects. A list of type 32 records follows them in mission 01.

Path resolution, same build. `trace_logical` returns each root's candidate for a logical name in search order, whether it exists, and the first that does. A miss names every candidate tried, and `openem4 --resolve <logical> --root <dir>...` prints the same list. The resolver accepts `mod:` and `base:`, either slash, and skips empty parts. It looks for a `base:` name in the last root only. It rejects other prefixes, unprefixed names, and `.`, `..` or `:` parts.

A one-off local inventory read the references stored in Data and the four mods. It covered E4P string attributes that name files, E4M terrain and prototype tables, V3O surface textures, and quoted strings and element text in XML, script and other text files. That gave 305,471 references plus 19,393 texture names.

- Prefixes: `mod:` 131,411, `base:` 1,804, `lang:` 31, none 172,225. All `lang:` names are in Data's Specs/metastrings.xml. Almost every unprefixed name is an E4P light or decal texture (`texture`, `coronatex`, `lightmap`, `polylightmap`, `smuttex`, `DirtSpotTexture`), which are always bare names. E4P attributes that name other files (`ModelName`, `Filename`, `Emitter`, `FileRef`, `Driver`, `Wreck`, `FullBurnedModelName`, `HalfBurnedModelName`) and E4M prototype tables always use `mod:`. Data's default.e4m and Montana's freeplay.e4m name their terrain `base:/maps/default/default.eft`. Montana's freeplay map now loads.
- No reference contains a backslash. 1,894 start with a slash after the prefix, including every E4P `Emitter` value. One doubled slash occurs, in an E4P's stored own path. 89 references, all in scripts and Data's Specs/protoprecache.xml, are relative paths with a directory and no prefix.
- 2,210 references differ in case from the file they name: 248 E4P, 3 E4M, 809 V3O textures, 655 script and 495 XML. Each mod holds 43 to 59 files and 18 to 20 directories that Data holds under different case, such as `Ui` and `UI`. The default filesystems of Windows and macOS ignore case, so these resolve and the resolver does no case folding of its own. They would fail on a case-sensitive volume.
- The table resolves each mod's `mod:` references mod first, then Data, leaving out E4P stored own paths. Of Data's own 37,241, 422 resolve nowhere.

| Mod | Mod only | Data only | Both | Neither |
|---|---:|---:|---:|---:|
| Los Angeles Mod v2.1 | 4,819 | 27,476 | 2,292 | 211 |
| Beaverhead County Modification V1.5 | 9,119 | 6,593 | 2,620 | 1,204 |
| Montana Mod 2.5 Public | 5,069 | 3,710 | 461 | 414 |
| LA - South Central | 7,584 | 7,135 | 2,452 | 1,209 |

- Language files: Data's metastrings.xml names 31 as `lang:<file>.xml`. Each mod's names 28 as `mod:Lang/en/<file>.xml`. Every root holds only `Lang/en`.
- 68 texture names in mod models, 12 to 31 per mod, are found only beside the model's path under Data. `load_prototype` does not look there.

The EngineProbe trace of 27 September 2026 covers one LA - South Central session of about 60 minutes. It records failed opens as NTSTATUS codes: 36,880 opens failed with 0xC0000034 (name not found), 10,263 with 0xC000003A (path not found) and 3 with 0xC0000033 (invalid name). The earlier search looked for Win32 errors 2 and 3, which is why it found no failed mod open. Apart from each mod's e4mod.info, nothing under Mods was opened until LA - South Central was mounted 190 seconds in. After that, grouping consecutive opens of one relative path shows:

- The mod's candidate came first in every lookup that tried both roots. 23,440 lookups failed in the mod and opened Data's copy, 2,661 failed in both, and 171,150 opened the mod's copy and never tried Data.
- 7,285 lookups opened the mod's copy, then Data's, then the mod's again. Data held the file in 1,085 of them. Each read 20 bytes from the mod's copy and, where Data held the file, 20 from Data's, then reopened the mod's copy to read it. Data's copy was never read further.
- `base:` names skipped the mod. Data's default.e4m terrain was opened only as `Data\maps\default\default.eft`. Three emitter textures named `base:Emitters/...` were read from Data although the mod holds them.
- A model texture was looked for beside the model in the mod, then in Data, then by bare name at the top of the mod and of Data, then in Data's basedata. 249 lookups went that far. Nothing under a mod's basedata was opened.
- Opens keep the case the game asked for. Every mod open names `mods\` for the `Mods` directory. Below the roots, 177,129 of 193,419 successful mod opens (910 distinct paths) and 10,196 of 63,378 Data opens (1,632 paths) differ in case from disk, for example `maps\default\default.eft` and `scripts\game\command\`.
- Only `Lang\en` was opened. The mod's 28 language files were each opened in the mod, in Data, then in the mod. Supervisor videos were opened as `Data\lang\en\Supervisor\<id>.mpg` with no mod candidate.
- Three opens of `Data\Models\Objects\mod:Models\Objects\...\Spineboard.*` failed as invalid names while the mod's candidate for the same file opened. The game appended a full `mod:` name to a fixed directory for the Data candidate.

The trace cannot show the requested slash direction or empty parts, since it records every path with single backslashes. It does not record which logical name an open served, or lookups answered without an open, such as from a directory listing. It says nothing about case-sensitive volumes, locale fallback, since only `en` is installed, or LA Mod v2.1, which was not running. It is not tied to an executable hash.

Probes of the original game with authored inputs still needed, each on a hashed executable:

- A distinguishable file in both a mod and Data, and LA Mod's dfreeplay.eft. Decides whether the mod always wins.
- A `base:` reference to a file the mod also holds. Decides whether `base:` always skips the mod.
- An authored E4P reference written with backslashes, mixed separators, a leading slash and a doubled slash. Decides which forms resolve.
- An unprefixed relative path in an E4P and in an E4M table. Decides whether such names resolve and from which directory.
- A mod reference present in neither root. Decides what the original loads or reports on a miss.
- A mod file that differs from Data's only in case, in a case-sensitive directory. Decides whether the engine matches case itself or relies on the filesystem.
- A second language directory, and a mod without one of its `Lang/en` files. Decides language selection and fallback for `lang:` and `mod:Lang/...` names.

- [ ] Mount a selected base installation and one mod read-only. Trace logical name, candidate roots and selected file. Probe explicit prefixes, relative references, missing overrides, slash direction, case collisions and locale fallback using distinguishable, user-authored inputs. Record original behaviour before fixing search order.
- [x] Implement bounded E4P tree reading and V3O model decoding. From a supplied logical prototype path, resolve mesh and material references. Reproduce the ITW counts in T00 and pass an independently authored fixture with different filenames and geometry.
- [ ] Read E4M scene references and EFT terrain. Load LA freeplay's differently named texture and the base campaign texture referenced by LA missions. Determine the original winner for dfreeplay.eft. Test terrain orientation and height with an asymmetric map.
- [ ] Inventory variants across available editions/mods. Record signatures, sizes, coordinate units, axis order, field meaning and unsupported cases separately. Compare editor outputs after changing one property at a time. Distinguish morph animation, skeletons, named children, collisions, lights and particle definitions.
- [ ] Validate archive paths, links, input sizes, recursion and decompression bounds. Exercise truncated assets, missing dependencies and collisions. A failed import must identify the logical file and leave source content and previous valid cache entries intact.

## T05. Render a vehicle, then a map · Spec sections 3, 6–7, 10

Requires the corresponding readers in T04 and both T02 backends.

**Partial, Windows D3D12 only.** `openem4 --prototype <logical> --root <Data>` draws a prototype with its children, and `openem4 --map <logical> --root <mod> --root <Data>` draws a map's terrain and objects. `--capture <file.png>` writes one offscreen frame. Nothing here has been compared with an original editor or game view yet, and nothing has run on Metal.

The ITW ambulance draws with its chassis, four wheels and two doors, the DXT1 texture and its mip levels uploaded as BC1. In captures from three angles the lettering reads the right way round on both sides and the roof, the wheels sit in the arches, and both doors close flush with the body stripes continuous across them. What those captures settle for this model:

- Model space is right-handed with Z up and the vehicle's front toward +X. Triangles wind counter-clockwise seen from outside, and back-face culling with that rule leaves no holes.
- Texture coordinates are the stored values divided by 1024, with no vertical flip.
- A child's nine Rotation values are the rows of a matrix applied to column vectors, followed by the Pos translation. Door meshes hang along -Y from a hinge at their origin, and wheel meshes are centred on their axle. An authored fixture in the test suite keeps this placement.
- The polygon field after four zero fields is the one-based surface index. It spans exactly 1 to the surface count in all 552 multi-surface static base models.
- The doors' animation frames carry no vertex changes in `itw_door01`. Door motion is not implemented.

Mission 01 draws as its opening scene: the crane collapsed across the scaffolded church, with houses on their plots, walls on plot borders, lanterns along pavements and cars in parking bays. 905 of its 982 objects are placed. The rest are 37 skeletal prototypes, mostly persons, and two whose model name is a particle effect. LA Mod's freeplay draws with the mod searched before Data, and the lettering painted on its ground reads correctly. What the map captures settle:

- A map object's position and nine rotation values place its prototype the same way a child's do.
- Terrain tiles and the height grid sit where T04 records. Each tile is a mesh with a vertex at every height sample it covers.
- Textures missing beside a model are in `Data/basedata`. The loader looks beside the model, then in each root's `basedata`.
- Attached children named without a path, such as `funnelsmoke04`, are particle effects. A child that fails to load is reported and left out, and its parent still draws.

The viewer's shading is one fixed light for legibility, and it cuts out texels under half alpha so foliage has holes. It does not reproduce the original's lighting, materials or blending. Each object is drawn with its own draw calls and terrain tiles have no mip levels.

- [ ] Render the ITW vehicle from its prototype on both platforms. Compare chassis orientation, material, door pivots and wheel placement with an original editor view. Preserve the observed transforms in an authored regression fixture.
- [ ] Render a map with terrain, props, animation and named attachments. Compare the same camera view on both backends. Check alpha ordering with glass, smoke and flashing lights at multiple times.
- [ ] Implement resource sharing and bounded uploads. Keep GPU resources alive until submitted frames finish. Exercise a profile switch during loading and verify cancellation and retirement of the old world's resources.

## T06. Characterize and implement EM4 scripting · Spec sections 5, 7–9, 15

Research can start from T00. Use the T02 harness for execution; full map rendering is unnecessary.

- [ ] Inventory syntax and host calls by edition, mod and script role. Distinguish text occurrence, loaded script and executed branch. Determine when the original selects SCRIPT versus PSCRIPT using permitted observations. Record any unsupported family and the affected missions.
- [ ] Probe handles, null/deleted targets, global initialization, type conversions, timers, callback order, immediate read-after-write and state after reload. Use small independent scripts where reference behaviour is ambiguous.
- [ ] Implement the custom runtime with source locations, stable handles, bounded execution and scoped host calls. Report unsupported constructs or APIs explicitly. Confirm that an invalid script can neither escape its permitted filesystem access nor silently complete a gameplay action.
- [ ] Run a representative command and a mission timer in the headless harness. Compare replacement, append and insertion of actions, including a move interrupted before arrival. Record the first divergent callback or state transition.
- [ ] Repeat with an LA override sharing its relative path with a base script. Verify which command executes and its visible result. Keep a coverage list of scripts and host calls required by each supported scenario.

## T07. Build the simulation runtime · Spec sections 7–9, 11, 14

Requires behavioural observations from T03/T06. Use synthetic scenes until the corresponding original content loads.

- [ ] Compare Flecs and EnTT on spawn/delete, dispatch, component queries and handle stability across both architectures. Record timing, memory and maintenance implications; select one and retain the workload for regressions.
- [ ] Implement world lifetime, stable entity IDs, simulation time, pause/game speed, due events, command ordering and deterministic state capture. Set tick behaviour from observed timing. Ensure rendering frequency cannot advance mission time.
- [ ] Add the custom bounded job scheduler for independent work. Keep a serial comparison mode. Discard stale route/import results after world or topology changes. Compare 1-worker and multi-worker traces at different presentation rates.
- [ ] Exercise concurrent targeting, deletion during callbacks, pending actions and profile unload. Verify discrete outcomes exactly and calibrate floating-point tolerances against meaningful effects such as reaching a trigger.

## T08. Reproduce movement and emergency systems · Spec sections 5, 8–9

Requires T04, T06 and T07. Compare individual systems before diagnosing whole-mission failures.

- [ ] Load authored civilian paths, emergency streets, spawns, virtual objects and access rules. Verify one-way endpoint deletion, looping, blocked streets, intersections, station aprons and class-specific access. Combine Recast & Detour walkable navigation with EM4 road routing.
- [ ] Integrate Jolt where physical interaction affects supported scenarios. Compare obstacle contact, vehicle stopping position, moving attachments and collision-trigger timing to the reference.
- [ ] Implement selection, dispatch, personnel roles, equipment, vehicle entry/exit and occupancy. Complete a rescue, a medical handoff and a police arrest/transport. Record state and costs before and after cancellation.
- [ ] Implement fire material parameters, heat transfer, cooling, damage and extinguishing. Compare intermittent heating and continuous exposure, with and without water. Check ignition order, outcome and timing independently of smoke rendering.

## T09. Deliver playable missions and freeplay · Spec sections 4–5, 8–10

Requires T05–T08.

- [ ] Connect mission triggers, objectives, budgets, timers, scoring, success/failure and transitions. Complete a reference mission and deliberately fail it. Compare event order and final score.
- [ ] Implement freeplay generation, incident resolution and progression. Compare repeated runs when original RNG seeds are unavailable. Check simultaneous incidents and offscreen actors over a long session.
- [ ] Implement the player HUD, camera, picking, keyboard/mouse commands, locale text, fonts and cutscenes. Match selection and input after a resize, fullscreen change or switch between monitors of different scale.
- [ ] Integrate miniaudio for speech, sirens, effects and streamed music. Verify loop lifetime, attenuation, device changes and localized speech against game events.
- [ ] Save and restore a world mid-action with script globals, RNG state, occupants, timers and queues. Compare resumed and uninterrupted outcomes. Write native saves atomically outside the install. Track legacy save import separately until its format and behaviour are known.

## T10. Support installation, profiles and representative mods · Spec sections 3–6, 13, 15

- [ ] Implement first-run discovery and manual selection, edition/language validation, profile switching and per-user settings, logs, caches and saves. Try a missing file, unsupported edition, read-only folder and a lawful data tree transferred to macOS.
- [ ] Key generated assets by source/dependency digests, importer version, options and target representation. Verify invalidation on mod override, bounded eviction and recovery from interrupted or concurrent writes.
- [ ] Support required mod packages and extracted trees within the resolver's safety rules. Distinguish installers from runtime hooks. Reject unsupported native dependencies with an actionable diagnostic.
- [ ] Expand the compatibility matrix across claimed editions, locales, campaign missions, Deluxe bonus missions and freeplay on both platforms. Exercise LA station dispatch, interrupted orders and patient transport. Use Beaverhead for a larger local content set. Record exactly which version and scenario passed.

## T11. Measure and improve sustained performance · Spec sections 3, 7, 10–12, 14

Instrumentation begins with T02. Speedup comparisons require the matched T03 and T09 scenarios.

- [ ] Capture CPU and worker timings with Tracy, GPU passes with PIX and Xcode Metal tools, and gameplay correctness from replay. Report median/p95/p99 frame time, tick debt, routing latency, draws, load time and memory. Measure profiling overhead.
- [ ] Follow measured bottlenecks. Compare spatial indexing, batching, SIMD or asynchronous queries against serial behaviour. Compare instancing, culling, upload scheduling and shader caching at identical resolution, scene composition and blend order.
- [ ] Measure resident assets, transient allocations, GPU budgets, cache growth and reload cycles. Separate discrete VRAM from system memory and avoid double-counting unified memory. Repeat until the world returns to a consistent idle state after each unload.
- [ ] Measure cold/warm runs, uncapped and capped presentation, idle power and sustained sessions on the fanless Air. Compare burst versus warmed-up results. Publish raw measurements and variability, including regressions; derive thresholds from repeatable hardware results.

## T12. Complete tools and settle optional compatibility claims · Spec sections 5, 9, 13–14

- [ ] Build Dear ImGui inspectors for entities, resource resolution, scripts, actions and navigation. Ensure the inspector reads consistent world state and can identify which profile supplied a selected asset.
- [ ] Build native authoring tools against the same readers, simulation and renderer. Edit a user-owned map or prototype in a separate workspace, reopen it and compare semantics. Claim original-editor round-trip support only for formats and fields preserved on export.
- [ ] For desired native multiplayer, characterize discovery, ordering and sync with consenting peers. If included in the supported product, exercise a complete co-op session across Windows and macOS with content-version mismatch, disconnect and divergent state handling.
- [ ] Decide legacy save interchange and original-client multiplayer independently. Record evidence, applicable rights, support status and limitations for each. An untested or deferred capability stays visible in the compatibility matrix.

## T13. Qualify distribution and close the research · Spec sections 1–5, 12–17

- [ ] Confirm the project name, licence and contributor provenance. Inventory shipped components, notices and corresponding-source obligations. Inspect final packages for game data, personal paths, secrets and restricted fixtures.
- [ ] Build native Windows packages and macOS app bundles through CI. Verify signing/notarization as applicable, clean installation, update, rollback and uninstall with user saves intact. Check optional crash reporting and consent. Keep symbols matched to build IDs.
- [ ] Prepare native nightly builds with revision, supported scope and known limitations. Verify physical GPU, input, long-session behaviour and performance on the declared minimum configurations. Record hardware still unqualified.
- [ ] Reconcile every claim in the spec and research brief with evidence. For each outstanding question, record the source or experiment, observed result, affected edition, confidence and consequence. A failed hypothesis is a valid research outcome. An unsupported required behaviour remains open implementation work.
- [ ] Complete release review against the declared platform, edition, mission, freeplay and mod matrix. Publish reproducible benchmark results, troubleshooting and precise exclusions with the release. Expand support only when the corresponding evidence exists.

**Research completion:** each material question has a cited or repeatable answer, or a documented limit explaining which claim cannot be made. **Product completion:** each required behaviour in the declared scope runs on both native targets, with compatibility results, performance measurements and distributable packages to support that claim.
