#pragma once
#include "scene/math.hpp"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

struct PlayOptions {
    std::string map;  // Logical path, such as mod:Maps/m01.e4m.
    std::vector<std::filesystem::path> roots;
    std::string mission;  // Logical path of the mission script to load, or empty.
    int speed = 1;
    std::size_t workers = 0;  // Threads that load and help frames; 0 for one fewer than the hardware threads.
    bool vsync = true;
    // Where the camera starts, if not at the map's start view.
    std::optional<float> yaw, pitch;
    std::optional<scene::Vec3> target;
    std::optional<float> distance;
    // A scripted run, without a window: the file of input it gives, the simulated seconds it runs
    // to, the frames a second of real time it pretends to draw, the size of the window it pretends
    // to have, in window units, and the pixels a unit has there, and whether it prints the state
    // capture's digest last.
    std::string script;
    double seconds = 0;
    double frames = 60;
    std::uint32_t width = 1280, height = 800;
    float density = 1;
    bool digest = false;
    // The quick save, which keys.xml's SaveGame writes and LoadGame goes back to.
    std::filesystem::path quick_save;
};

class Menu;
enum class MenuChoice;

// Plays a map in a window: the session's ticks run in the frame loop at game speed, the scene
// draws persons and vehicles where the world has them, and the mouse gives orders. Left click
// selects a person or vehicle, a left drag selects those in its frame, and a right click on the
// ground orders the selection there with MoveTo. A panel lists the commands of the first object
// selected and the units that can be called; choosing one, the next left click gives its target.
// Middle drag orbits, right drag slides the view and the wheel zooms. The keys Specs/keys.xml binds
// move, tilt and zoom the view, pause, set the speed, send the selection home, jump to squad
// units and the entry point, and write and load the quick save (play.cpp lists those built); Ctrl
// with a right click adds to the selection. The view starts at the map's start view, and shows
// the session's camera while a cutscene or a script's camera transition runs; the player's view
// goes to the session as orders.
//
// With a script, plays without a window: each line gives the simulated time it waits for, then
// input as a player would give it, which goes through the same handling as the window's. Prints
// the trace and the host functions run, as `openem4 run` does.
//
// Every order given is logged as the `openem4 run` option that gives it, and printed together at
// the end, so that the run can be repeated headless. Returns 1 if a callback failed.
int play(const PlayOptions& options);

// Plays a mission from the main menu, in its window: Escape opens the menu over the paused game, the
// results offer Main Menu, and a campaign mission that follows starts with its video and loading
// screen. Returns the choice that ended the game, never MenuChoice::resume.
MenuChoice play(const PlayOptions& options, Menu& menu);
