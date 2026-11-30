# Original EM4 Windows baseline

## Reference machine and launch configuration

30 November 2026. Windows 11 Pro build 26200, AMD Ryzen 7 2700X (8 cores, 16 logical processors), 32 GiB RAM across two 16 GiB modules, NVIDIA GeForce RTX 4060, Windows driver 32.0.16.1692. Windows reports a 1920×1080 desktop at 144 Hz. The local Steam Deluxe executable has SHA-256 `58be708110c4ff07f59833a040726e4a9f6cb2b804f8e14040b06cde1893b536`. See the [reference inventory](OpenEM4-Reference-Inventory.md) for edition and locale.

The game configuration requests 1920×1080 fullscreen. The installed tweak launcher is configured for borderless presentation, blocked display-mode changes, file-I/O tracing, the launch overlay and skipped intro movies. These settings affect both load time and presentation. Attribute tweaks to a measured run only if its launcher or module evidence confirms them. Keep the M5 Air (16 GiB unified memory) as a separate native target. Access to an older Apple Silicon machine and a Windows integrated GPU remains unconfirmed.

## Repeatable player scenarios

Use a fixed local start save per scenario where supported; record its digest, edition, profile, camera position and selected game speed. Preserve it privately. Restart from that state between repeats. In mission 01, use the same casualty, unit and landmark throughout. Record map coordinates if available, otherwise keep a private annotated reference image. The English mission tips identify debris removal, treatment, hose connection and transport as relevant actions.

| Case | Start and action | Observable result to record |
|---|---|---|
| Dispatch and return | Mission 01, incident untouched. Call an available ambulance to a fixed road point. Once stopped, order return to base. | Vehicle entry, arrival, final stop and exit; occupancy and budget before/after. |
| Treat and transport | Same mission and casualty. Clear obstructing debris if present, treat, load into the ambulance and return. | Treatment eligibility, loading order, change in occupant count and objective progress. |
| Interrupt movement | From the same starting point order a responder to landmark A. As it crosses a fixed intermediate landmark, redirect to B. | Whether A is visited, whether the first action resumes, final position and command order. Repeat at two recorded speeds. |
| Fire spread | Reload the same burning scene. Keep the camera fixed. Observe an untreated run, then reload and apply water from the same position at a recorded time. | First neighbouring ignition, extinguish order and timing spread across repeats. |
| Freeplay incident | Use the same local save with an active incident for response timing. Use separate fresh freeplay sessions for incident-generation observations. | Incident class, completion condition, mission timer and any concurrent events. |
| Reload a mod | From the same menu state activate LA Mod 2.1, start its freeplay map, return to the menu and repeat. | Profile selected, first selectable unit, load duration, peak process memory and retained memory after return. |

Compare discrete outcomes exactly. For timings, align the input and first visible response to timestamped recording frames and report the capture interval. A user message confirming playability gives an upper bound on time to playable, with human reaction and message delay included. Sample working set and private bytes separately at about one-second intervals. For frame pacing, report per-run median, p95 and p99 intervals on the primary swap chain, plus displayed intervals only where the collector supplies valid samples. Use five independent runs before estimating run-to-run spread. Sequential windows in one session do not provide five independent runs.

Label first launch after reboot, first launch with existing OS caches, and same-session reload separately. The original does not use OpenEM4's proposed import cache. Record process lifetime separately from time spent in freeplay; a running process alone cannot establish long-session gameplay stability.

## First mission capture

Steam launched the reference executable with `-game`. The game log identified mission 01 and fullscreen 1920×1080; the player confirmed the mission opened. No tweak modules were identified in the live module snapshot. Across the first 214.5 seconds after process start, the highest reported peak working set was 426.7 MiB and the highest sampled private memory was 426.5 MiB. These cover startup, loading and time minimized.

Switching to chat minimized the game and the player could not restore it with Alt+Tab. The first timed mission capture contained only 15 presents spanning about 0.14 seconds; the foreground retry produced no frame CSV. Exclude these from gameplay frame-time statistics. Startup frames and a separate capture with collector overflow are unsuitable substitutes. Time to playable, sustained foreground pacing and the two-speed comparison remain open.

## Second mission capture

A fresh process, started through Steam with `-game` within minutes of the first session, so OS file caches were warm. The capture script was armed before launch and the player stayed in the game. A module snapshot 30 seconds in listed only `Em4.exe`, `MSVCP71.dll`, `MSVCR71.dll`, `vision71.dll` and `vBase71.dll` from the game directory, with no tweak modules. The player was asked to use normal speed. No recorded value confirms it.

PresentMon 2.6.0 recorded 3,983 presents over 24.95 seconds of mission 01 with the game window in the foreground. It reported one present stream, `Hardware: Legacy Flip`, sync interval 0, tearing allowed, runtime `Other` and no swap chain address, which fits an OpenGL renderer presenting uncapped in exclusive fullscreen.

| Interval | Median | p95 | p99 | Max |
|---|---|---|---|---|
| Between presents | 5.72 ms | 8.92 ms | 12.13 ms | 80.56 ms |
| Between display changes | 5.73 ms | 8.91 ms | 12.12 ms | 80.32 ms |

The median is about 175 presents per second on a 144 Hz display. CPU busy time matched the present interval on every frame, while GPU busy time had a 2.04 ms median and a 4.00 ms p99. The CPU limited the frame rate in this scene.

The collector was set for 60 seconds. The player quit about 110 seconds after process start, which cut the sample to 25 seconds, and the last few seconds may include the quit menu. This is one run, so it gives no run-to-run spread.

Over the 110-second process lifetime the peak working set was 396.8 MiB and the highest sampled private memory was 388.3 MiB.

Time to playable is still unmeasured. The script waited for the `M01: state: 2` log line, which appeared 79.0 seconds after process start. The mission script writes those lines when the player opens or clicks the vehicle browser, so they timestamp player input after menu navigation and say nothing about when loading ended. The working set rose from 225.9 MiB at 62.3 seconds to its peak by 73.5 seconds. That fits a mission load of roughly 11 seconds but does not measure one. The game log writes `Load mission mod:Scripts/Game/Mission/1.script` when loading starts. Timestamp that line in the next run and take the end of loading from a screen recording.

Raw files are local in `build/t03/run-20261130-021101`. Five independent runs, the two-speed comparison and long-session stability remain open.
