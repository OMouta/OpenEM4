<h1 align="center">OpenEM4</h1>

<p align="center">An open-source engine for Emergency 4, written from scratch for 64-bit Windows and Apple Silicon Macs.</p>

<p align="center">
  <a href="https://github.com/OMouta/OpenEM4/actions/workflows/native.yml"><img src="https://github.com/OMouta/OpenEM4/actions/workflows/native.yml/badge.svg" alt="Native builds"></a>
</p>

![Mission 1 drawn by OpenEM4](docs/mission-01.jpg)

<p align="center"><sub>Mission 1, loaded from the original game files and drawn by OpenEM4.</sub></p>

OpenEM4 reads your Emergency 4 installation and runs it on a new engine. It ships no game files, so you need your own copy of the game.

## Status

You can't play a mission yet. OpenEM4 loads the game's maps, models, animations, lights and particles and draws them on Direct3D 12 and Metal. The game's scripts and the simulation run without a window for now.

```mermaid
flowchart LR
    files[Read game files] --> draw[Draw maps and models]
    files --> scripts[Run game scripts]
    scripts --> sim[Units, routes, fire]
    draw --> hud[HUD, input, audio]
    sim --> play[Missions and freeplay]
    hud --> play
    play --> mods[Mod profiles]
    mods --> release[Releases]

    classDef done fill:#2da44e,stroke:#1a7f37,color:#fff
    classDef wip fill:#bf8700,stroke:#9a6700,color:#fff
    class files,draw done
    class scripts,sim wip
```

Green works today, amber is in progress, the rest hasn't started.

What works:

- All 28 maps of the base game load and draw, with terrain, objects, animations, lights and particles.
- Mods load on top of the base game. The Los Angeles Mod's freeplay map draws.
- The script runtime parses the game's scripts and runs command scripts against a simulated world.
- Persons and vehicles follow streets and paths, units can be called and sent home, and fires burn and spread.
- Mission 1 runs without a window from its start to success or failure, with orders given from the command line.

What doesn't yet:

- Other missions stop when they reach an engine function OpenEM4 hasn't implemented.
- Mission 1's church doesn't collapse: falling debris needs rigid-body physics, which the simulation doesn't have yet.
- No HUD, mouse commands, audio or saves.
- No installer or packaged builds. You build from source.

## Running it

### Game files

OpenEM4 is developed against EMERGENCY 4 Deluxe from Steam. Point it at the `Data` folder of your installation.

If Steam won't install the game on your machine, as on a Mac, this downloads it into `game/` with SteamCMD. It needs Python 3.9 or later and a Steam account that owns the game.

```sh
python3 tools/fetch_game.py
```

### Build

You need CMake 3.25 or later and Ninja. CMake downloads the libraries on the first configure.

**Windows.** Use the x64 Native Tools prompt of Visual Studio. The shaders are compiled by [SDL_shadercross](https://github.com/libsdl-org/SDL_shadercross). Put `shadercross` on your `PATH` or pass its location:

```bat
cmake --preset native -DSHADERCROSS=C:\path\to\shadercross.exe
cmake --build --preset native
```

**macOS.** Use Xcode's command line tools on an Apple Silicon Mac. With `shadercross` installed the commands are the same. Without it, download the `metal-shaders` artifact from a [Native builds](https://github.com/OMouta/OpenEM4/actions/workflows/native.yml) run and pass its folder:

```sh
cmake --preset native -DOPENEM4_SHADER_DIR=/path/to/metal-shaders
cmake --build --preset native
```

The executable is `build/native/bin/openem4`.

### Look at a map

```sh
openem4 --map mod:Maps/m01.e4m --root "<game>/Data"
```

Left drag orbits, right drag slides the view, the wheel zooms and WASD moves. F1 shows frame times and draw counts.

To load a mod, give its folder first and the game's `Data` after it:

```sh
openem4 --map mod:Maps/freeplay.e4m --root "<game>/Mods/Los Angeles Mod v2.1" --root "<game>/Data"
```

A single vehicle or object:

```sh
openem4 --prototype mod:Prototypes/Vehicles/Ambulance/itw.e4p --root "<game>/Data"
```

### Run the simulation

`--run` loads a map and its scripts without a window, simulates the given number of seconds and prints what happened:

```sh
openem4 --run mod:Maps/m01.e4m --root "<game>/Data" --for 5
```

It can also give orders at set times, call units and start fires. `openem4 --help` lists every option.

### Tests

```sh
ctest --preset native
```

Tests that need the game read `OPENEM4_GAME_DATA` (the `Data` folder) and `OPENEM4_LA_MOD` (the Los Angeles Mod folder). Without them those tests skip.

## Goals

- Native Windows and Apple Silicon macOS support.
- Modern graphics APIs and 64-bit architecture.
- Efficient CPU, GPU and memory utilization.
- Faster loading times and smoother gameplay.
- Compatibility with original assets, missions and community mods.
- Improved modding and development tools.

## Disclaimer

OpenEM4 is an independent, unofficial project and is not affiliated with or endorsed by Sixteen Tons Entertainment.

Emergency 4 and its assets belong to their respective copyright holders.
