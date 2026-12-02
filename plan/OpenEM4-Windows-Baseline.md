# Original EM4 Windows baseline

## Reference machine and launch configuration

30 November 2026. Windows 11 Pro build 26200, AMD Ryzen 7 2700X (8 cores, 16 logical processors), 32 GiB RAM across two 16 GiB modules, NVIDIA GeForce RTX 4060, Windows driver 32.0.16.1692. Windows reports a 1920×1080 desktop at 144 Hz. The local Steam Deluxe executable has SHA-256 `58be708110c4ff07f59833a040726e4a9f6cb2b804f8e14040b06cde1893b536`. See the [reference inventory](OpenEM4-Reference-Inventory.md) for edition and locale.

The game configuration requests 1920×1080 fullscreen. The installed tweak launcher is configured for borderless presentation, blocked display-mode changes, file-I/O tracing, the launch overlay and skipped intro movies. These settings affect both load time and presentation. Attribute tweaks to a measured run only if its launcher or module evidence confirms them. Keep the M5 Air (`Mac17,3`, Apple M5 with 10 CPU cores and an 8-core GPU, 16 GiB unified memory, built-in 2560×1664 display, macOS 26.7.3 on 2 December 2026) as a separate native target. Access to an older Apple Silicon machine and a Windows integrated GPU remains unconfirmed.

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

Time to playable is still unmeasured. The script waited for the `M01: state: 2` log line, which appeared 79.0 seconds after process start. The mission script writes those lines when the player opens or clicks the vehicle browser, so they timestamp player input after menu navigation and say nothing about when loading ended. The third capture timestamps the load from the game log and frame intervals.

Raw files are local in `build/t03/run-20261130-021101`. Five independent runs, the two-speed comparison and long-session stability remain open.

## Third mission capture

Same launch and warm caches as the second capture. This time the collector ran from process start to exit, with wall-clock frame times, and the script timestamped each game log line as it appeared, to about 0.1 seconds. The process lived 138.6 seconds. The game window held the foreground from 19 seconds until exit.

| Event | Seconds after process start |
|---|---|
| First present | 15.8 |
| `Load mission mod:Scripts/Game/Mission/1.script` logged | 26.2 |
| Presents stall, gaps up to 304 ms | 26.4 to 29.5 |
| Presents resume at about 0.8 ms intervals | 29.5 to 33.4 |
| Presents settle at about 6 ms intervals | 33.4 |
| First ambulance selected in the vehicle browser | 75.0 |
| Second vehicle browser selection | 97.3 |
| Player quits | 132.0 |

The stall lasted 3.3 seconds and the working set grew from 303.6 to 351.4 MiB across it, so that is the load itself. The 0.8 ms phase that follows is too fast for the mission scene. It is probably a screen waiting for the player, but nothing recorded says which one. Time from mission load start to the mission scene rendering was 7.2 seconds, including that screen.

From 36 seconds to the quit, 15,135 presents over 95.9 seconds:

| Interval | Median | p95 | p99 | Max |
|---|---|---|---|---|
| Between presents | 5.81 ms | 9.29 ms | 12.09 ms | 43.39 ms |

That agrees with the second capture. CPU busy time again equalled the present interval and GPU busy time had a 2.11 ms median. Peak working set was 385.0 MiB and the highest sampled private memory was 387.0 MiB.

The two-speed comparison is still open. The plan used screenshots as time markers and the player's keyboard has no PrintScreen key, so the run has dispatch times from the log but no arrival times and no record of when or whether the speed changed. Frame pacing before and after the second dispatch was the same, 5.77 ms and 5.89 ms median.

Raw files are local in `build/t03/run-20261130-022045`. `build/t03/capture.ps1` is the capture script.

## Two-speed capture

Fourth run, same launch, warm caches, same script. Mission 01's script logs a line each time the vehicle browser opens or a vehicle type is picked, so the player used the browser as a marker. They opened it when each ambulance stopped. After the first arrival they clicked Game speed 2, then called a second ambulance of the same type to the same spot.

| Event | Seconds after process start |
|---|---|
| `Load mission` logged | 53.6 |
| Presents stall | 53.6 to 56.5 |
| Presents at about 0.8 ms intervals | 56.5 to 57.9 |
| Mission scene rendering | 57.9 |
| First ambulance picked, speed 1 | 60.8 |
| Browser opened on arrival | 75.3 |
| Browser opened for the second call, after the speed change | 77.6 |
| Second ambulance picked, speed 2 | 78.3 |
| Browser opened on arrival | 86.2 |
| Player quits | 89.6 |

Pick to arrival marker took 14.5 seconds at speed 1 and 8.0 seconds at speed 2, a ratio of 1.8. Each interval also holds real-time parts that do not scale with game speed. These are the click that places the vehicle after it is picked and the player's reaction when it stops. With one to one and a half seconds of that in each interval the travel ratio is 1.9 to 2.0, so the result fits a doubled simulation rate and cannot separate it from a nearby factor. The second ambulance also stopped behind the first, not on the same spot.

| Segment | Presents | Median | p95 | p99 |
|---|---|---|---|---|
| Speed 1, 60.8 to 75.3 s | 2,282 | 5.89 ms | 9.03 ms | 10.93 ms |
| Speed 2, 78.3 to 86.2 s | 1,143 | 6.48 ms | 9.97 ms | 12.86 ms |

The frame interval rose by about a tenth at speed 2. That is well short of doubling, in a scene that also had one more vehicle in it, and the speed 2 sample is eight seconds long.

The load stall was 2.9 seconds, against 3.3 in the third capture. Load start to mission scene was 4.3 seconds against 7.2. The difference is all in the fast-presenting phase, which supports reading it as a screen that waits for the player. Peak working set was 354.8 MiB.

What compares exactly between speeds is still unknown. This run gives one timing pair with roughly half a second of human error at each end. It records no discrete outcomes such as route taken or final position. Raw files are local in `build/t03/run-20261130-023650`.
