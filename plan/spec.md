# OpenEM4 — Project Specification

**Status:** Planning  
**Platforms:** Windows x86-64 and macOS ARM64  
**Project type:** Independent open-source game engine reimplementation

This specification describes the finished OpenEM4 player, its compatibility contract and its engine architecture. MUST denotes a requirement, SHOULD a preference and MAY an optional capability.

Supporting documents: [research brief](OpenEM4-Research-Brief.md), [technical research](OpenEM4-Technical-Research.md) and [local installation findings](OpenEM4-Local-Installation-Study.md).

## 1. Overview

OpenEM4 is a modern, open-source engine reimplementation of Emergency 4 (also known as 911: First Responders). Its purpose is to run the original game and community mods natively on modern systems while substantially improving performance, stability, resource efficiency and maintainability.

OpenEM4 replaces the original runtime rather than wrapping its Windows executable. Users supply their own legitimate installation of Emergency 4. The project distributes independently authored engine code and appropriately licensed dependencies and resources, never proprietary game files or original source code.

The project is inspired by the preservation and compatibility philosophy of OpenMW and OpenRCT2. It is not a remake, remaster, sequel or generic commercial game engine.

## 2. Goals and non-goals

### Goals

- Native execution on modern Windows and Apple Silicon Macs, without Wine, Rosetta, virtual machines or the original executable during gameplay.
- Preserve original gameplay, missions, freeplay, assets, scripting and community mods as closely as practical.
- Deliver substantially better performance at comparable simulation fidelity and visual quality, established through reproducible benchmarks.
- Exploit modern multicore CPUs, graphics APIs and 64-bit memory addressing while minimizing unnecessary work, copies and allocations.
- Improve load times, frame pacing, long-session stability and support for larger simulations and mods.
- Provide a sustainable, documented foundation for mod developers and contributors.
- Preserve user data, original installations and mod content.

### Non-goals

- Distributing the original game for free or bypassing ownership checks or DRM.
- Reusing confidential proprietary source in public code or distributed builds.
- Recreating the entire original engine as a general-purpose engine for unrelated games.
- Requiring mod authors to rewrite existing content simply to use the replacement runtime.
- Mandatory visual redesigns or gameplay changes.
- Initial support for legacy Windows, Intel Macs, mobile, consoles or Linux. Future ports are not prohibited.
- Guaranteed compatibility with every existing mod, especially native executable patches or external binary extensions.

## 3. Platform and hardware support

| Platform | Required architecture | Intended graphics API | Proposed OS baseline |
|---|---|---|---|
| Windows | x86-64 | Direct3D 12 | Windows 11 |
| macOS | ARM64 | Metal | macOS 15 or newer |

The architectures are the initial targets. OS baselines and minimum GPU feature sets remain provisional until dependency and hardware testing is completed. Windows ARM64, Intel macOS and Linux are not initial commitments.

- Both target platforms MUST receive native builds and compatibility testing.
- Common game logic MUST be platform-independent; operating system and GPU differences belong behind appropriate interfaces.
- GPU capabilities MUST be detected at runtime; unsupported hardware MUST receive actionable diagnostics.
- Integrated GPUs and Apple unified memory MUST be considered, not only high-end discrete GPUs.
- Support native display resolutions, HiDPI/Retina, windowed and fullscreen modes, configurable refresh/frame limits and sensible input scaling.
- Fanless Apple Silicon machines MUST be included in sustained-performance testing. The development reference machine is an M5 MacBook Air with 16 GB unified memory; this is not a minimum system requirement.

## 4. Product experience

### Installation and first launch

The engine MUST discover or allow manual selection of a user-owned game installation, validate required content and report missing or unsupported files. Supported game editions and versions MUST be recorded in a compatibility matrix. No original content may be fetched from unofficial sources or silently modified.

First launch SHOULD present a straightforward native experience with installation selection, game/mod selection and graphics/input configuration. User settings, logs, saves and generated caches SHOULD use platform-appropriate writable locations separate from the original installation.

### Gameplay

The target experience includes original menus and interface behavior, campaign missions, freeplay, camera controls, dispatch, entity selection, commands, personnel, equipment and emergency response systems. Players SHOULD be able to switch between supported base-game and mod profiles without manual content conversion.

Modern improvements that change presentation or behavior MUST be separately configurable and clearly identified. Compatibility-oriented defaults SHOULD preserve the original experience.

### Failure handling

Missing assets, unsupported scripts, invalid mods and incompatible game editions MUST produce useful diagnostics rather than unexplained crashes. Recoverable errors SHOULD be isolated. Corrupt saves or caches MUST NOT overwrite valid originals automatically.

## 5. Original-game compatibility contract

For each supported edition, the original game defines the observable behaviour of scripts, simulation and presentation. Compatibility claims identify the edition, language, mod version, platform and gameplay mode they cover.

Compatibility MUST cover file parsing, asset resolution, scene construction, script-visible APIs, entity behavior, event ordering, mission objectives and original timing where relevant. Quirks relied upon by supported content SHOULD be reproduced or explicitly documented.

Compatibility status MUST distinguish:

- **Uninvestigated:** behavior or format has not been characterized.
- **Unsupported:** known functionality not yet available.
- **Partial:** content loads or runs with known limitations.
- **Verified:** defined representative tests pass on the stated edition, mod and platform.

Native plugins, executable hooks and binary patches are separate compatibility problems. Never silently report them as supported merely because a mod loads. Original-client multiplayer and save-game binary interoperability are separate goals requiring investigation.

## 6. Content and resource management

### Virtual filesystem

Provide an abstraction over original installations, edition-specific content, mods and generated resources. It MUST reproduce verified original path resolution and override precedence, including case handling, relative references and dependency behavior. It MUST prevent accidental writes into source content and reject unsafe paths escaping permitted roots.

### Format support

The engine reads V3O models, E4P prototypes, E4M maps, EFT terrain textures and DDS surfaces from the selected content profile. Maps resolve the terrain path stored in their data, including references to differently named textures and base-installation assets. The loader distinguishes packed payload formats even when their headers share a signature. Supported gameplay also requires materials, animations, lights, particles, audio, localization, UI, roads, scripts, settings, saves and mod packages.

Readers MUST validate offsets, lengths, references, recursion and allocation sizes. Unknown versions MUST be diagnosed. Parsers SHOULD be tested against synthetic fixtures and authorized local game files, with fuzz testing for binary formats. Proprietary fixtures MUST NOT be committed or published.

### Asset pipeline

Assets SHOULD be decoded into efficient runtime representations and shared across instances. The pipeline SHOULD support asynchronous reads, decoding, dependency discovery, upload scheduling and bounded memory use. Temporary and resident resources MUST have explicit ownership and lifetime rules.

A locally generated cache MAY store optimized representations. Cache keys MUST include source identity, relevant settings and format/engine version; writes SHOULD be atomic, stale entries invalidated and storage bounded. Caches MUST be disposable and regenerable without touching original files. Redistribution of derived proprietary content is not part of the project.

## 7. Engine architecture

Use a purpose-built engine focused on Emergency 4 workloads. Prefer clear subsystem interfaces, explicit data ownership and small abstractions justified by actual requirements. Keep game-specific rules separate from reusable infrastructure where useful, without overengineering a generic engine.

Logical layers (not a repository layout):

```mermaid
flowchart TD
    A[User-owned game and mods] --> B[Virtual filesystem and resource pipeline]
    B --> C[EM4 format and scripting compatibility]
    C --> D[Game rules, missions and freeplay]
    D --> E[Simulation and entity systems]
    B --> F[Renderer and audio]
    E --> F
    E --> G[Jobs, navigation and physics]
    F --> H[Platform and graphics abstraction]
    G --> H
    H --> I[Windows x86-64]
    H --> J[macOS ARM64]
```

### Core runtime

The core MUST provide lifecycle management, configuration, diagnostics, clocks, stable entity/resource handles, error reporting and platform services. Subsystems MUST have defined initialization and shutdown dependencies. Repeated loading and unloading of games and mods MUST release resources correctly.

### Simulation and frame pipeline

Prefer fixed-step simulation with independent render cadence and interpolation where consistent with original timing. Simulation timing and script ordering MUST match the supported gameplay.

A conceptual frame/tick pipeline:

1. Collect input and external events.
2. Advance due simulation ticks with explicit dependencies.
3. Evaluate legacy scripts and commands at compatible execution points.
4. Execute safe parallel simulation jobs; commit state changes in a defined order.
5. Publish a consistent world snapshot or equivalent synchronized representation.
6. Prepare visibility, animation, lighting and draw data.
7. Submit rendering and present; process audio and background IO independently where safe.

Rendering frequency MUST NOT change mission timers, vehicle speeds or script-visible simulation behavior. Any asynchronous work MUST have defined completion and cancellation semantics. Prevent excessive tick catch-up without silently changing gameplay; preserve simulation events under load.

### Entity model

Flecs or EnTT stores simulation entities and components. Scripts see stable handles and consistent iteration order across storage changes. Deleting an entity invalidates its handle, including when a later entity reuses the slot.

### Concurrency

Use a custom bounded, dependency-aware scheduler. Tag asynchronous results with their world generation and discard results that arrive after a profile switch. Parallelize independent work, avoid global locks and excessive synchronization, and keep state mutation boundaries explicit. Execute legacy scripts serially where ordering or shared state requires it. Parallelize supporting work only when behavior remains compatible. Provide a serial/debug execution mode for diagnosing races and regression failures.

## 8. Scripting runtime

The custom runtime supports the C++-like dialect used by EM4 missions and command scripts.

Supported scripts retain their preprocessing, types, expressions, control flow, object lifetimes, callbacks and global state. The host exposes the EM4 game, actor, vehicle, person, mission and command interfaces used by supported content.

Scripts observe compatible callback order, action insertion and replacement, timer expiry and read-after-write behaviour. The runtime operates within native macOS signing constraints and the mod permission boundary.

- Provide script diagnostics with file and location information when possible.
- Preserve observable side effects, timing, return values and command ordering.
- Enforce valid handles and reasonable execution/resource limits without unnecessarily breaking legitimate mods.
- Avoid granting arbitrary native process, filesystem or network access by default; any such capability requires an explicit policy.
- Include representative script tests and differential behavior tests against the original game where lawful.
- Unsupported APIs MUST be explicit; silent no-op implementations are not acceptable when they change gameplay.

## 9. Simulation and gameplay systems

| System | Required behavior |
|---|---|
| World | Map terrain, objects, entity spawning, triggers, virtual objects, spatial queries, environment and lifecycle |
| Vehicles | Road routing, movement, lane behavior, parking, intersections, collisions, dispatch and equipment |
| Pedestrians | Navigation, obstacles, movement states, interaction and emergency response |
| Personnel | Selection, orders, action queues, equipment, vehicle entry/exit and role-specific abilities |
| Fire and rescue | Fire propagation, smoke, extinguishing, water, damage, rescue and hazards |
| Medical | Injury states, treatment, transport and relevant mission outcomes |
| Police | Original police commands, interactions and mission behavior |
| Missions | Initialization, triggers, objectives, timers, success/failure, scoring and transitions |
| Freeplay | Event generation, progression, dispatch and long-running simulation |
| Physics | Collision, spatial interactions and game-specific physical behavior |
| Animation | Skeletons, transitions, timing, attachments and gameplay-relevant events |
| Camera and UI | Original controls, selection, commands, feedback and localization |
| Audio | Music, effects, sirens, spatial playback, streaming and volume controls |
| Save/load | Versioned native saves, correct state restoration with separately documented support for original saves |

Navigation MUST account for both pedestrian movement and road/lane semantics. Preserve authored civilian paths, endpoint modes, emergency-vehicle streets and virtual-object access restrictions. Use Recast & Detour for walkable navigation where appropriate and implement EM4 road routing separately. Use Jolt Physics for required collision and rigid-body interactions. Validate script-visible contact timing and stopping positions against the original.

Native multiplayer is a desired capability. Support for original clients or historical matchmaking services requires a separate compatibility claim.

## 10. Rendering and GPU efficiency

The renderer MUST support Metal and Direct3D 12 through SDL3 GPU. Author shaders in HLSL and compile them offline with SDL ShaderCross. Validate the same vertex layout, material bindings, texture orientation and transparency on both backends. Inspect GPU work with PIX on Windows and Xcode Metal tools on macOS.

Original geometry, material behavior, transparency ordering, terrain, lighting, shadows, animations, particles and emergency vehicle light patterns MUST be reproduced for supported content.

Optimization candidates include:

- Instancing repeated props, vegetation and compatible entities; material and draw batching.
- Spatial visibility queries, frustum culling and measured use of occlusion culling.
- Efficient buffer layouts, texture compression and shared immutable resources.
- Asynchronous uploads, staging buffers and bounded frames in flight.
- GPU skinning, compute particles, indirect drawing and GPU-driven work where justified by profiling.
- Efficient flashing-light and dynamic-light processing while preserving original effects.
- Shader and pipeline caching to reduce runtime stalls.
- Configurable shadows, anti-aliasing, LOD and optional modern effects, with compatibility-sensitive defaults.

GPU compute MUST NOT be used merely to increase GPU utilization. Account for synchronization, transfer costs, bandwidth, GPU occupancy and readback latency. Prefer simple implementations until measurements justify complexity. CPU/GPU resources MUST have defined lifetime and synchronization rules.

## 11. CPU and memory efficiency

### CPU

- Use cache-friendly data layouts and batch processing for hot systems.
- Parallelize eligible navigation, AI, animation, asset processing, visibility and simulation jobs.
- Use spatial indices and event-driven updates to avoid unnecessary global scans.
- Apply SIMD with portable fallback and feature detection where benchmarking demonstrates benefit.
- Avoid false sharing, oversubscription, unnecessary allocations and lock contention.
- Throttle inactive work only when equivalent observable behavior can be established.
- Keep idle and frame-limited execution efficient; do not busy-wait unnecessarily.

### RAM and GPU memory

A 64-bit runtime removes the fixed 32-bit address-space limitation but does not inherently reduce memory usage. Set measured budgets for resident assets, simulation state, temporary buffers and caches. Share meshes, textures and materials across compatible instances. Use pools, arenas and compact handles where justified; use streaming and eviction to handle large mods.

On discrete GPUs, account for separate system memory, VRAM budgets and upload costs. On Apple Silicon and integrated GPUs, account for shared memory pressure, storage modes and bandwidth. Avoid double-counting unified memory in metrics or assuming that shared physical memory removes the need for synchronization.

Support repeated mod loads and long sessions without unbounded memory growth. Handle allocation failures and resource pressure predictably. Power and thermal efficiency are performance requirements: sustained throughput matters more than short bursts.

## 12. Performance validation

Performance claims MUST be supported by reproducible measurements. No baseline or speedup has yet been established. Compare original EM4 and OpenEM4 on identical Windows hardware where feasible, using equivalent content, simulation fidelity, resolution and visual settings. Native macOS measurements are separate; wrapper-based comparisons must be labelled.

| Scenario | Measurements |
|---|---|
| Vanilla missions and freeplay | Frame time, correctness, CPU/GPU time |
| Representative large mods | Load time, peak memory, frame pacing, compatibility |
| Dense traffic and crowds | Simulation throughput, routing latency, CPU scaling |
| Large fires and flashing lights | GPU and CPU cost, frame-time spikes |
| Cold/warm startup and reloads | Time to playable state, IO, cache behavior |
| Multi-hour sessions | Crashes, leaks, memory pressure, sustained throughput |
| Idle and capped frame rate | Energy, thermal behavior, CPU/GPU usage |

Report median and p95/p99 frame times, 1% lows when meaningful, simulation tick throughput and missed deadlines, CPU main/worker time, GPU time, draw calls, resident/peak memory, GPU allocations, loading time and power where measurable. Record hardware, OS, drivers, game/engine version, settings, build configuration, scenario, repetitions and warm-up conditions.

Aspirational goals: stable 60 FPS at comparable quality (16.67 ms frame budget), optional 120/144+ FPS on capable hardware, faster loading, larger simulations and multi-hour stability. These are not release guarantees. Numerical regression thresholds and hardware-specific targets MUST be established after baseline measurements. Faster execution with reduced simulation fidelity is not a valid equivalent-workload speedup.

## 13. Editor and modding tools

Provide modern native tooling without requiring authors to abandon existing content workflows. Desired capabilities include model and map viewers, scene inspection, prototype and material inspection, script diagnostics/debugging, entity and navigation visualization, performance overlays, mod profiles and a full map editor.

Tools MUST respect original format semantics and preserve unsupported data when editing where feasible. Destructive operations require explicit user action. Exported content SHOULD remain compatible with original tools wherever that capability is advertised and verified.

## 14. Technology stack

| Component | Technology | Engineering role |
|---|---|---|
| Core language | C++23 | Build the same gameplay and content code with MSVC and Apple Clang. Check required library features on both. |
| Build system | CMake + Ninja | Share configure, build and test presets across native developer and CI builds. |
| Platform abstraction | SDL3 | Own windows, display changes, input and platform events. |
| Graphics | SDL3 GPU | Present through D3D12 on Windows and Metal on macOS. |
| Shaders | HLSL + SDL ShaderCross | Produce backend shader assets during the build and record compiler versions. |
| ECS | Flecs or EnTT | Store simulation components behind stable script-visible handles. |
| Job system | Custom dependency-aware scheduler | Run independent jobs with bounded concurrency and deterministic result consumption. |
| Physics | Jolt Physics | Supply collision and physical interactions required by verified scenarios. |
| Navigation | Recast & Detour with EM4-specific routing | Combine pedestrian queries with authored roads, paths and access rules. |
| Audio | miniaudio | Stream music and speech, mix sirens and effects, and implement EM4 spatial playback rules. |
| Scripting | Custom EM4-compatible runtime | Interpret the observed dialect and expose verified game calls. |
| Profiling | Tracy | Correlate CPU work, worker waits, allocation activity and frame spikes. |
| GPU profiling | Xcode Metal tools / PIX | Inspect backend timings, resources and draw submissions on native hardware. |
| Debugging UI | Dear ImGui | Inspect entities, script state, asset resolution and frame diagnostics. Implement the player HUD from supported EM4 content. |
| Testing | Catch2 | Run parser, runtime and replay assertions using synthetic public fixtures and optional local game data. |
| CI/CD | GitHub Actions | Build and test both native targets. Keep signing credentials outside pull-request jobs. |
| Releases | Nightly native builds | Publish experimental builds with a revision and known limitations. |

Distributed builds identify the revision, licence and bundled components of each dependency.

## 15. Quality, testing and security

- Unit tests for parsers, resource handles, math, scripting and deterministic game rules.
- Integration tests for installation discovery, mod overrides, scene construction, scripting and mission execution.
- Golden scenarios and lawful black-box comparisons for original behavior; use tolerances for floating-point differences where appropriate.
- Native Windows and macOS test runs, including actual GPU testing where headless CI is insufficient.
- Fuzz testing of untrusted binary/text content and validation of malformed or oversized inputs.
- Sanitizers, static analysis and concurrency checks where supported.
- Regression tests for every significant compatibility or stability fix.
- Performance tests with repeatable scenarios and documented thresholds.
- No proprietary files in public test data; use synthetic fixtures or locally supplied authorized data.

Treat mod files, archives and scripts as untrusted input. Prevent path traversal, unsafe extraction, uncontrolled allocations, invalid references and unintended process/network access. Crash reports and telemetry, if introduced, MUST be opt-in and privacy-conscious; never include confidential source or user game assets automatically.

## 16. Distribution and development workflow

Distribute independently authored native Windows builds and macOS application bundles. Windows packaging and macOS signing/notarization SHOULD be addressed before broad stable distribution. Builds MUST include correct dependency notices and no original game content. Installation, update and uninstall procedures MUST preserve user saves and original installations.

Native nightly builds identify the revision and known limitations. Stable builds document supported editions, missions, freeplay modes, mod profiles and platform requirements.

Document supported platforms, game editions, mod compatibility, development requirements, troubleshooting, contribution policies and measured performance. Keep reproducible build information and dependency versions. Public issue reports SHOULD include reproducible steps, engine version, platform and content version without requiring uploads of proprietary files.

## 17. Intellectual property and confidential source access

OpenEM4 is independent and unofficial unless the relevant rights holders explicitly authorize another description. The initiator intends to contact Sixteen Tons Entertainment. No permission, endorsement or source access is currently established.

Any rights-holder agreement must identify the permitted use and publication of documentation or confidential reference material.

Original confidential source MUST NOT enter the project, public repository, Git history, releases, CI, public issues, external AI coding tools or public documentation. Any permitted inspection MUST occur in a separate access-controlled environment with agreed retention, deletion and provenance rules. An NDA alone is not sufficient permission to publish implementations derived from confidential knowledge. Confirm third-party middleware rights and any restrictions on contributors before accepting access.

If source access is denied or unavailable, consider authorized documentation and independently developed compatibility methods. If permission is denied or unanswered, do not interpret silence as authorization; obtain qualified legal review of applicable license terms and interoperability rights before proceeding with affected work. No DRM circumvention or leaked source use is in scope.

GPL-3.0 is a preferred licensing candidate, not a final decision. Review alternatives, dependency obligations, contributor rights and any agreement with rights holders before selecting a license. Maintain code provenance and third-party notices. Original game assets, executable files and proprietary source MUST NOT be distributed. Trademark and naming issues require review; game and mod assets retain their respective ownership and licenses.
