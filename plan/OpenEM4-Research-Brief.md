# OpenEM4 — Research brief and investigation mandate

## 1. Assignment

Act as a senior game-engine architect, systems performance engineer, interoperability researcher and open-source project analyst. Research the feasibility of OpenEM4 and produce a detailed, evidence-based technical report that can guide its actual development. This document is the project brief, not a completed research report. Challenge its assumptions rather than merely endorsing them.

The project is currently in the planning stage. No implementation, benchmark results, official permission, source access, domain availability or third-party licensing clearance should be assumed. Research current information as of the date of your report. Do not contact third parties, download questionable source leaks, bypass access controls, or use confidential materials. Public research only unless separately authorized.

## 2. Project identity and background

- **Name:** OpenEM4 (working name, subject to trademark review).
- **Original game:** Emergency 4, also known as 911: First Responders, developed by Sixteen Tons Entertainment. Verify release history, editions, publishers, ownership and current rights holders.
- **Project initiator:** Tiago Mouta, independent software developer from Portugal (portfolio: https://mouta.me; GitHub: https://github.com/OMouta).
- **Proposed positioning:** A modern, open-source engine reimplementation for Emergency 4, focused on performance, compatibility and preservation.
- **Possible tagline:** The same game. A new engine.
- **Inspiration:** OpenMW, OpenRCT2 and OpenTTD. Investigate their technical and legal approaches without assuming their circumstances apply to EM4.
- **Repository:** `OMouta/OpenEM4`.
- **Possible domain:** `openem4.org` (unverified).

## 3. Vision and boundaries

Create an independently authored replacement engine capable of running the original game and its community content natively on modern hardware. Apple Silicon support is the initial motivation, but modern Windows users should benefit equally from better performance and reliability. This is not merely a macOS wrapper, a remake, remaster, sequel, or new game inspired by EM4.

### Core requirements

- Native Windows x86-64 and macOS ARM64; no Wine, Rosetta, VM or original Windows executable required for normal gameplay.
- 64-bit architecture, modern graphics APIs, efficient multicore processing, predictable frame pacing, efficient RAM and GPU memory usage, fast loading, and long-session stability.
- Preserve original gameplay, timing, missions, maps, assets, freeplay and community mod compatibility as far as feasible.
- Require a legitimate original game installation; distribute no original game assets, executables or proprietary source code.
- Independently authored open-source engine and tooling. Third-party dependencies must be properly licensed and compatible with the eventual project licence.
- Preserve original content without requiring users or mod authors to convert it manually; locally generated caches are acceptable if authorized and non-destructive.
- Keep modern enhancements optional when they alter original visuals or behaviour.
- Native editor, mod management and debugging tools are desirable long-term capabilities, not substitutes for core compatibility.
- Develop organically through nightly builds; publish a first stable release when compatibility and quality warrant it. Do not impose artificial MVP/v0/v2 release buckets or arbitrary deadlines. Dependency-ordered engineering work and measurable acceptance criteria are welcome.

### Proposed platform boundaries (research, not final requirements)

| Platform | Initial architecture | Candidate graphics API | Candidate OS baseline |
|---|---|---|---|
| Windows | x86-64 | Direct3D 12 | Windows 11 |
| macOS | ARM64 | Metal | macOS 15 or later |

Linux, Windows ARM64 and Intel macOS are not initial commitments; avoid needless architectural barriers to future ports. Investigate realistic OS/GPU requirements, including integrated GPUs and older but supported Apple Silicon. A development machine is an M5 MacBook Air with 16 GB unified memory; Windows desktop hardware is also available, specifications unknown. Fanless sustained performance and battery efficiency matter.

## 4. Original game research

Establish a verified baseline before designing the replacement. Earlier brainstorming suggested 32-bit x86, Win32, DirectX 9, Vision Engine 7.1 and a C++-like scripting system; these are hypotheses to verify, not authoritative facts. Identify exact versions by edition and distinguish engine from middleware and gameplay code.

Investigate:

- Original executable architecture, rendering APIs, engine version, platform dependencies, middleware, audio, physics, networking, animation and scripting implementation.
- Game installation directory layouts, edition differences (including Deluxe, retail and digital releases where applicable), localization, patches and DRM constraints. Do not recommend circumvention.
- Official tools, SDKs, manuals, editor and public modding documentation; community tools, converters and prior compatibility work.
- Original engine limitations: address-space constraints, main-thread bottlenecks, draw-call overhead, asset duplication, loading, stability, resolution and timing issues. Separate measured findings from community anecdotes.
- Existing source ports, engine reimplementations, patches, wrappers, abandoned projects and related repositories; assess whether useful code can legally be reused.
- Representative popular mods, what they change, why they stress the engine, and whether they rely on executable-specific hooks or undocumented behaviour. Investigate Los Angeles Mod and other representative large mods; do not assume all editions or mods are compatible.

## 5. File formats and content compatibility

Build a format inventory with extensions, purpose, binary/text encoding, versions, available documentation, existing parsers, uncertainty, legal provenance and estimated implementation difficulty. Candidate extensions `.v3o` (models), `.e4p` (prototypes), `.e4m` (maps) must be verified. Identify actual formats for terrain, textures, materials, skeletons, animations, lights, particles, audio, UI, paths, missions, localization, configuration, saves and packages.

Investigate compression/packing, byte order, offsets, coordinate systems, units, transforms, texture references, material semantics, animation timing, terrain layers, entity relationships, virtual objects, triggers, collisions and format variants. Explain how to safely handle malformed and untrusted mod files, path traversal, oversized allocations and parser fuzzing. Do not include proprietary samples in the public repository; propose synthetic fixtures and local tests against user-owned files.

Design a virtual filesystem that supports base game content, editions, mods, overrides, path normalization, case sensitivity, dependency resolution and predictable load order. Research how the original engine resolves these rather than inventing incompatible rules. Discuss a local asset cache with versioned keys, invalidation, bounded disk usage, atomic writes and portability. Never modify the original installation without explicit user action.

## 6. Scripting and gameplay compatibility (critical risk)

Determine the original scripting language, interpreter/compiler/runtime, grammar, type semantics, standard library, callbacks, object handles, APIs and execution ordering. Do not assume full ISO C++ compatibility. Investigate publicly documented interfaces including `GameObject`, `Actor`, `Vehicle`, `Person`, `Mission`, `Game`, `CommandScript` and `ActionList`; verify exact names and semantics.

Compare approaches: custom parser + interpreter/bytecode VM; transpilation; embedding an existing compatible runtime if one exists; native compilation where safe and feasible. Explain compatibility, security, portability, performance, debugging, licensing and maintenance tradeoffs. Investigate scripts containing extensions, undefined behaviour, global state, external native modules and executable hooks. Establish explicit support tiers rather than promising impossible universal compatibility.

Research the simulation systems required for parity:

- Vehicle and pedestrian movement, road and lane networks, intersections, routing, dynamic obstacles, traffic and collision avoidance.
- Entity lifecycle, selection, commands and action queues, personnel, equipment, vehicles, dispatch and unit capabilities.
- Fire and smoke propagation, water and extinguishing, injuries, rescue, medical treatment, police and other emergency systems.
- Mission triggers, events, objectives, scoring, failures, freeplay generation and deterministic random behaviour.
- Physics, animation, camera, UI, audio, save/load and localization.
- Multiplayer protocol and synchronization if feasible; investigate original network assumptions and service dependencies. Native multiplayer and original-client interoperability are separate questions; prioritize single-player parity unless research justifies otherwise.

Describe how to preserve script-visible behaviour, including timing and ordering, while modernizing internal storage and parallelism. Consider serial legacy-script execution with command buffers and deterministic commit phases before attempting parallel scripts. Evaluate security boundaries for untrusted mods, resource budgets, filesystem/network permissions and crash containment. Compare behavioural tests, black-box observation of a legitimate original game, trace comparison and golden scenarios. Discuss how nondeterminism and floating-point variation across x86-64/ARM64 affect tests and multiplayer.

## 7. Candidate engine architecture

Use a purpose-built simulation engine unless research establishes a stronger reason to adopt an existing engine. Evaluate C++23 against alternatives (including Rust or a more conservative C++ standard) in terms of portability, ecosystem, development cost and compatibility. Do not assume C++ is required merely because the original used it.

Suggested dependency direction:

```text
User-owned EM4 installation + mods
        |
Virtual filesystem / asset import / local cache
        |
EM4 formats, script API and behavioural compatibility
        |
Game rules / missions / freeplay / editor
        |
Shared engine: simulation, renderer, navigation, audio,
              jobs, resources, platform, diagnostics
        |
Windows x86-64 / Direct3D 12    macOS ARM64 / Metal
```

Define subsystem ownership, lifetimes, data flow, public interfaces, threading boundaries and dependency rules. Keep EM4-specific behaviour separate from generic infrastructure where practical; avoid building a generic engine for its own sake. Investigate fixed-step simulation, independent render cadence, interpolation, snapshots and deterministic scheduling without changing original timing. Decide when GPU compute is actually appropriate versus CPU execution, especially where GPU readbacks or synchronization negate benefits.

### Candidate technology stack (not selected dependencies)

| Area | Candidate | Research requirement |
|---|---|---|
| Core | C++23 | Compiler support, alternatives, portability |
| Build | CMake + Ninja | Presets, reproducible builds, packaging |
| Window/input | SDL3 | Native integration, input and displays |
| Rendering | SDL3 GPU | Metal/D3D12 capabilities, limitations, shader pipeline |
| Alternative rendering | bgfx, custom Metal/D3D12 abstraction, other viable libraries | Compare complexity, feature coverage, profiling and maintenance |
| Shaders | HLSL + SDL ShaderCross | Offline compilation, DXIL/MSL/SPIR-V, toolchain licences |
| Entity storage | Flecs or EnTT | Archetype vs sparse-set, workload-specific benchmarks; compare simple custom storage |
| Job system | Existing library or small custom scheduler | Dependencies, contention, determinism, work stealing, portability |
| Physics | Jolt Physics | Actual gameplay need, determinism, compatibility |
| Navigation | Recast & Detour + EM4-specific routing | Navmesh suitability vs lane graphs and custom routing |
| Audio | miniaudio | Formats, spatial audio, streaming, licence |
| UI/debug tools | Dear ImGui | Debug/editor tooling vs original in-game UI needs |
| Profiling | Tracy, PIX, Xcode Instruments/Metal tools | Platform support and overhead |
| Testing | Catch2 or equivalent | Unit, integration, fuzz, regression and performance tests |
| CI | GitHub Actions | Native runner availability, costs, artefacts and signing |

For each dependency, provide verified current maintenance, licence, platform support, version suitability, integration cost, risks and alternatives. Avoid importing a large dependency merely because it was suggested here. Identify which technologies should be validated by small experiments before commitment.

## 8. Performance engineering — core project differentiator

The goal is better throughput, latency and resource efficiency, **not maximizing utilization percentages**. Prefer measurable improvements at equivalent content, simulation fidelity and visual quality. A higher memory footprint may be acceptable if it yields justified performance gains, but memory budgets and regressions must be visible.

### CPU

Research a dependency-aware job system, batching, data-oriented layout, cache locality, SIMD (ARM NEON and x86 AVX2 or suitable portable alternatives with feature detection), spatial partitioning, asynchronous asset processing and pathfinding, event-driven updates and appropriate tick frequencies. Evaluate which AI, traffic, physics, fire, animation and rendering tasks can safely execute in parallel. Discuss race prevention, false sharing, contention, worker counts, performance/efficiency cores and avoiding excessive synchronization. Preserve observable order and timing; inactive-entity throttling must not silently alter gameplay.

### GPU

Compare GPU instancing, material batching, frustum/occlusion culling, indirect draws, GPU skinning, compute particles, asynchronous uploads, texture compression, lighting, shadows, LOD and shader compilation/caching. Prioritize actual EM4 bottlenecks and compare simple implementations against advanced ones. Emergency vehicle flashing lights, dense city maps, repeated props and fire/smoke are specific workloads. Preserve original light effects, transparency ordering and materials; optional modern shadows, anti-aliasing, reflections or AO must be independently configurable. Investigate CPU/GPU synchronization, render queues, frame pacing, native Retina/4K, HiDPI UI and refresh-rate support.

### RAM and GPU memory

Research ECS or alternative data-oriented storage, compact handles, pools and arenas where justified, shared meshes/textures/materials, deduplication, asset streaming and eviction, temporary buffers, memory-mapped IO and compressed caches. Measure allocator overhead and fragmentation; design for repeated mod loads and long freeplay sessions. Explain 32-bit versus 64-bit addressing without implying 64-bit automatically saves RAM. Compare discrete GPU VRAM with Apple unified memory, including resource storage modes, bandwidth, synchronization, memory pressure and avoiding needless copies. Windows integrated GPUs also need consideration.

### Power and thermal efficiency

Investigate frame limiting, idle behaviour, event waits, workload scaling, thermal throttling, sustained versus burst throughput, and battery impact. Use fanless Apple Silicon as a meaningful test case. Avoid keeping the GPU or CPU busy when there is no useful work.

## 9. Benchmark and validation programme

Propose a reproducible benchmark harness, baseline collection and performance budgets before claiming improvements. No measured results currently exist. Any numeric target must be labelled aspirational until validated.

| Scenario | What to measure |
|---|---|
| Vanilla missions/freeplay | Frame times, simulation cost, fidelity |
| Large community mods | Load time, RAM/VRAM, stability, frame pacing |
| Many vehicles and pedestrians | Simulation throughput, routing latency, CPU scaling |
| Large fires and dense flashing lights | GPU time, particles, lighting, CPU interaction |
| Cold and warm startup/mod loads | IO, cache effectiveness, time to playable state |
| Long sessions and repeated reloads | Leaks, fragmentation, crashes, memory pressure |
| Idle and frame-limited gameplay | Energy, CPU/GPU use, thermal behaviour |

Report median, p95/p99 frame times, 1% lows where meaningful, CPU main/worker time, GPU time, simulation ticks per second and missed ticks, peak/resident memory, GPU allocations, draw calls, asset load timing, power where measurable, and gameplay correctness. Distinguish process memory and GPU residency; avoid double-counting unified memory. Explain repeat counts, warm-up, hardware, OS, drivers, build flags, settings, game version, scenario and measurement tooling.

Compare original EM4 against OpenEM4 on identical Windows hardware when possible; on macOS, report native results separately and label any compatibility-wrapper baseline. Do not compare unlike workloads as proof of speedup. Suggested ambitions include stable 60 FPS at equivalent quality, optional high refresh rates (120/144+ where feasible), native Retina/4K, faster loading, larger simulations and multi-hour stability. Quantify targets only after baseline evidence; distinguish absolute frame budgets (e.g. 16.67 ms at 60 FPS) from measured values. Include regression gates and a plan for publishing benchmark data with nightly builds.

## 10. Permission, rights and confidential source access

The initiator intends to contact Sixteen Tons Entertainment for cooperation. No approval or source access is established. Verify current rights holders and who can authorize game, engine, middleware, trademark and asset-format work; a studio may not control every relevant right.

Desired requests, in order:

1. Written permission to develop and distribute an unofficial, independently authored, open-source replacement engine that requires user-owned game data.
2. Public or privately shareable technical documentation for formats, scripting and behaviour, with explicit publication/use permissions where needed.
3. If possible, original source access under an NDA **and a separate or integrated usage agreement** expressly permitting confidential inspection and development/publication of independently authored interoperability code.

Original source code must not be included in the project, public repository, Git history, releases, CI, issue trackers or external AI tools. Confidential materials must remain separate with access controls, retention/deletion rules and agreed provenance. An NDA alone does not grant permission to publish knowledge-derived implementations. Research clean-room alternatives, documentation-only arrangements, independent implementation, contributor policies and how source access might affect future public contributions. Do not assume that simply rewriting code avoids legal obligations. Assess third-party engine/middleware restrictions and whether source can be shared at all.

Research relevant Portuguese/EU and German law, software interoperability exceptions (including Directive 2009/24/EC and national implementations), contractual restrictions, copyright, trademark, distribution, reverse engineering and any US considerations for global hosting/distribution. Cite primary legal sources and clearly separate legal information from legal advice; flag issues for qualified counsel. Do not suggest circumventing DRM or distributing protected material. Verify official contacts rather than relying on earlier suggested addresses.

Evaluate three scenarios: (A) permission plus authorized source access, (B) permission/documentation only, (C) no response or no permission. Explain what work can proceed under each, what must stop pending review, clean-room options and risk mitigation. A denial of source access is not equivalent to permission to reimplement; distinguish them. Do not contact the studio on the user's behalf.

### Licensing and project governance

Compare GPL-3.0, MIT, Apache-2.0 and other justified options. Prior brainstorming leaned GPL-3.0 to keep distributed derivatives open; this is not a final selection. Assess dependencies, contributor rights, patent terms, distribution obligations, confidential-reference agreements and trademark policy. Recommend a provenance record, contribution guidelines, DCO/CLA if justified, dependency inventory/SBOM and a policy for original assets, screenshots, fixtures and community mod licences. Never represent the project as endorsed unless written authorization exists.

## 11. Repository, tooling and distribution

Proposed monorepo layout; revise if research supports a simpler or stronger organization:

```text
OpenEM4/
  .github/workflows/
  assets/shaders/           # independently authored resources only
  cmake/
  docs/
  src/
    core/ platform/ renderer/ simulation/ physics/
    navigation/ audio/ scripting/ networking/ resources/
    compatibility/ game/ editor/
    main.cpp
  tests/
  benchmarks/
  tools/
  CMakeLists.txt
  CMakePresets.json
  CONTRIBUTING.md
  LICENSE                  # after selection
  README.md
```

Investigate native `.app` packaging, signing/notarization, Windows distribution, dependency management, CI caching, reproducible builds, symbol files, crash reports (opt-in and privacy-conscious), release channels and update mechanisms. Design first-run game installation discovery/import, validation, version selection, mod profiles, settings, save directories and cache locations. Avoid redistributing original game data or automatically fetching it from unofficial sources. Assess accessibility, high-DPI input, keyboard/mouse behaviour and editor workflows. Discuss developer setup on both platforms and automated test limitations on headless CI.

## 12. Engineering investigation sequence

Provide a dependency-ordered plan rather than arbitrary release buckets. Candidate sequence:

- Rights/permission review and public documentation inventory; establish provenance boundaries.
- Cross-platform build, diagnostics, test harness and baseline profiling of original game.
- Validate renderer and asset-format assumptions with synthetic data and legally obtained local game files; render an original vehicle natively as an early experiment.
- Load maps, terrain, materials, prototypes and animations; establish resource/cache and filesystem semantics.
- Investigate scripting compatibility early in parallel, since it may be the largest feasibility risk; prove a representative script and its observable behaviour.
- Build world/entity simulation, selection, navigation, commands, traffic and events; establish repeatable behavioural comparisons.
- Expand mission/freeplay, gameplay, UI, audio, save/load and mod support; benchmark continuously.
- Develop editor, advanced mod tooling and multiplayer as justified by dependencies and feasibility.
- Harden distribution, stability, performance and compatibility before declaring a stable release.

For each workstream, identify prerequisites, outputs, acceptance tests, unknowns, effort ranges with assumptions, and go/no-go criteria. Include realistic solo-developer and community-assisted scenarios. Do not imply a fixed timeline or guaranteed parity; quantify uncertainty and maintenance burden.

## 13. Starting research sources (leads, not verified citations)

Verify accessibility, ownership, relevance, licence and freshness before relying on these leads. Earlier discussion included unverified technical claims and links; do not repeat them as established facts.

- Sixteen Tons Entertainment official website and corporate imprint; official Emergency product/support pages and game licence documents.
- Official or archived Emergency 4 manuals, editor documentation, SDKs and patch notes.
- EM4 community forums, modding wikis and repositories; investigate `https://github.com/em4resource/EM4-Modding-Encyclopedia`, `https://em4resource.com/`, `https://emergencyx.gitlab.io/modding/`, and `https://github.com/Simorss/OldGamesFixes/tree/main/Emergency4` as leads only; replace if invalid or irrelevant.
- OpenMW: https://openmw.org/ ; OpenRCT2: https://openrct2.io/ ; OpenTTD: https://www.openttd.org/ . Study official repositories, licences, architecture and project history.
- SDL3 documentation, SDL GPU and ShaderCross repositories; official Apple Metal and Microsoft Direct3D 12 documentation; upstream repositories for candidate libraries.
- EUR-Lex, Portuguese and German official legislation and relevant court decisions; original game licences and official rights-holder statements.

Search beyond these leads, including archived sources when appropriate. Prefer primary sources and source code with clear public provenance. Community observations are useful but must be attributed and not treated as definitive specifications. Do not use leaked source code, questionable downloads or private data.

## 14. Required research report structure

Produce a substantial standalone Markdown report, with diagrams (Mermaid or equivalent), tables and actionable recommendations. Include:

1. Executive summary, feasibility verdict, largest blockers, and recommended path.
2. Project definition, scope, platform support and non-goals.
3. Verified original game architecture and edition/rights-holder inventory.
4. Existing work and comparable projects, with reusable components and licence implications.
5. Format inventory and content compatibility strategy.
6. Scripting/runtime and simulation parity analysis, including highest-risk unknowns.
7. Architecture recommendation with subsystem boundaries, data flow, frame/tick pipeline, threading model and platform abstractions.
8. Technology decision matrix comparing alternatives, including evidence, tradeoffs, licences and confidence.
9. CPU/GPU/RAM/power optimization plan and reproducible benchmarking methodology.
10. Compatibility test matrix across editions, missions, freeplay, representative mods and platforms; distinguish tested from planned.
11. Permission, source access, clean-room, copyright/trademark, licensing and distribution assessment with scenario analysis.
12. Repository, CI, packaging, native UX, tooling and contributor workflow recommendations.
13. Dependency-ordered engineering plan, experiments, effort estimates and acceptance criteria.
14. Risk register (likelihood, impact, mitigation, owner/workstream, evidence, unresolved decisions).
15. Prioritized open questions for the original developers and for technical investigation.
16. Concrete next actions and decision log: what to decide now, what to defer, and what evidence would change the recommendation.
17. Bibliography with working URLs, source titles, publication/version dates where available, and access dates; appendices for deeper technical details.

### Research quality and acceptance criteria

- Cite material factual claims inline. Use primary sources where available; link to precise documentation sections or public repository paths/commits for technical claims.
- Label claims as verified, inferred, proposed or unknown. Distinguish original game facts, project requirements, architecture suggestions and actual benchmark measurements.
- Resolve contradictory sources explicitly; do not manufacture details, benchmarks, official permissions, file format layouts or working code.
- Provide quantitative estimates only with assumptions and uncertainty; if no experiment was performed, say so. A proposed benchmark is not a benchmark result.
- Assess tradeoffs rather than defaulting to every technology mentioned in this brief; recommend a coherent minimal dependency set where practical.
- Focus on preserving actual Emergency 4 behaviour while improving modern performance, not generic engine-development advice.
- Make the report useful to an independent developer starting implementation: concrete experiments, decision gates, architecture, test cases and prioritized next steps.
- If evidence is unavailable, document the search and state exactly what remains unknown and how it could be investigated lawfully.

## 15. Definition of success

OpenEM4 ultimately succeeds if a player with a legitimate EM4 installation can run the original game and representative community mods natively on modern Windows and Apple Silicon macOS, with demonstrably better performance, stability and resource efficiency at comparable fidelity, without redistributing proprietary game content. The open-source engine should be maintainable, legally defensible and useful to the existing community. The research report succeeds if it establishes whether and how that vision can realistically be pursued, including reasons to narrow or reconsider it.
