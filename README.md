<h1 align="center">OpenEM4</h1>

<p align="center">An open-source engine for Emergency 4, written from scratch for 64-bit Windows and Apple Silicon Macs.</p>

<p align="center">
  <a href="https://github.com/OMouta/OpenEM4/actions/workflows/native.yml"><img src="https://github.com/OMouta/OpenEM4/actions/workflows/native.yml/badge.svg" alt="Native builds"></a>
</p>

![Mission 1 drawn by OpenEM4](docs/mission-01.jpg)

<p align="center"><sub>Mission 1, loaded from the original game files and drawn by OpenEM4.</sub></p>

OpenEM4 reads your Emergency 4 installation and runs it on a new engine. It ships no game files, so you need your own copy of the game.

## Status

You can play mission 1 in a window, to its success or its failure. The rest of the campaign isn't playable yet. OpenEM4 loads the game's maps, models, animations, lights and particles and draws them on Direct3D 12 and Metal.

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
    class scripts,sim,hud,play,mods wip
```

Green works today, amber is in progress, the rest hasn't started.

What works:

- All 28 maps of the base game load and draw, with terrain, objects, animations, lights and particles.
- Mods load on top of the base game. The Los Angeles Mod's freeplay map draws.
- The script runtime parses the game's scripts and runs its commands and missions against a simulated world.
- Persons and vehicles follow streets and paths, units can be called and sent home, and fires burn and spread. Loose objects fall and collide, trains pull their waggons, and gangsters shoot.
- The game starts as the original does, with its intro, main menu, mission videos and loading screens.
- Mission 1 plays in a window with the mouse. The HUD, its icons, fonts and English text come from the game's files, and you hear the game's music and voices.
- Of the other 23 missions, 8 run their first minute without reaching an engine function OpenEM4 lacks.
- On Windows, OpenEM4 finds the game in your Steam library and lists its mods as profiles.

What doesn't yet:

- Only mission 1 has been played to its end. 15 missions stop in their first minute at an engine function OpenEM4 hasn't implemented.
- In mission 1 the falling debris lands on the scaffolding. In the original it hits a barrel and starts a fire.
- The HUD can't keep groups of units, and its bottom panels don't fold away.
- Nobody is drawn holding their tools, and doors and gates don't move when a script opens them.
- The main menu only starts a new campaign. Freeplay, options, saved games and the rest are greyed out.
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
openem4 view mod:Maps/m01.e4m --root "<game>/Data"
```

Left drag orbits, right drag slides the view, the wheel zooms and WASD moves. F11 shows frame times and draw counts.

To load a mod, give its folder first and the game's `Data` after it:

```sh
openem4 view mod:Maps/freeplay.e4m --root "<game>/Mods/Los Angeles Mod v2.1" --root "<game>/Data"
```

A single vehicle or object:

```sh
openem4 view mod:Prototypes/Vehicles/Ambulance/itw.e4p --root "<game>/Data"
```

### Play

```sh
openem4
```

This finds your Steam installation and starts the game: the intro, then the main menu. Escape, Space, Enter or a click skips a video. In a mission, Escape opens the menu.

`openem4 play` goes straight to the campaign's first mission.

To play a mod, name its folder in `Mods`:

```sh
openem4 --profile "Los Angeles Mod v2.1"
```

Without `--profile` you always get the base game, so give each mod its own shortcut.

Left click selects a person or vehicle, and a left drag selects several. Right click gives the selection the order that fits what you click: move to the ground, treat a casualty, get into a vehicle. To pick the order yourself, click its icon first. Some, like "All personnel out", need no target. To call a vehicle, open its department with the buttons at the bottom left or F1 to F4 and click it in the list. Click the portraits to choose its crew, then send it to the meeting point, or click "Send to" and right-click where it should go. Click the minimap to look there. Its eye buttons keep a view: click one to save it, again to go back to it, and right-click to clear it. Middle drag orbits, right drag slides the view, the wheel zooms and WASD moves.

### Run the simulation

`run` loads a map and its scripts without a window, simulates the given number of seconds and prints what happened:

```sh
openem4 run mod:Maps/m01.e4m --root "<game>/Data" --for 5
```

It can also give orders at set times, call units and start fires. `openem4 run --help` lists every option.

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
