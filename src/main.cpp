#include "content/e4m.hpp"
#include "content/files.hpp"
#include "game/save.hpp"
#include "game/session.hpp"
#include "install/installation.hpp"
#include "jobs/scheduler.hpp"
#include "menu.hpp"
#include "play.hpp"
#include "script/syntax.hpp"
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
constexpr const char* overview = R"(Usage: openem4 [--game <folder>] [--profile <name>]
       openem4 <command> [options]

On its own, openem4 starts the game: the intro, then the main menu.

  play [map]           Go straight to a map, the campaign's first mission by default
  view <file>          Look at a map (.e4m) or a prototype (.e4p)
  run <map>            Simulate a map without a window and print its trace
  resolve <path>       Print which file a logical path selects
  parse-script <file>  Print a script's declarations and parse errors
  installations        List the installations, their mods and the user folders

Which game to use, with or without a command:
  --game <folder>      Installation, the folder that holds Data. Remembered
  --profile <name>     Mod to play, by its folder name in Mods. The base game by default
  --root <folder>      Content folder to use instead. Repeat it, mod first, then Data

openem4 <command> --help lists the command's options.
)";

constexpr const char* play_help = R"(Usage: openem4 play [map] [options]
Goes straight to a map such as mod:Maps/m01.e4m, or to the campaign's first mission.

  --mission <script>       Mission script to load with the map
  --speed <n>              Game speed, 1 by default
  --no-vsync               Don't wait for the display's refresh
  --workers <n>            Worker threads, 1 to 256

First view, the map's own by default:
  --target <x> <y> <z>     Point to look at
  --distance <units>       Distance from it
  --yaw <degrees>
  --pitch <degrees>

Without a window:
  --script <file>          Input to play, in the format src/play.cpp describes
  --for <seconds>          Simulated time to stop at, required with --script
  --frames <n>             Frames a second, 60 by default
  --size <w> <h>           Window size, 1280 800 by default
  --density <n>            Pixels per window unit, 1 by default
  --digest                 Print a digest of the final state

Controls:
  Left click or drag       Select
  Double click             Empty the vehicle clicked
  Right click              Order the selection to what is clicked, with the
                           command whose icon was clicked or else the fitting one
  Ctrl + right click       Add to the selection
  Middle drag              Orbit
  Right drag               Slide the view
  Wheel                    Zoom
  F11                      Debug overlay
  The other keys are the game's, from Specs/keys.xml.

On exit it prints your orders as options for openem4 run.
--game, --profile and --root are in openem4 --help.
)";

constexpr const char* view_help = R"(Usage: openem4 view <file> [options]
Shows a map such as mod:Maps/m01.e4m, or a prototype such as
mod:Prototypes/Vehicles/Ambulance/itw.e4p.

  --lights <name>[,...]    Lights to switch on: all, night, rear, blue, head, special,
                           green, yellow, red, left, right
  --animation <name>       Animation to play instead of each object's default
  --time <seconds>         Where animations start, 0 by default
  --target <x> <y> <z>     Point to look at
  --distance <units>       Distance from it
  --yaw <degrees>          35 by default
  --pitch <degrees>        25 by default
  --no-vsync               Don't wait for the display's refresh

Without a window:
  --capture <file.png>     Write one frame
  --overlay                Draw the debug overlay into it
  --measure <frames>       Time this many frames
  --size <w> <h>           Frame size, 1280 800 by default

Testing the loader:
  --workers <n>            Worker threads, 1 to 256
  --switch-after <n> <file>
                           Load this file instead after n uploads. Can repeat

Controls:
  Left drag                Orbit
  Right or middle drag     Slide the view
  Wheel                    Zoom
  WASD or arrows           Move, faster with Shift
  F11                      Debug overlay

--game, --profile and --root are in openem4 --help.
)";

constexpr const char* run_help = R"(Usage: openem4 run <map> --for <seconds> [options]
Simulates a map such as mod:Maps/m01.e4m without a window and prints its trace.
Exits 1 if a script callback failed.

  --for <seconds>          Simulated time to stop at
  --mission <script>       Mission script to load with the map
  --campaign <seconds>     After each success, run the next mission this long
  --freeplay <seed>        Start freeplay's events, on a freeplay map
  --save <at> <name>       Save at this time
  --resume <name>          Start from a save. Not with --mission, --freeplay or --triggers

Orders, each given at a simulated time:
  --select <at> <object>[,...]              Select these, or none
  --move <at> <object> <x> <y>
  --issue <at> <command> <object> <x> <y>   Give a command, aimed at the ground
  --issue <at> <command> <object> <target>  Give a command, aimed at an object
  --call <at> <unit> <x> <y>                Call a unit from base
  --call <at> <unit> meeting-point          Call a unit and leave it where it arrives
  --crew <unit>[,...]                       Who the last --call brings, or none
  --home <at> <object>                      Send a vehicle back to base
  --cancel <at> <call>                      Cancel a call. The first is 1
  --cancel <at> <object>                    Cancel an object's orders
  --blue-lights <at> <object>               Switch blue lights on or off
  --burn <at> <object>                      Set an object on fire
  --camera <at> <x> <y> <z> <yaw> <pitch>   Move the player's view
  --entry <at>                              Jump to the entry point
  --hud <at> <state>                        What the mission sees open, such as
                                            fire-department,unit=RW,crew=2, or none
  --notice <at> ok|cancel                   Answer the question the mission asks
An object is a name, #<map ID>, or selection for what is selected.

Output:
  --report <seconds>       Print object, fire, casualty and memory counts this often
  --digest                 Print a digest of the final state

Timing:
  --frames <n>|irregular   Advance by frames, n a second or uneven. Back to back by default
  --speed <n>              Game speed, 1 by default
  --triggers shape|origin  What of a unit sets off a trigger, shape by default
  --workers <n>            Route threads, 0 to 256

--game, --profile and --root are in openem4 --help.
)";

constexpr const char* resolve_help = R"(Usage: openem4 resolve <path>
Prints every file a logical path such as mod:Maps/m01.e4m could be, in search order,
and which one is selected. Exits 1 if none exists.

--game, --profile and --root are in openem4 --help.
)";

constexpr const char* parse_script_help = R"(Usage: openem4 parse-script <file>
Prints a .script's objects, functions and globals, and the bodies that do not parse.
For a .pscript, also how it differs from the .script beside it.
)";

constexpr const char* installations_help = R"(Usage: openem4 installations [--game <folder>] [--profile <name>]
Lists the user folders, each installation's edition, languages and profiles, and the
profile in use. Exits 1 if there is none.
)";

// A command line openem4 does not take. main adds which help to read.
struct UsageError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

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
int print_installations(const std::vector<std::string_view>& args, const Choice& choice) {
    if (!args.empty()) throw UsageError("Unknown option " + std::string(args[0]));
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
    std::string logical;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--root") {
            if (++i >= args.size()) throw UsageError("--root needs a value");
            roots.emplace_back(std::string(args[i]));
        } else if (logical.empty() && !args[i].starts_with("--")) {
            logical = args[i];
        } else {
            throw UsageError("Unknown option " + std::string(args[i]));
        }
    }
    if (logical.empty()) throw UsageError("resolve needs a logical path");
    if (roots.empty()) roots = profile_roots(choice);
    const content::Lookup lookup = content::trace_logical(roots, logical);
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

int print_script(const std::vector<std::string_view>& args, const Choice&) {
    if (args.size() != 1) throw UsageError("parse-script takes one file");
    const std::filesystem::path file = std::string(args[0]);
    if (lowered(file.extension().string()) == ".pscript") print_rewrite(file);
    else print_declarations(script::parse_script(file.generic_string(), content::read_file(file)));
    return 0;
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
    if (!(per_second >= 1 && per_second <= 100'000)) throw UsageError("--frames takes 1 to 100000 frames a second, or irregular");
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

// The names a list gives with commas between them; none for "none".
std::vector<std::string> listed(const std::string& names) {
    std::vector<std::string> out;
    for (std::size_t start = 0; names != "none" && start <= names.size();) {
        const std::size_t comma = std::min(names.find(',', start), names.size());
        out.push_back(names.substr(start, comma - start));
        start = comma + 1;
    }
    return out;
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
        bool homes = false, cancels = false, burns = false;
        std::optional<game::Calling> calling;  // A --call's.
        std::optional<game::View> view;  // A --camera's.
        bool enters = false;  // An --entry.
        bool toggles_lights = false;  // A --blue-lights.
        std::optional<game::HudState> hud;  // A --hud's.
        std::optional<bool> answer;         // A --notice's.
    };
    std::string map;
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
    for (std::size_t i = 0; i < args.size(); ++i) {
        const auto value = [&]() -> std::string {
            if (++i >= args.size()) throw UsageError(std::string(args[i - 1]) + " needs a value");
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
            Order order{std::atof(value().c_str()), {}, {}, 0, 0};
            game::Calling calling{.unit = value(), .to = {}, .crew = {}};
            if (const std::string first = value(); first != "meeting-point") {
                calling.to = {static_cast<float>(std::atof(first.c_str())), static_cast<float>(std::atof(value().c_str()))};
            }
            order.calling = std::move(calling);
            orders.push_back(order);
        } else if (args[i] == "--crew") {
            if (orders.empty() || !orders.back().calling) throw UsageError("--crew must follow a --call");
            orders.back().calling->crew = listed(value());
        } else if (args[i] == "--burn") {
            Order order{std::atof(value().c_str()), {}, value(), 0, 0};
            order.burns = true;
            orders.push_back(order);
        } else if (args[i] == "--home" || args[i] == "--cancel") {
            const bool home = args[i] == "--home";
            orders.push_back({std::atof(value().c_str()), {}, value(), 0, 0, {}, {}, false, home, !home});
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
        } else if (args[i] == "--hud") {
            Order order{std::atof(value().c_str()), {}, {}, 0, 0};
            order.hud = game::read_hud(value());
            orders.push_back(order);
        } else if (args[i] == "--notice") {
            Order order{std::atof(value().c_str()), {}, {}, 0, 0};
            const std::string answer = value();
            if (answer != "ok" && answer != "cancel") throw UsageError("--notice takes ok or cancel");
            order.answer = answer == "ok";
            orders.push_back(order);
        } else if (args[i] == "--select") {
            Order order{std::atof(value().c_str()), {}, {}, 0, 0, {}, {}, true};
            order.chosen = listed(value());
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
            if (rule != "origin" && rule != "shape") throw UsageError("--triggers takes origin or shape");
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
        } else if (map.empty() && !args[i].starts_with("--")) {
            map = args[i];
        } else {
            throw UsageError("Unknown option " + std::string(args[i]));
        }
    }
    if (map.empty()) throw UsageError("run needs a map");
    if (duration < 0) throw UsageError("run needs --for with the seconds to simulate");
    if (workers < 0 || workers > 256) throw UsageError("--workers takes 0 to 256");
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
        else if (order.hud) session.set_hud(*order.hud, ms(order.at));
        else if (order.answer) session.answer_notice(*order.answer, ms(order.at));
        else if (order.burns) session.burn(order.object, ms(order.at));
        else if (order.toggles_lights) session.toggle_blue_lights(order.object, ms(order.at));
        else if (order.cancels && call_number) session.cancel_call(static_cast<std::uint32_t>(std::atol(order.object.c_str())), ms(order.at));
        else if (order.cancels) session.cancel(order.object, ms(order.at));
        else if (order.homes) session.send_home(order.object, ms(order.at));
        else if (order.calling) session.call(*order.calling, ms(order.at));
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
        if (found == std::begin(types) || found == std::end(types)) throw UsageError("Unknown light " + std::string(name));
        lights.types |= 1u << (found - std::begin(types));
    }
    return lights;
}

void check_size(std::uint32_t width, std::uint32_t height) {
    if (width < 16 || width > 8192 || height < 16 || height > 8192) throw UsageError("--size takes 16 to 8192 each way");
}

ViewerOptions parse_viewer_options(const std::vector<std::string_view>& args, const Choice& choice) {
    ViewerOptions options;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view name = args[i];
        const auto text = [&]() -> std::string {
            if (++i >= args.size()) throw UsageError(std::string(name) + " needs a value");
            return std::string(args[i]);
        };
        const auto number = [&] { return static_cast<float>(std::atof(text().c_str())); };
        SceneSource& scene = options.switches.empty() ? options.scene : options.switches.back().second;
        if (name == "--root") {
            scene.roots.emplace_back(text());
        } else if (name == "--switch-after") {
            const std::size_t uploads = static_cast<std::size_t>(std::atoll(text().c_str()));
            options.switches.push_back({uploads, {}});
        } else if (name == "--capture") {
            options.capture = text();
        } else if (name == "--overlay") {
            options.overlay = true;
        } else if (name == "--measure") {
            const long long frames = std::atoll(text().c_str());
            if (frames < 1 || frames > 100'000) throw UsageError("--measure takes 1 to 100000 frames");
            options.measure = static_cast<std::size_t>(frames);
        } else if (name == "--size") {
            options.width = static_cast<std::uint32_t>(std::atoi(text().c_str()));
            options.height = static_cast<std::uint32_t>(std::atoi(text().c_str()));
            check_size(options.width, options.height);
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
            if (workers < 1 || workers > 256) throw UsageError("--workers takes 1 to 256");
            options.workers = static_cast<std::size_t>(workers);
        } else if (name == "--no-vsync") {
            options.vsync = false;
        } else if (scene.map.empty() && scene.prototype.empty() && !name.starts_with("--")) {
            const std::string file(name), extension = lowered(std::filesystem::path(file).extension().string());
            if (extension != ".e4m" && extension != ".e4p") throw UsageError("view shows an .e4m map or an .e4p prototype, not " + file);
            (extension == ".e4m" ? scene.map : scene.prototype) = file;
        } else {
            throw UsageError("Unknown option " + std::string(name));
        }
    }
    const auto unnamed = [](const SceneSource& scene) { return scene.map.empty() && scene.prototype.empty(); };
    if (unnamed(options.scene)) throw UsageError("view needs a map or a prototype");
    if (std::ranges::any_of(options.switches, unnamed, &std::pair<std::size_t, SceneSource>::second)) throw UsageError("--switch-after needs a map or a prototype");
    // Scenes given no --root play the chosen profile.
    const auto rootless = [](const SceneSource& scene) { return scene.roots.empty(); };
    if (rootless(options.scene) || std::ranges::any_of(options.switches, rootless, &std::pair<std::size_t, SceneSource>::second)) {
        const std::vector<std::filesystem::path> roots = profile_roots(choice);
        if (rootless(options.scene)) options.scene.roots = roots;
        for (auto& [after, scene] : options.switches) {
            if (rootless(scene)) scene.roots = roots;
        }
    }
    return options;
}

std::filesystem::path quick_save() { return install::user_folders(user_folder()).saves / "quicksave"; }

PlayOptions parse_play_options(const std::vector<std::string_view>& args, const Choice& choice) {
    PlayOptions options;
    bool sized = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view name = args[i];
        const auto text = [&]() -> std::string {
            if (++i >= args.size()) throw UsageError(std::string(name) + " needs a value");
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
            if (workers < 1 || workers > 256) throw UsageError("--workers takes 1 to 256");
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
            if (!(options.frames >= 1 && options.frames <= 1000)) throw UsageError("--frames takes 1 to 1000 frames a second");
        } else if (name == "--size") {
            options.width = static_cast<std::uint32_t>(std::atoi(text().c_str()));
            options.height = static_cast<std::uint32_t>(std::atoi(text().c_str()));
            check_size(options.width, options.height);
            sized = true;
        } else if (name == "--density") {
            options.density = number();
            if (!(options.density >= 0.5f && options.density <= 4)) throw UsageError("--density takes 0.5 to 4 pixels a unit");
            sized = true;
        } else if (name == "--digest") {
            options.digest = true;
        } else if (options.map.empty() && !name.starts_with("--")) {
            options.map = name;
        } else {
            throw UsageError("Unknown option " + std::string(name));
        }
    }
    const bool scripted = !options.script.empty();
    if (options.speed < 1) throw UsageError("--speed takes 1 or more");
    if (scripted != (options.seconds > 0)) throw UsageError("--script and --for go together");
    if (!scripted && (sized || options.digest)) throw UsageError("--size, --density and --digest need --script");
    if (options.map.empty() && !options.mission.empty()) throw UsageError("--mission needs a map");
    if (options.roots.empty()) options.roots = profile_roots(choice);
    if (options.map.empty()) {
        const std::optional<content::CampaignMission> first = content::first_mission(options.roots);
        if (!first) throw std::runtime_error("Specs/campaign.xml has no mission to start with. Name a map to play");
        options.map = first->map;
        options.mission = first->script;
    }
    options.quick_save = quick_save();
    return options;
}

int launch_game(const std::vector<std::string_view>& args, const Choice& choice) {
    PlayOptions options;
    for (std::size_t i = 0; i < args.size(); i += 2) {
        if (args[i] != "--root") throw UsageError("Unknown option " + std::string(args[i]));
        if (i + 1 >= args.size()) throw UsageError("--root needs a value");
        options.roots.emplace_back(std::string(args[i + 1]));
    }
    if (options.roots.empty()) options.roots = profile_roots(choice);
    options.quick_save = quick_save();
    launch(options);
    return 0;
}

struct Command {
    std::string_view name;
    const char* help;
    int (*run)(const std::vector<std::string_view>& args, const Choice& choice);  // Returns the exit code.
};

constexpr Command commands[]{
    {"play", play_help, [](const std::vector<std::string_view>& args, const Choice& choice) { return play(parse_play_options(args, choice)); }},
    {"view", view_help,
     [](const std::vector<std::string_view>& args, const Choice& choice) {
         view_scene(parse_viewer_options(args, choice));
         return 0;
     }},
    {"run", run_help, run_scenario},
    {"resolve", resolve_help, print_lookup},
    {"parse-script", parse_script_help, print_script},
    {"installations", installations_help, print_installations},
};
}

int main(int argc, char** argv) {
    std::vector<std::string_view> args(argv + 1, argv + argc);
    const Command* command = nullptr;  // None starts the game.
    try {
        if (!args.empty() && !args[0].starts_with("-")) {
            const Command* found = std::ranges::find(commands, args[0], &Command::name);
            if (found == std::end(commands)) throw UsageError("Unknown command " + std::string(args[0]));
            command = found;
            args.erase(args.begin());
        }
        if (std::ranges::any_of(args, [](std::string_view arg) { return arg == "--help" || arg == "-h"; })) {
            std::fputs(command ? command->help : overview, stdout);
            return 0;
        }
        Choice choice;
        for (std::size_t i = 0; i < args.size();) {
            if (args[i] != "--game" && args[i] != "--profile") {
                ++i;
                continue;
            }
            if (i + 1 >= args.size()) throw UsageError(std::string(args[i]) + " needs a value");
            if (args[i] == "--game") choice.game = utf8_path(args[i + 1]);
            else choice.profile = args[i + 1];
            args.erase(args.begin() + static_cast<std::ptrdiff_t>(i), args.begin() + static_cast<std::ptrdiff_t>(i) + 2);
        }
        return command ? command->run(args, choice) : launch_game(args, choice);
    } catch (const UsageError& error) {
        const std::string help = command ? "openem4 " + std::string(command->name) + " --help" : "openem4 --help";
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s. See %s", error.what(), help.c_str());
        return 1;
    } catch (const std::exception& error) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", error.what());
        return 1;
    }
}
