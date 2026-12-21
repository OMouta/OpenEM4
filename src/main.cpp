#include "content/e4m.hpp"
#include "content/files.hpp"
#include "game/save.hpp"
#include "game/session.hpp"
#include "install/installation.hpp"
#include "jobs/scheduler.hpp"
#include "play.hpp"
#include "script/syntax.hpp"
#include "triangle.hpp"
#include "viewer.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {
constexpr const char* usage =
    "Usage:\n"
    "  openem4                         show the authored test triangle\n"
    "  openem4 --smoke-test            verify the triangle offscreen and exit\n"
    "  openem4 (--prototype <logical> | --map <logical>) --root <dir> [--root <dir>...]\n"
    "          [--capture <file.png> [--overlay]] [--measure <frames>] [--size <width> <height>]\n"
    "          [--yaw <degrees>] [--pitch <degrees>]\n"
    "          [--target <x> <y> <z>] [--distance <units>] [--time <seconds>] [--animation <name>]\n"
    "          [--lights <name>[,<name>...]] [--workers <n>] [--no-vsync]\n"
    "          [--switch-after <uploads> (--prototype <logical> | --map <logical>) --root <dir>...]...\n"
    "      Show a prototype such as mod:Prototypes/Vehicles/Ambulance/itw.e4p, or a map such as\n"
    "      mod:Maps/m01.e4m with its terrain and objects. Roots are searched in the order given: a\n"
    "      mod directory first, then the game's Data directory.\n"
    "      Animations start --time seconds in, 0 by default, and run on in the window. Each object\n"
    "      plays its default animation, or the one --animation names.\n"
    "      Fixed lights show by day. --lights switches on more, as the game's scripts and clock\n"
    "      would: night, rear, blue, head, special, green, yellow, red, left, right, or all.\n"
    "      In the window: left drag orbits, right or middle drag slides the view over the ground,\n"
    "      the wheel zooms, and WASD or the arrow keys move. Hold Shift to move faster. On a\n"
    "      trackpad, a two-finger scroll slides the view, with Alt or Option held it orbits, and a\n"
    "      pinch zooms. F1 shows or hides the debug overlay of frame times, the load's figures and\n"
    "      the last frame's draws.\n"
    "      The window shows frames at the display's refresh, which holds the frame rate to it.\n"
    "      --no-vsync shows them as they finish instead; they may tear.\n"
    "      Objects appear as they load. --switch-after loads another scene in place of the one\n"
    "      loading once that has uploaded the given number of textures and buffers or finished, as\n"
    "      a profile switch would. It may repeat.\n"
    "      With --capture, write one frame of the last scene, once it has loaded, to a PNG and exit.\n"
    "      --overlay draws the debug overlay into it.\n"
    "      --measure draws that many frames offscreen once the last scene has loaded, time\n"
    "      advancing a 60th of a second a frame, waits for each, and prints the mean and slowest\n"
    "      time of each part of a frame. A capture, if asked for, comes after them.\n"
    "      --workers loads, and helps frames pose and simulate particles, on n threads, 1 or more;\n"
    "      by default one fewer than the processor's hardware threads.\n"
    "  openem4 --resolve <logical> --root <dir> [--root <dir>...]\n"
    "      Print where a logical name is looked for, in order, and which file is selected.\n"
    "  openem4 --installations [--game <folder>] [--profile <name>]\n"
    "      Print where settings, logs, caches and saves go, the installations found, each with its\n"
    "      edition, language and profiles, and the profile chosen. Installations are found through\n"
    "      Steam's libraries on Windows, and in a game folder in the current directory, where\n"
    "      tools/fetch_game.py puts one.\n"
    "  Commands that take --root play the chosen profile without one. --game chooses the\n"
    "  installation, the folder that holds Data, and --profile base or a mod by its folder name in\n"
    "  Mods. Both are remembered for later runs. Roots given with --root are used alone.\n"
    "  openem4 --parse-script <file>\n"
    "      Print a script's objects, functions with their parameters and globals, and the function\n"
    "      bodies that do not parse. For a .pscript, the engine's rewrite of a mission script, print\n"
    "      what its payload records, the same for the script it holds, the instances it adds, and\n"
    "      how it differs from the .script of the same name beside it.\n"
    "  openem4 --run <map> --root <dir> [--root <dir>...] [--mission <logical>]\n"
    "          [--issue <seconds> <command> <object> (<x> <y> | <target>)]... [--move <seconds> <object> <x> <y>]...\n"
    "          [--select <seconds> (<object>[,<object>...] | none)]... [--call <seconds> <unit> <x> <y>]...\n"
    "          [--home <seconds> <object>]... [--cancel <seconds> (<call> | <object>)]... [--burn <seconds> <object>]... [--blue-lights <seconds> <object>]...\n"
    "          [--camera <seconds> <x> <y> <z> <yaw> <pitch>]... [--entry <seconds>]...\n"
    "          --for <seconds> [--frames <per second> | --frames irregular] [--speed <n>] [--workers <n>]\n"
    "          [--triggers origin|shape] [--campaign <seconds>] [--freeplay <seed>] [--report <seconds>] [--digest]\n"
    "          [--save <seconds> <name>]... [--resume <name>]\n"
    "      Run scripts headless on a map such as mod:Maps/m01.e4m: load every command script and\n"
    "      the mission, if given, and run its Start. At each --issue time, give the command to the\n"
    "      object, named or as #<map ID>, as a click on the floor at (x, y) or on the target object,\n"
    "      named the same way. At each --move time, order the person or vehicle to (x, y) without a\n"
    "      command. At each --select time, select those objects in place of the selection. At each\n"
    "      --call time, call the unit of that ID in the unit files to (x, y), as the vehicle\n"
    "      browser's SEND TO would; calls are numbered from 1. At each --home time, send the vehicle\n"
    "      back to base. At each --cancel time, cancel the call of that number, or the object's\n"
    "      orders. At each --burn time, set the object burning as the scripts' Burn does. At each\n"
    "      --blue-lights time, switch the vehicle's blue lights off if they are on, else on. At each\n"
    "      --camera time, move the camera to the player's view: the eye at (x, y, z), looking along\n"
    "      the heading yaw in degrees and pitch degrees below the horizon. At each --entry time, jump\n"
    "      to the entry point as the Home key does. --issue, --move, --home, --cancel and --blue-lights\n"
    "      to the object 'selection' go to each object selected then.\n"
    "      Print the trace after the given simulated time, then the host functions run, the route\n"
    "      jobs with their cost, the fire steps' cost and, on a map with navigation, the collision\n"
    "      world's bodies and the time ticks spend in it. Exit 1 if a callback failed.\n"
    "      --frames drives the ticks from frames of real time at a steady rate, or at intervals of\n"
    "      0.1 to 120 ms with a 1.5 s stall every 40 frames, at game speed --speed (1 by default).\n"
    "      Without it, ticks run back to back. --workers runs route jobs on n threads, or with 0 on\n"
    "      the simulation's thread; by default one fewer than the processor's hardware threads.\n"
    "      Triggers test the shape of a person or vehicle, on a map with navigation; --triggers\n"
    "      origin tests its origin instead. --campaign goes on from a campaign mission that succeeds to\n"
    "      the next in Specs/campaign.xml's order and runs it for the given time, and so on while\n"
    "      each succeeds, printing each mission's trace and host functions in turn.\n"
    "      --freeplay starts freeplay's events on a freeplay map, with the scripts' random numbers\n"
    "      seeded with seed. --report prints, every given simulated seconds and at the end, the\n"
    "      objects on the map, those burning, injured and dead, the incidents, the trace's length\n"
    "      and the process's memory, before the trace.\n"
    "      --digest prints the state capture's digest last.\n"
    "      --save saves the session at that simulated time as name in the saves folder that\n"
    "      --installations prints, and goes on; each save is printed after the host functions, with\n"
    "      the number of trace lines before it. --resume goes on from such a save of the same map\n"
    "      instead of loading the map's scripts. The save holds the mission, freeplay's events, the\n"
    "      orders not yet run and the trigger rule, so --mission, --freeplay and --triggers are\n"
    "      refused with it. --for is the simulated time to run to from the start of the saved run.\n"
    "  openem4 --play <map> --root <dir> [--root <dir>...] [--mission <logical>] [--speed <n>] [--workers <n>]\n"
    "          [--yaw <degrees>] [--pitch <degrees>] [--target <x> <y> <z>] [--distance <units>] [--no-vsync]\n"
    "          [--script <file> --for <seconds> [--frames <per second>] [--size <width> <height>] [--density <n>]\n"
    "          [--digest]]\n"
    "      Play a map such as mod:Maps/m01.e4m in a window, with every command script and the\n"
    "      mission, if given, loaded as --run loads them. Time runs at game speed --speed, 1 by\n"
    "      default, from the first frame after the map has loaded. Left click selects a person or\n"
    "      vehicle, a left drag those in its frame, and a right click on the ground orders the\n"
    "      selection there with MoveTo. The panel pauses, sets the speed, and lists the commands of\n"
    "      the first object selected and the units that can be called; after choosing one, left\n"
    "      click its target. Middle drag orbits, right drag slides the view and the wheel zooms. The\n"
    "      keys of Specs/keys.xml move, tilt and zoom the view, pause, set the speed, send the\n"
    "      selection home, jump to squad units and to the entry point, and save to and load from\n"
    "      quicksave in the saves folder, which --run --resume also takes; Ctrl with a right click\n"
    "      adds to the selection. The view starts at the map's start view, or where --yaw, --pitch,\n"
    "      --target and --distance put it, and goes to the session as --camera orders. While a\n"
    "      cutscene or a script's camera transition runs, it shows the scripts' camera. Black bars\n"
    "      show as the scripts set them.\n"
    "      F1 shows the debug overlay. On exit, print every order given as the --run options that\n"
    "      give it.\n"
    "      --script plays without a window, giving the input the file lists at its simulated times\n"
    "      (src/play.cpp describes its lines) while drawing --frames frames a second of pretended\n"
    "      real time, 60 by default, at --size, 1280 by 800 window units, with --density pixels a\n"
    "      unit, 1 by default, until --for seconds or the mission's end. Then print what --run\n"
    "      prints but the costs, the orders, and with --digest the state capture's digest.";

std::filesystem::path utf8_path(std::string_view text) { return std::u8string(text.begin(), text.end()); }

std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.generic_u8string();
    return {text.begin(), text.end()};
}

// The installation and profile --game and --profile ask for, either empty if not given.
struct Choice {
    std::filesystem::path game;
    std::string profile;
};

// Where settings, logs, caches and saves go: OPENEM4_USER_DIR if set, for tests and copies kept
// on a removable drive, otherwise the per-user folder SDL gives, which it creates.
std::filesystem::path user_folder() {
    if (const char* folder = SDL_getenv("OPENEM4_USER_DIR"); folder && *folder) return utf8_path(folder);
    char* preferences = SDL_GetPrefPath("", "OpenEM4");
    if (!preferences) throw std::runtime_error(std::string("There is no per-user folder: ") + SDL_GetError());
    const std::filesystem::path folder = utf8_path(preferences);
    SDL_free(preferences);
    return folder;
}

// The roots of the chosen profile, for a command given no --root.
std::vector<std::filesystem::path> profile_roots(const Choice& choice) {
    const install::Selected selected = install::select(choice.game, choice.profile, user_folder(), install::discover());
    for (const std::string& note : selected.notes) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s", note.c_str());
    SDL_Log("Profile %s of %s", selected.profile.name.c_str(), utf8(selected.installation.folder).c_str());
    return selected.profile.roots;
}

// Returns 1 if no profile can be chosen.
int print_installations(const Choice& choice) {
    const std::filesystem::path user = user_folder();
    const install::UserFolders folders = install::user_folders(user);
    std::printf("settings %s\nlogs %s\ncache %s\nsaves %s\n", utf8(folders.settings).c_str(), utf8(folders.logs).c_str(), utf8(folders.cache).c_str(),
                utf8(folders.saves).c_str());
    const install::Discovery discovered = install::discover();
    std::vector<std::filesystem::path> shown = discovered.folders;
    std::error_code ignored;
    if (!choice.game.empty() && std::ranges::none_of(shown, [&](const auto& folder) { return std::filesystem::equivalent(folder, choice.game, ignored); })) {
        shown.insert(shown.begin(), choice.game);
    }
    for (const std::filesystem::path& folder : shown) std::printf("%s", install::describe(install::inspect(folder)).c_str());
    for (const std::string& problem : discovered.problems) std::printf("problem %s\n", problem.c_str());
    try {
        const install::Selected selected = install::select(choice.game, choice.profile, user, discovered);
        for (const std::string& note : selected.notes) std::printf("note %s\n", note.c_str());
        std::printf("chosen profile %s of %s\n", selected.profile.name.c_str(), utf8(selected.installation.folder).c_str());
        return 0;
    } catch (const content::Error& error) {
        std::printf("nothing chosen: %s\n", error.what());
        return 1;
    }
}

// Prints each candidate as selected, found or missing. Returns 1 if none exists.
int print_lookup(const std::vector<std::string_view>& args, const Choice& choice) {
    std::vector<std::filesystem::path> roots;
    for (std::size_t i = 2; i + 1 < args.size() && args[i] == "--root"; i += 2) roots.emplace_back(std::string(args[i + 1]));
    if (args.size() != 2 + 2 * roots.size()) throw std::runtime_error(usage);
    if (roots.empty()) roots = profile_roots(choice);
    const content::Lookup lookup = content::trace_logical(roots, args[1]);
    for (const content::Candidate& candidate : lookup.candidates) {
        const char* state = candidate.file == lookup.selected ? "selected" : candidate.exists ? "found" : "missing";
        std::printf("%-8s %s\n", state, candidate.file.generic_string().c_str());
    }
    return lookup.selected.empty() ? 1 : 0;
}

std::string where(script::Location location) { return std::to_string(location.line) + ":" + std::to_string(location.column); }

std::string declared(const script::Variable& variable) {
    std::string text = script::to_string(variable.type) + " " + variable.name;
    for (std::size_t i = 0; i < variable.dimensions.size(); ++i) text += "[]";
    return text;
}

std::string signature(const script::Function& function) {
    std::string text = function.result ? script::to_string(*function.result) + " " : "";
    text += (function.kind == script::FunctionKind::destructor ? "~" : "") + function.name + "(";
    for (const script::Variable& parameter : function.parameters) text += (&parameter == &function.parameters.front() ? "" : ", ") + declared(parameter);
    return text + ")";
}

// Prints the declarations, then the function bodies that do not parse.
void print_declarations(const script::Script& script) {
    std::vector<std::string> unparsable;
    const auto print_function = [&](const script::Function& function, const char* prefix, const std::string& owner) {
        std::printf("%s%s %s\n", prefix, signature(function).c_str(), where(function.where).c_str());
        if (function.error) unparsable.push_back(owner + function.name + " " + where(function.error->where) + ": " + function.error->message);
    };
    for (const script::Item& item : script.items) {
        if (const auto* owner = std::get_if<script::Class>(&item)) {
            constexpr const char* kinds[]{"object", "class", "struct"};
            std::printf("%s %s%s%s %s\n", kinds[static_cast<int>(owner->kind)], owner->name.c_str(), owner->base.empty() ? "" : " : ", owner->base.c_str(),
                        where(owner->where).c_str());
            for (const script::Function& method : owner->methods) print_function(method, "  ", owner->name + "::");
        } else if (const auto* function = std::get_if<script::Function>(&item)) {
            print_function(*function, "function ", "");
        } else if (const auto* statement = std::get_if<script::Statement>(&item)) {
            if (const auto* declaration = std::get_if<script::Declaration>(&statement->node)) {
                for (const script::Variable& variable : declaration->variables) std::printf("global %s %s\n", declared(variable).c_str(), where(variable.where).c_str());
            }
        }
    }
    for (const std::string& line : unparsable) std::printf("unparsable %s\n", line.c_str());
}

std::string lowered(std::string text) {
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// A .pscript: what the engine's rewrite records, its declarations as the script's, the instances
// it adds, and how it differs from the .script of the same name beside it.
void print_rewrite(const std::filesystem::path& file) {
    const script::Rewrite rewrite = script::read_rewrite(file.generic_string(), content::read_file(file));
    std::printf("rewrite of %s, namespace %s, PROCESS_ID %d, first bytes %02x%02x%02x%02x, %zu bytes of text\n", rewrite.source.c_str(), rewrite.space.c_str(),
                rewrite.process_id, rewrite.tag & 0xFF, (rewrite.tag >> 8) & 0xFF, (rewrite.tag >> 16) & 0xFF, rewrite.tag >> 24, rewrite.text_bytes);
    print_declarations(rewrite.script);
    for (const script::Rewrite::Object& object : rewrite.objects) {
        std::printf("instance %s %s%s\n", object.name.c_str(), where(object.instance).c_str(), object.base_call ? "" : ", whose constructor does not call the base's");
    }
    std::filesystem::path twin;
    const std::string wanted = lowered(file.stem().string() + ".script");
    for (const auto& entry : std::filesystem::directory_iterator(file.parent_path().empty() ? "." : file.parent_path())) {
        if (entry.is_regular_file() && lowered(entry.path().filename().string()) == wanted) twin = entry.path();
    }
    if (twin.empty()) {
        std::printf("twin none\n");
        return;
    }
    const script::Script script = script::parse_script(twin.generic_string(), content::read_file(twin));
    const std::vector<script::Difference> differences = script::compare(script, rewrite.script);
    std::size_t changed = 0, moved = 0;
    for (std::size_t i = 0; i < differences.size(); ++i) {
        const script::Difference& difference = differences[i];
        using Kind = script::Difference::Kind;
        if (difference.kind == Kind::moved) {
            // A run of declarations moved by the same number of lines is one line.
            const auto offset = [&](const script::Difference& d) { return static_cast<long>(d.rewrite->line) - static_cast<long>(d.script->line); };
            std::size_t last = i;
            while (last + 1 < differences.size() && differences[last + 1].kind == Kind::moved && offset(differences[last + 1]) == offset(difference)) ++last;
            std::printf("moved %zu declarations %+ld lines, script lines %u to %u\n", last - i + 1, offset(difference), difference.script->line, differences[last].script->line);
            moved += last - i + 1;
            i = last;
            continue;
        }
        ++changed;
        if (difference.kind == Kind::differs) {
            std::printf("differs %s script %s rewrite %s\n", difference.what.c_str(), where(*difference.script).c_str(), where(*difference.rewrite).c_str());
        } else if (difference.kind == Kind::only_script) {
            std::printf("only in script %s %s\n", difference.what.c_str(), where(*difference.script).c_str());
        } else {
            std::printf("%s %s %s\n", difference.kind == Kind::added ? "added by the rewrite" : "only in rewrite", difference.what.c_str(), where(*difference.rewrite).c_str());
        }
    }
    std::printf("twin %s: %zu declarations differ in content, %zu moved\n", twin.generic_string().c_str(), changed, moved);
}

void print_script(const std::filesystem::path& file) {
    if (lowered(file.extension().string()) == ".pscript") return print_rewrite(file);
    print_declarations(script::parse_script(file.generic_string(), content::read_file(file)));
}

// Drives a session to a simulated time with frames of real time: rate frames a second, or
// "irregular", intervals of 0.1 to 120 ms from splitmix64 with a fixed seed and a 1.5 s stall
// every 40 frames.
void drive(game::Session& session, std::string_view rate, std::int64_t end) {
    if (rate == "irregular") {
        std::uint64_t state = 7;
        for (int frame = 1; session.world().now_ms < end; ++frame) {
            std::uint64_t z = state += 0x9e3779b97f4a7c15u;
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9u;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebu;
            z ^= z >> 31;
            const std::int64_t interval = frame % 40 == 0 ? 1'500'000'000 : static_cast<std::int64_t>(100'000 + z % 120'000'000);
            session.frame(std::chrono::nanoseconds(interval), end);
        }
        return;
    }
    const double per_second = std::atof(std::string(rate).c_str());
    if (!(per_second >= 1 && per_second <= 100'000)) throw std::runtime_error("--frames takes frames per second, from 1 to 100000, or 'irregular'\n" + std::string(usage));
    const std::chrono::nanoseconds interval(std::llround(1e9 / per_second));
    while (session.world().now_ms < end) session.frame(interval, end);
}

// --report's line: what the map holds and what the process does, which a long run must not grow
// without bound.
void print_report(game::Session& session) {
    const game::World& world = session.world();
    std::size_t burning = 0, injured = 0, dead = 0;
    for (const game::Entity entity : world.spawned) {
        if (game::burns(world, entity)) ++burning;
        if (const auto* traits = world.registry.try_get<game::Traits>(entity); traits && traits->injured) ++(traits->dead ? dead : injured);
    }
    std::size_t running = 0;
    std::uint32_t started = 0, solved = 0, failed = 0;
    long long points = 0;
    if (const game::Freeplay* events = session.freeplay_events()) {
        running = events->incidents.size();
        for (const game::EventKind& kind : events->kinds) {
            started += kind.started;
            solved += kind.solved;
            failed += kind.failed;
        }
        points = events->points;
    }
    const auto [memory, peak] = process_memory();
    std::printf("report %.3f s: %zu objects, %zu burning, %zu injured, %zu dead; incidents %u started, %zu running, %u solved, %u failed, %lld points; "
                "trace %zu lines; memory %.1f MiB, most %.1f MiB\n",
                static_cast<double>(world.now_ms) / 1000, world.spawned.size(), burning, injured, dead, started, running, solved, failed, points, world.trace.size(), memory, peak);
    std::fflush(stdout);
}

// Returns 1 if a callback failed.
int run_scenario(const std::vector<std::string_view>& args, const Choice& choice) {
    struct Order {
        double at;
        std::string command, object;  // No command for a --move.
        float x, y;
        std::string target;  // An object clicked instead of the floor.
        std::vector<std::string> chosen;  // A --select's objects.
        bool selects = false;
        bool calls = false;  // A --call, whose object is the unit.
        bool homes = false, cancels = false, burns = false;
        std::optional<game::View> view;  // A --camera's.
        bool enters = false;  // An --entry.
        bool toggles_lights = false;  // A --blue-lights.
    };
    std::vector<std::filesystem::path> roots;
    std::string mission;
    std::vector<Order> orders;
    double duration = -1;
    double campaign = -1;  // How long each mission after the first runs, with --campaign.
    std::string frames;
    std::optional<int> speed;
    const unsigned threads = std::thread::hardware_concurrency();
    long long workers = threads > 1 ? threads - 1 : 1;
    bool digest = false;
    bool trigger_shapes = true;
    std::optional<std::uint32_t> seed;  // Freeplay's events, with --freeplay.
    double report = -1;
    std::vector<std::pair<double, std::string>> saves;  // Each --save's time and name.
    std::string resume;
    for (std::size_t i = 2; i < args.size(); ++i) {
        const auto value = [&]() -> std::string {
            if (++i >= args.size()) throw std::runtime_error(std::string(args[i - 1]) + " needs a value\n" + usage);
            return std::string(args[i]);
        };
        if (args[i] == "--root") {
            roots.emplace_back(value());
        } else if (args[i] == "--mission") {
            mission = value();
        } else if (args[i] == "--issue") {
            Order order{std::atof(value().c_str()), value(), value(), 0, 0, {}};
            // A point on the floor, or an object named as callers are.
            const std::string first = value();
            char* end = nullptr;
            const float x = std::strtof(first.c_str(), &end);
            if (end != first.c_str() && *end == '\0') {
                order.x = x;
                order.y = static_cast<float>(std::atof(value().c_str()));
            } else {
                order.target = first;
            }
            orders.push_back(order);
        } else if (args[i] == "--move") {
            Order order{std::atof(value().c_str()), {}, value(), 0, 0};
            order.x = static_cast<float>(std::atof(value().c_str()));
            order.y = static_cast<float>(std::atof(value().c_str()));
            orders.push_back(order);
        } else if (args[i] == "--call") {
            Order order{std::atof(value().c_str()), {}, value(), 0, 0, {}, {}, false, true};
            order.x = static_cast<float>(std::atof(value().c_str()));
            order.y = static_cast<float>(std::atof(value().c_str()));
            orders.push_back(order);
        } else if (args[i] == "--burn") {
            Order order{std::atof(value().c_str()), {}, value(), 0, 0};
            order.burns = true;
            orders.push_back(order);
        } else if (args[i] == "--home" || args[i] == "--cancel") {
            const bool home = args[i] == "--home";
            orders.push_back({std::atof(value().c_str()), {}, value(), 0, 0, {}, {}, false, false, home, !home});
        } else if (args[i] == "--camera") {
            Order order{std::atof(value().c_str()), {}, {}, 0, 0};
            game::View view;
            for (float& axis : view.eye) axis = std::strtof(value().c_str(), nullptr);
            view.yaw = std::strtof(value().c_str(), nullptr);
            view.pitch = std::strtof(value().c_str(), nullptr);
            order.view = view;
            orders.push_back(order);
        } else if (args[i] == "--blue-lights") {
            Order order{std::atof(value().c_str()), {}, value(), 0, 0};
            order.toggles_lights = true;
            orders.push_back(order);
        } else if (args[i] == "--entry") {
            Order order{std::atof(value().c_str()), {}, {}, 0, 0};
            order.enters = true;
            orders.push_back(order);
        } else if (args[i] == "--select") {
            Order order{std::atof(value().c_str()), {}, {}, 0, 0, {}, {}, true};
            const std::string names = value();
            for (std::size_t start = 0; names != "none" && start <= names.size();) {
                const std::size_t comma = std::min(names.find(',', start), names.size());
                order.chosen.push_back(names.substr(start, comma - start));
                start = comma + 1;
            }
            orders.push_back(order);
        } else if (args[i] == "--for") {
            duration = std::atof(value().c_str());
        } else if (args[i] == "--campaign") {
            campaign = std::atof(value().c_str());
        } else if (args[i] == "--frames") {
            frames = value();
        } else if (args[i] == "--speed") {
            speed = std::atoi(value().c_str());
        } else if (args[i] == "--workers") {
            workers = std::atoll(value().c_str());
        } else if (args[i] == "--triggers") {
            const std::string rule = value();
            if (rule != "origin" && rule != "shape") throw std::runtime_error("--triggers takes origin or shape\n" + std::string(usage));
            trigger_shapes = rule == "shape";
        } else if (args[i] == "--digest") {
            digest = true;
        } else if (args[i] == "--freeplay") {
            seed = static_cast<std::uint32_t>(std::strtoul(value().c_str(), nullptr, 10));
        } else if (args[i] == "--report") {
            report = std::atof(value().c_str());
        } else if (args[i] == "--save") {
            const double at = std::atof(value().c_str());
            saves.emplace_back(at, value());
        } else if (args[i] == "--resume") {
            resume = value();
        } else {
            throw std::runtime_error("Unknown argument " + std::string(args[i]) + "\n" + usage);
        }
    }
    if (duration < 0 || workers < 0 || workers > 256) throw std::runtime_error(usage);
    if (!resume.empty() && (!mission.empty() || seed || !trigger_shapes)) throw std::runtime_error("--resume takes the mission, freeplay's events and the trigger rule from the save; leave out --mission, --freeplay and --triggers");
    // Saves go to the per-user saves folder under a plain name, never beside the game's files.
    const auto save_file = [](const std::string& name) {
        if (name.empty() || name == "." || name == ".." || std::filesystem::path(name).filename().string() != name) throw std::runtime_error("A save's name is a file name, not " + name);
        return install::user_folders(user_folder()).saves / name;
    };
    std::ranges::stable_sort(saves, {}, &std::pair<double, std::string>::first);
    for (const auto& [at, name] : saves) {
        if (at > duration) throw std::runtime_error("--save " + name + " is after --for");
        save_file(name);
    }
    if (roots.empty()) roots = profile_roots(choice);
    const auto ms = [](double seconds) { return static_cast<std::int64_t>(std::llround(seconds * 1000)); };

    const std::string map(args[1]);
    const content::E4mMap e4m = content::reading(map, [&] { return content::read_e4m(content::read_file(content::find_logical(roots, map))); });
    jobs::Scheduler scheduler(static_cast<std::size_t>(workers));
    std::unique_ptr<game::Session> made;
    if (!resume.empty()) {
        made = game::Session::resume(roots, e4m, map, game::read_save(save_file(resume)), resume, &scheduler);
    } else {
        made = std::make_unique<game::Session>(roots, e4m, map, &scheduler);
        if (!trigger_shapes) game::set_trigger_shapes(made->world(), false);
        made->load_commands();
        if (!mission.empty()) made->load_mission(mission);
        if (seed) made->start_freeplay(*seed);
    }
    game::Session& session = *made;
    for (const Order& order : orders) {
        // A --cancel of a whole number cancels that call; of a name, that object's orders.
        const bool call_number = !order.object.empty() && std::ranges::all_of(order.object, [](char c) { return c >= '0' && c <= '9'; });
        if (order.view) session.set_camera(*order.view, ms(order.at));
        else if (order.enters) session.jump_to_entry(ms(order.at));
        else if (order.burns) session.burn(order.object, ms(order.at));
        else if (order.toggles_lights) session.toggle_blue_lights(order.object, ms(order.at));
        else if (order.cancels && call_number) session.cancel_call(static_cast<std::uint32_t>(std::atol(order.object.c_str())), ms(order.at));
        else if (order.cancels) session.cancel(order.object, ms(order.at));
        else if (order.homes) session.send_home(order.object, ms(order.at));
        else if (order.calls) session.call(order.object, order.x, order.y, ms(order.at));
        else if (order.selects) session.select(order.chosen, ms(order.at));
        else if (order.command.empty()) session.move(order.object, order.x, order.y, ms(order.at));
        else if (!order.target.empty()) session.issue(order.command, order.object, order.target, ms(order.at));
        else session.issue(order.command, order.object, order.x, order.y, ms(order.at));
    }
    if (speed) session.set_speed(*speed);
    const auto run_to = [&](std::int64_t until) {
        if (frames.empty()) session.run_until(until);
        else drive(session, frames, until);
    };
    const auto advance = [&](double seconds) {
        for (std::int64_t at = session.world().now_ms + ms(report); report > 0 && at < ms(seconds); at += ms(report)) {
            run_to(at);
            print_report(session);
        }
        run_to(ms(seconds));
        if (report > 0) print_report(session);
    };
    std::vector<std::string> saved;
    for (const auto& [at, name] : saves) {
        advance(at);
        const std::filesystem::path file = save_file(name);
        game::write_save(file, session.save());
        char when[32];
        std::snprintf(when, sizeof when, "%.3f", static_cast<double>(session.world().now_ms) / 1000);
        saved.push_back("save " + name + " at " + when + " s after " + std::to_string(session.world().trace.size()) + " trace lines: " + utf8(file));
    }
    advance(duration);
    // Loading the next mission starts the trace and the host functions' counts again, so each
    // mission's are printed before it, followed by what the campaign does next.
    bool failed = false;
    for (;;) {
        for (const std::string& line : session.world().trace) std::printf("%s\n", line.c_str());
        for (const auto& [signature, count] : session.executed()) std::printf("executed %zu %s\n", count, signature.c_str());
        for (const std::string& line : saved) std::printf("%s\n", line.c_str());
        saved.clear();
        failed = failed || session.failed();
        if (campaign < 0) break;
        const std::size_t printed = session.world().trace.size();
        const std::optional<content::CampaignMission> next = session.next_mission();
        for (std::size_t i = printed; i < session.world().trace.size(); ++i) std::printf("%s\n", session.world().trace[i].c_str());
        if (!next) break;
        const content::E4mMap next_map = content::reading(next->map, [&] { return content::read_e4m(content::read_file(content::find_logical(roots, next->map))); });
        session.load_world(roots, next_map, next->map);
        session.load_commands();
        if (!next->script.empty()) session.load_mission(next->script);
        advance(campaign);
    }
    // Wall-clock costs, printed apart from the trace, which they must not reach.
    if (const game::RouteCounts& routes = session.world().routes; routes.asked > 0) {
        const auto ms = [](std::chrono::nanoseconds time) { return std::chrono::duration<double, std::milli>(time).count(); };
        const double mean = routes.by_street > 0 ? ms(routes.street_total) / static_cast<double>(routes.by_street) : 0;
        const double ground_mean = routes.over_ground > 0 ? ms(routes.ground_total) / static_cast<double>(routes.over_ground) : 0;
        std::printf("routes asked %llu, discarded %llu, straight %llu, by street %llu, over the ground %llu, none found %llu; by street mean %.3f ms, worst %.3f ms; "
                    "over the ground mean %.3f ms, worst %.3f ms\n",
                    static_cast<unsigned long long>(routes.asked), static_cast<unsigned long long>(routes.discarded), static_cast<unsigned long long>(routes.straight),
                    static_cast<unsigned long long>(routes.by_street), static_cast<unsigned long long>(routes.over_ground), static_cast<unsigned long long>(routes.failed), mean,
                    ms(routes.street_worst), ground_mean, ms(routes.ground_worst));
    }
    if (const game::FireCosts& fires = session.world().fires; fires.steps + fires.idle > 0) {
        const auto ms = [](std::chrono::nanoseconds time) { return std::chrono::duration<double, std::milli>(time).count(); };
        const double ticks = static_cast<double>(fires.steps + fires.idle);
        std::printf("fire: %llu steps run, %llu idle, at most %zu fire objects burning; a tick's fire step mean %.5f ms, worst %.4f ms\n",
                    static_cast<unsigned long long>(fires.steps), static_cast<unsigned long long>(fires.idle), fires.most_burning, ms(fires.total) / ticks, ms(fires.worst));
    }
    if (const game::World& world = session.world(); world.collision && world.ticks.ticks > 0) {
        const auto ms = [](std::chrono::nanoseconds time) { return std::chrono::duration<double, std::milli>(time).count(); };
        const game::TickCosts& ticks = world.ticks;
        const double count = static_cast<double>(ticks.ticks);
        std::printf("collision: %zu static bodies, %zu movers, %zu shapes, %llu casts; a tick's physics mean %.3f ms, worst %.3f ms; the rest of the tick mean %.3f ms, worst %.3f ms\n",
                    world.collision->stills(), world.collision->movers(), world.collision->shapes(), static_cast<unsigned long long>(world.collision->cost().casts),
                    ms(ticks.physics_total) / count, ms(ticks.physics_worst), ms(ticks.rest_total) / count, ms(ticks.rest_worst));
    }
    if (digest) {
        const std::string capture = session.capture();
        std::printf("digest %016llx of %zu bytes at %.3f s\n", static_cast<unsigned long long>(game::digest(capture)), capture.size(),
                    static_cast<double>(session.world().now_ms) / 1000);
    }
    return failed ? 1 : 0;
}

scene::LightSwitches parse_lights(std::string_view list) {
    // In the order of content::LightType.
    constexpr std::string_view types[]{"fixed", "rear", "blue", "head", "special", "green", "yellow", "red", "left", "right"};
    scene::LightSwitches lights;
    for (std::size_t start = 0; start <= list.size();) {
        const std::size_t comma = std::min(list.find(',', start), list.size());
        const std::string_view name = list.substr(start, comma - start);
        start = comma + 1;
        if (name == "night" || name == "all") {
            lights.night = true;
            if (name == "all") lights.types = ~0u;
            continue;
        }
        const auto found = std::ranges::find(types, name);
        if (found == std::begin(types) || found == std::end(types)) throw std::runtime_error("Unknown light " + std::string(name) + "\n" + usage);
        lights.types |= 1u << (found - std::begin(types));
    }
    return lights;
}

ViewerOptions parse_viewer_options(const std::vector<std::string_view>& args, const Choice& choice) {
    ViewerOptions options;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view name = args[i];
        const auto text = [&]() -> std::string {
            if (++i >= args.size()) throw std::runtime_error(std::string(name) + " needs a value\n" + usage);
            return std::string(args[i]);
        };
        const auto number = [&] { return static_cast<float>(std::atof(text().c_str())); };
        SceneSource& scene = options.switches.empty() ? options.scene : options.switches.back().second;
        if (name == "--prototype") {
            scene.prototype = text();
        } else if (name == "--map") {
            scene.map = text();
        } else if (name == "--root") {
            scene.roots.emplace_back(text());
        } else if (name == "--switch-after") {
            options.switches.push_back({static_cast<std::size_t>(std::atoll(text().c_str())), {}});
        } else if (name == "--capture") {
            options.capture = text();
        } else if (name == "--overlay") {
            options.overlay = true;
        } else if (name == "--measure") {
            const long long frames = std::atoll(text().c_str());
            if (frames < 1 || frames > 100'000) throw std::runtime_error("--measure takes 1 to 100000 frames\n" + std::string(usage));
            options.measure = static_cast<std::size_t>(frames);
        } else if (name == "--size") {
            options.width = static_cast<std::uint32_t>(std::atoi(text().c_str()));
            options.height = static_cast<std::uint32_t>(std::atoi(text().c_str()));
        } else if (name == "--yaw") {
            options.yaw = number();
        } else if (name == "--pitch") {
            options.pitch = number();
        } else if (name == "--target") {
            scene::Vec3 target;
            for (float& axis : target) axis = number();
            options.target = target;
        } else if (name == "--distance") {
            options.distance = number();
        } else if (name == "--time") {
            options.time = number();
        } else if (name == "--animation") {
            options.animation = text();
        } else if (name == "--lights") {
            options.lights = parse_lights(text());
        } else if (name == "--workers") {
            const long long workers = std::atoll(text().c_str());
            if (workers < 1 || workers > 256) throw std::runtime_error("--workers takes 1 to 256\n" + std::string(usage));
            options.workers = static_cast<std::size_t>(workers);
        } else if (name == "--no-vsync") {
            options.vsync = false;
        } else {
            throw std::runtime_error("Unknown argument " + std::string(name) + "\n" + usage);
        }
    }
    // Scenes given no --root play the chosen profile.
    const auto rootless = [](const SceneSource& scene) { return scene.roots.empty() && (!scene.prototype.empty() || !scene.map.empty()); };
    if (rootless(options.scene) || std::ranges::any_of(options.switches, rootless, &std::pair<std::size_t, SceneSource>::second)) {
        const std::vector<std::filesystem::path> roots = profile_roots(choice);
        if (rootless(options.scene)) options.scene.roots = roots;
        for (auto& [after, scene] : options.switches) {
            if (rootless(scene)) scene.roots = roots;
        }
    }
    const auto complete = [](const SceneSource& scene) { return scene.prototype.empty() != scene.map.empty() && !scene.roots.empty(); };
    const bool sane_size = options.width >= 16 && options.width <= 8192 && options.height >= 16 && options.height <= 8192;
    if (!complete(options.scene) || !std::ranges::all_of(options.switches, complete, &std::pair<std::size_t, SceneSource>::second) || !sane_size) {
        throw std::runtime_error(usage);
    }
    return options;
}

PlayOptions parse_play_options(const std::vector<std::string_view>& args, const Choice& choice) {
    PlayOptions options;
    options.map = args[1];
    bool sized = false;
    for (std::size_t i = 2; i < args.size(); ++i) {
        const std::string_view name = args[i];
        const auto text = [&]() -> std::string {
            if (++i >= args.size()) throw std::runtime_error(std::string(name) + " needs a value\n" + usage);
            return std::string(args[i]);
        };
        const auto number = [&] { return static_cast<float>(std::atof(text().c_str())); };
        if (name == "--root") {
            options.roots.emplace_back(text());
        } else if (name == "--mission") {
            options.mission = text();
        } else if (name == "--speed") {
            options.speed = std::atoi(text().c_str());
        } else if (name == "--workers") {
            const long long workers = std::atoll(text().c_str());
            if (workers < 1 || workers > 256) throw std::runtime_error("--workers takes 1 to 256\n" + std::string(usage));
            options.workers = static_cast<std::size_t>(workers);
        } else if (name == "--yaw") {
            options.yaw = number();
        } else if (name == "--pitch") {
            options.pitch = number();
        } else if (name == "--target") {
            scene::Vec3 target;
            for (float& axis : target) axis = number();
            options.target = target;
        } else if (name == "--distance") {
            options.distance = number();
        } else if (name == "--no-vsync") {
            options.vsync = false;
        } else if (name == "--script") {
            options.script = text();
        } else if (name == "--for") {
            options.seconds = std::atof(text().c_str());
        } else if (name == "--frames") {
            options.frames = std::atof(text().c_str());
            if (!(options.frames >= 1 && options.frames <= 1000)) throw std::runtime_error("--frames takes 1 to 1000 frames a second\n" + std::string(usage));
        } else if (name == "--size") {
            options.width = static_cast<std::uint32_t>(std::atoi(text().c_str()));
            options.height = static_cast<std::uint32_t>(std::atoi(text().c_str()));
            sized = true;
        } else if (name == "--density") {
            options.density = number();
            if (!(options.density >= 0.5f && options.density <= 4)) throw std::runtime_error("--density takes 0.5 to 4 pixels a unit\n" + std::string(usage));
            sized = true;
        } else if (name == "--digest") {
            options.digest = true;
        } else {
            throw std::runtime_error("Unknown argument " + std::string(name) + "\n" + usage);
        }
    }
    const bool sane_size = options.width >= 16 && options.width <= 8192 && options.height >= 16 && options.height <= 8192;
    const bool scripted = !options.script.empty();
    if (options.speed < 1 || !sane_size || scripted != (options.seconds > 0) || (!scripted && (sized || options.digest))) {
        throw std::runtime_error(usage);
    }
    if (options.roots.empty()) options.roots = profile_roots(choice);
    options.quick_save = install::user_folders(user_folder()).saves / "quicksave";
    return options;
}
}

int main(int argc, char** argv) {
    try {
        std::vector<std::string_view> args(argv + 1, argv + argc);
        Choice choice;
        for (std::size_t i = 0; i + 1 < args.size();) {
            if (args[i] == "--game") choice.game = utf8_path(args[i + 1]);
            else if (args[i] == "--profile") choice.profile = args[i + 1];
            else {
                ++i;
                continue;
            }
            args.erase(args.begin() + static_cast<std::ptrdiff_t>(i), args.begin() + static_cast<std::ptrdiff_t>(i) + 2);
        }
        if (args.empty() && argc > 1) throw std::runtime_error(usage);
        if (args.size() == 1 && args[0] == "--installations") return print_installations(choice);
        if (args.empty()) {
            triangle::show();
        } else if (args.size() == 1 && args[0] == "--smoke-test") {
            triangle::smoke_test();
        } else if (args.size() >= 2 && args[0] == "--resolve") {
            return print_lookup(args, choice);
        } else if (args.size() == 2 && args[0] == "--parse-script") {
            print_script(std::string(args[1]));
        } else if (args.size() >= 2 && args[0] == "--run") {
            return run_scenario(args, choice);
        } else if (args.size() >= 2 && args[0] == "--play") {
            return play(parse_play_options(args, choice));
        } else {
            view_scene(parse_viewer_options(args, choice));
        }
        return 0;
    } catch (const std::exception& error) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", error.what());
        return 1;
    }
}
